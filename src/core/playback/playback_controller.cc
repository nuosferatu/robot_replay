#include "core/playback/playback_controller.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <sstream>

#include "core/storage/path_utf8.h"

namespace robot_replay {

namespace {

constexpr int64_t ACTUAL_SPEED_UPDATE_INTERVAL_MS = 300;
// 100ms 主驱动周期内，极速模式（MAX）单次 Tick 最多占用 30ms 墙钟预算推进数据，
// 剩余 >=70ms 严格留给 Qt UI 渲染与用户交互，防止主线程卡死。
constexpr int64_t MAX_MODE_WALL_BUDGET_MS = 30;
constexpr int64_t MAX_MODE_CHUNK_SPAN_MS = 2000;
constexpr double MAX_DISPLAY_SPEED_MULTIPLIER = 1000.0;

// 自适应增量加载双水位参数（按墙钟秒数随回放/仿真速率动态伸缩）：
// 剩余缓冲低于 1.5s 墙钟续航时唤醒加载，加载至 4.0s 墙钟续航后休眠
constexpr double ADAPTIVE_LOW_WALL_SECONDS = 1.5;
constexpr double ADAPTIVE_HIGH_WALL_SECONDS = 4.0;
constexpr int64_t ADAPTIVE_MIN_LOW_BUFFER_MS = 1000;
constexpr int64_t ADAPTIVE_MAX_LOW_BUFFER_MS = 600000;
constexpr int64_t ADAPTIVE_MIN_HIGH_BUFFER_MS = 3000;
constexpr int64_t ADAPTIVE_MAX_HIGH_BUFFER_MS = 1200000;
constexpr int64_t STEP_NEXT_ADAPTIVE_BUMP_MS = 5000;

int64_t ComputeAdaptiveLowBufferMs(double rate_multiplier) {
    const double raw = std::max(0.0, rate_multiplier) * ADAPTIVE_LOW_WALL_SECONDS * 1000.0;
    return std::clamp<int64_t>(
        static_cast<int64_t>(std::llround(raw)),
        ADAPTIVE_MIN_LOW_BUFFER_MS,
        ADAPTIVE_MAX_LOW_BUFFER_MS
    );
}

int64_t ComputeAdaptiveHighBufferMs(double rate_multiplier) {
    const double raw = std::max(0.0, rate_multiplier) * ADAPTIVE_HIGH_WALL_SECONDS * 1000.0;
    return std::clamp<int64_t>(
        static_cast<int64_t>(std::llround(raw)),
        ADAPTIVE_MIN_HIGH_BUFFER_MS,
        ADAPTIVE_MAX_HIGH_BUFFER_MS
    );
}

}  // namespace

PlaybackController::PlaybackController(DualBufferConfig buffer_config)
    : loader_(staging_queue_, buffer_config) {}

PlaybackController::~PlaybackController() {
    loader_.StopAndReset();
    TeardownWorkspaceSession();
}

bool PlaybackController::SetDirectory(const std::string& directory) {
    if (directory.empty()) {
        return false;
    }

    // 若之前正在播放或暂停，切换目录时立即彻底清掉旧缓存，绝不在点击 Play 前预加载
    if (state_.status != PlaybackStatus::Stopped) {
        Stop();
    }

    state_.log_directory = directory;
    if (on_changed_) {
        on_changed_();
    }
    return true;
}

void PlaybackController::ClearDirectory() {
    if (state_.status != PlaybackStatus::Stopped) {
        Stop();
    }

    state_.log_directory.clear();
    if (on_changed_) {
        on_changed_();
    }
}

bool PlaybackController::Play() {
    if (state_.log_directory.empty()) {
        return false;
    }

    if (state_.status == PlaybackStatus::Playing) {
        return true;
    }

    if (state_.status == PlaybackStatus::Stopped) {
        // 首次播放或 Stop 后重新播放：从绝对洁净状态初始化会话级 Workspace 并拉起后台全速加载
        TeardownWorkspaceSession();
        staging_queue_.Clear();
        store_.Clear();
        current_snapshot_ = WorldSnapshot{};

        state_.has_data = false;
        state_.start_ts_ms = 0;
        state_.current_ts_ms = 0;
        state_.max_viewed_ts_ms = 0;
        state_.max_played_ts_ms = 0;
        state_.sim_cursor_ts_ms = 0;
        state_.loaded_end_ts_ms = 0;
        state_.ready_until_ts_ms = 0;
        state_.staging_queue_records = 0;
        state_.approx_memory_bytes = 0;

        sim_cursor_ts_ms_ = 0;
    sim_cursor_atomic_ts_ms_.store(0);
        fractional_sim_ms_ = 0.0;
        fractional_data_ms_ = 0.0;
        step_demand_ts_ms_ = 0;
        speed_window_wall_ms_ = 0;
        speed_window_data_ms_ = 0;
        sim_speed_window_wall_ms_ = 0;
        sim_speed_window_data_ms_ = 0;
        last_seen_async_seq_ = 0;
        async_publish_seq_.store(0);
        state_.actual_speed = 0.0;
        state_.actual_speed_text = "0.0x";
        state_.actual_sim_speed = 0.0;
        state_.actual_sim_speed_text = "0.0x";

        LoadSessionOptions session = session_factory_ ? session_factory_() : LoadSessionOptions{};

        // 从当前工作区 config.json 解析投喂模式与固定模拟倍速
        const std::string mode_str = GetFeedModeFromConfig(session.workspace_config);
        const std::string sim_speed_str = GetFixedSimSpeedFromConfig(session.workspace_config);
        feed_mode_ = (mode_str == FEED_MODE_FIXED_SPEED)
                         ? FeedMode::FixedSpeed
                         : FeedMode::FollowPlayback;
        state_.feed_mode = (feed_mode_ == FeedMode::FixedSpeed)
                               ? FEED_MODE_FIXED_SPEED
                               : FEED_MODE_FOLLOW_PLAYBACK;

        double parsed_sim_mult = 1.0;
        bool parsed_sim_max = false;
        if (!ParseSpeedLabel(sim_speed_str, parsed_sim_mult, parsed_sim_max)) {
            parsed_sim_mult = 1.0;
            parsed_sim_max = false;
            state_.sim_speed = "1x";
        } else {
            state_.sim_speed = parsed_sim_max ? "MAX" : sim_speed_str;
        }
        fixed_sim_multiplier_ = parsed_sim_mult;
        fixed_sim_is_max_ = parsed_sim_max;

        // 构造线程安全的会话级 SimulationContext，允许异步算法线程在 Play -> Stop 全程随时 Publish
        {
            std::lock_guard<std::mutex> lock(pending_init_logs_mutex_);
            pending_init_logs_.clear();
        }
        sim_cursor_atomic_ts_ms_.store(0);
        active_sim_ctx_ = std::make_unique<SimulationContext>(
            session.workspace_config,
            [this](DataRecord published) {
                if (!session_active_.load()) {
                    return;
                }
                if (published.data_type == DataType::TextLog && published.data_ts_ms <= 0) {
                    const TimelineBounds bounds = store_.GetBounds();
                    const auto queue_first = staging_queue_.FirstTsMs();
                    if (bounds.has_data) {
                        const int64_t anchor =
                            std::max(bounds.start_ts_ms, sim_cursor_atomic_ts_ms_.load());
                        published.data_ts_ms = anchor;
                        published.arrival_ts_ms = anchor;
                    } else if (queue_first.has_value()) {
                        published.data_ts_ms = *queue_first;
                        published.arrival_ts_ms = *queue_first;
                    } else {
                        std::lock_guard<std::mutex> lock(pending_init_logs_mutex_);
                        pending_init_logs_.push_back(std::move(published));
                        return;
                    }
                }
                store_.AppendRecord(std::move(published));
                async_publish_seq_.fetch_add(1);
            }
        );
        active_workspace_ = std::move(session.workspace);
        session_active_.store(true);
        if (active_workspace_) {
            active_workspace_->OnStart(*active_sim_ctx_);
        }

        state_.status = PlaybackStatus::Playing;
        SyncAdaptiveLoadBudget();
        if (!loader_.Start(PathFromUtf8(state_.log_directory), session.workspace_config)) {
            state_.status = PlaybackStatus::Stopped;
            TeardownWorkspaceSession();
            return false;
        }
    } else if (state_.status == PlaybackStatus::Paused && state_.has_data &&
               state_.loading_finished && staging_queue_.Empty() &&
               state_.current_ts_ms >= state_.loaded_end_ts_ms) {
        // 已播至末尾后再次点 Play，从头重看已记录快照
        RefreshSnapshotAt(state_.start_ts_ms);
    }

    state_.status = PlaybackStatus::Playing;
    SyncAdaptiveLoadBudget();
    SyncBoundsFromPipeline();

    if (on_changed_) {
        on_changed_();
    }
    return true;
}

void PlaybackController::Pause() {
    if (state_.status != PlaybackStatus::Playing) {
        return;
    }

    state_.status = PlaybackStatus::Paused;
    state_.actual_speed = 0.0;
    state_.actual_speed_text = "0.0x";
    speed_window_wall_ms_ = 0;
    speed_window_data_ms_ = 0;
    SyncAdaptiveLoadBudget();

    if (on_changed_) {
        on_changed_();
    }
}

void PlaybackController::Stop() {
    loader_.StopAndReset();
    TeardownWorkspaceSession();
    staging_queue_.Clear();
    store_.Clear();
    current_snapshot_ = WorldSnapshot{};

    const std::string saved_dir = state_.log_directory;
    const std::string saved_speed = state_.target_speed;
    const std::string saved_normal_speed = state_.last_normal_speed;
    const std::string saved_filter = state_.step_filter;

    state_ = PlaybackState{};
    state_.log_directory = saved_dir;
    state_.target_speed = saved_speed;
    state_.last_normal_speed = saved_normal_speed;
    state_.step_filter = saved_filter;
    state_.async_load_mode = AsyncLoadModeToString(async_load_mode_);
    state_.status = PlaybackStatus::Stopped;

    sim_cursor_ts_ms_ = 0;
    sim_cursor_atomic_ts_ms_.store(0);
    fractional_sim_ms_ = 0.0;
    fractional_data_ms_ = 0.0;
    step_demand_ts_ms_ = 0;
    speed_window_wall_ms_ = 0;
    speed_window_data_ms_ = 0;
    sim_speed_window_wall_ms_ = 0;
    sim_speed_window_data_ms_ = 0;
    last_seen_async_seq_ = 0;
    async_publish_seq_.store(0);

    if (on_changed_) {
        on_changed_();
    }
}

bool PlaybackController::Seek(int64_t target_ts_ms) {
    SyncBoundsFromPipeline();
    if (!state_.has_data) {
        return false;
    }

    // 仅允许在已通过闸门生成快照的区间 [start_ts_ms, max_played_ts_ms] 内自由跳转回看
    const int64_t upper_bound = std::max(state_.start_ts_ms, state_.max_played_ts_ms);
    const int64_t clamped = std::clamp(target_ts_ms, state_.start_ts_ms, upper_bound);
    RefreshSnapshotAt(clamped);
    SyncAdaptiveLoadBudget();

    if (on_changed_) {
        on_changed_();
    }
    return true;
}

bool PlaybackController::StepNext() {
    SyncBoundsFromPipeline();
    if (!state_.has_data) {
        return false;
    }

    // 单步操作自动切入暂停态，确保逐帧观察稳定
    if (state_.status == PlaybackStatus::Playing) {
        state_.status = PlaybackStatus::Paused;
        state_.actual_speed = 0.0;
        state_.actual_speed_text = "0.0x";
    }

    // 优先在已生成快照中向后单步
    auto next_ts = store_.FindNextTimestamp(state_.current_ts_ms, state_.step_filter);

    // 跟随回放模式下，若已到达当前已放行前沿，单步向前允许推进分发闸门至下一条匹配数据
    if (!next_ts.has_value() && feed_mode_ == FeedMode::FollowPlayback) {
        const auto staged_next =
            staging_queue_.PeekNextMatchingTimestamp(state_.current_ts_ms, state_.step_filter);
        if (staged_next.has_value()) {
            sim_cursor_ts_ms_ = std::max(sim_cursor_ts_ms_, *staged_next);
            EmitThroughGateUpTo(sim_cursor_ts_ms_);
            SyncBoundsFromPipeline();
            next_ts = *staged_next;
        } else if (!state_.loading_finished && async_load_mode_ == AsyncLoadMode::Adaptive) {
            // 自适应模式下若当前缓冲内尚无后续匹配帧，主动抬升需求水位以唤醒后台增量加载
            const int64_t base_ts = std::max(state_.current_ts_ms, state_.ready_until_ts_ms);
            step_demand_ts_ms_ = std::max(step_demand_ts_ms_, base_ts + STEP_NEXT_ADAPTIVE_BUMP_MS);
            SyncAdaptiveLoadBudget();
        }
    }

    if (!next_ts.has_value()) {
        return false;
    }

    RefreshSnapshotAt(*next_ts);
    if (state_.current_ts_ms > state_.max_played_ts_ms) {
        state_.max_played_ts_ms = state_.current_ts_ms;
    }
    SyncAdaptiveLoadBudget();

    if (on_changed_) {
        on_changed_();
    }
    return true;
}

bool PlaybackController::StepPrev() {
    SyncBoundsFromPipeline();
    if (!state_.has_data) {
        return false;
    }

    if (state_.status == PlaybackStatus::Playing) {
        state_.status = PlaybackStatus::Paused;
        state_.actual_speed = 0.0;
        state_.actual_speed_text = "0.0x";
    }

    const auto prev_ts = store_.FindPrevTimestamp(state_.current_ts_ms, state_.step_filter);
    if (!prev_ts.has_value()) {
        return false;
    }

    RefreshSnapshotAt(*prev_ts);
    if (on_changed_) {
        on_changed_();
    }
    return true;
}

bool PlaybackController::SetTargetSpeed(const std::string& speed_label) {
    double parsed_mult = 1.0;
    bool parsed_max = false;
    if (!ParseSpeedLabel(speed_label, parsed_mult, parsed_max)) {
        return false;
    }

    if (!parsed_max) {
        state_.last_normal_speed = speed_label;
    }
    state_.target_speed = parsed_max ? "MAX" : speed_label;
    target_multiplier_ = parsed_mult;
    is_max_speed_ = parsed_max;
    SyncAdaptiveLoadBudget();

    if (on_changed_) {
        on_changed_();
    }
    return true;
}

bool PlaybackController::SetLastNormalSpeed(const std::string& speed_label) {
    double parsed_mult = 1.0;
    bool parsed_max = false;
    if (!ParseSpeedLabel(speed_label, parsed_mult, parsed_max) || parsed_max) {
        return false;
    }

    state_.last_normal_speed = speed_label;
    return true;
}

void PlaybackController::SetStepFilter(const std::string& filter) {
    state_.step_filter = filter.empty() ? "any" : filter;
    if (on_changed_) {
        on_changed_();
    }
}

void PlaybackController::SetAsyncLoadMode(AsyncLoadMode mode) {
    async_load_mode_ = mode;
    state_.async_load_mode = AsyncLoadModeToString(mode);
    SyncAdaptiveLoadBudget();
    if (on_changed_) {
        on_changed_();
    }
}

void PlaybackController::Tick(int64_t wall_dt_ms) {
    if (state_.status == PlaybackStatus::Stopped) {
        return;
    }

    const bool had_data_before = state_.has_data;
    const int64_t prev_loaded_end = state_.loaded_end_ts_ms;
    const bool prev_finished = state_.loading_finished;
    const bool prev_loading_paused = state_.loading_paused;
    const int64_t prev_sim_cursor = state_.sim_cursor_ts_ms;
    const int64_t prev_staging_count = state_.staging_queue_records;
    const uint64_t prev_mem_bytes = state_.approx_memory_bytes;

    SyncBoundsFromPipeline();

    bool changed = (had_data_before != state_.has_data) ||
                   (prev_loaded_end != state_.loaded_end_ts_ms) ||
                   (prev_finished != state_.loading_finished) ||
                   (prev_loading_paused != state_.loading_paused) ||
                   (prev_staging_count != state_.staging_queue_records) ||
                   (prev_mem_bytes != state_.approx_memory_bytes);

    if (!state_.has_data) {
        if (state_.loading_finished) {
            FlushPendingInitLogs(0);
            SyncBoundsFromPipeline();
        }
        if (changed && on_changed_) {
            on_changed_();
        }
        return;
    }

    // 首帧引导：一旦阶段一队列出现首条记录，立即放行起始毫秒数据进入快照与 Workspace
    if (!had_data_before) {
        sim_cursor_ts_ms_ = state_.start_ts_ms;
        sim_cursor_atomic_ts_ms_.store(sim_cursor_ts_ms_);
        FlushPendingInitLogs(state_.start_ts_ms);
        EmitThroughGateUpTo(sim_cursor_ts_ms_);
        state_.current_ts_ms = state_.start_ts_ms;
        state_.max_played_ts_ms = std::max(state_.max_played_ts_ms, sim_cursor_ts_ms_);
        RefreshSnapshotAt(state_.start_ts_ms);
        changed = true;
    } else {
        FlushPendingInitLogs(state_.start_ts_ms);
    }

    const int64_t loader_watermark = staging_queue_.ReadyUntilTsMs();
    const auto tick_start = std::chrono::steady_clock::now();
    auto budget_exceeded = [&tick_start]() -> bool {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - tick_start
        ).count();
        return elapsed >= MAX_MODE_WALL_BUDGET_MS;
    };

    // 阶段二模式 2（独立固定模拟倍速）：无论回放处于播放、暂停还是回看历史，后台模拟闸门始终按固定速率稳步推进
    if (feed_mode_ == FeedMode::FixedSpeed && wall_dt_ms > 0 && !staging_queue_.Empty()) {
        if (fixed_sim_is_max_) {
            // 极速固定模拟模式：在单次 Tick 墙钟预算内按时间块全速放行，既跑出真实极速又不阻塞 UI 渲染
            while (!staging_queue_.Empty()) {
                const int64_t cur_watermark = staging_queue_.ReadyUntilTsMs();
                const int64_t chunk_target =
                    (sim_cursor_ts_ms_ < cur_watermark)
                        ? std::min(cur_watermark, sim_cursor_ts_ms_ + MAX_MODE_CHUNK_SPAN_MS)
                        : cur_watermark;
                const bool emitted = EmitThroughGateUpTo(chunk_target);
                if (chunk_target > sim_cursor_ts_ms_) {
                    sim_cursor_ts_ms_ = chunk_target;
                }
                if (emitted) {
                    changed = true;
                }
                if (!emitted || sim_cursor_ts_ms_ >= cur_watermark || budget_exceeded()) {
                    break;
                }
            }
        } else {
            int64_t next_sim_ts = sim_cursor_ts_ms_;
            fractional_sim_ms_ += static_cast<double>(wall_dt_ms) * fixed_sim_multiplier_;
            const int64_t sim_delta = static_cast<int64_t>(std::floor(fractional_sim_ms_));
            if (sim_delta > 0) {
                fractional_sim_ms_ -= static_cast<double>(sim_delta);
                next_sim_ts = std::min(sim_cursor_ts_ms_ + sim_delta, loader_watermark);
            }
            if (next_sim_ts > sim_cursor_ts_ms_) {
                sim_cursor_ts_ms_ = std::max(sim_cursor_ts_ms_, next_sim_ts);
                if (EmitThroughGateUpTo(sim_cursor_ts_ms_)) {
                    changed = true;
                }
            }
        }
    }

    // 阶段三：回放推进（始终受限于允许的快照上限）
    if (state_.status == PlaybackStatus::Playing && wall_dt_ms > 0) {
        // 使用首帧引导后的有效回放时间戳作为增量基线，避免首帧将 start_ts_ms - 0 误计入瞬时速度
        const int64_t play_base_ts = state_.current_ts_ms;
        // 跟随回放模式下播放上限为阶段一安全水位线；独立模拟模式下播放上限严格不超过当前模拟闸门进度
        const int64_t playback_ceiling = (feed_mode_ == FeedMode::FollowPlayback)
                                             ? std::max(sim_cursor_ts_ms_, loader_watermark)
                                             : sim_cursor_ts_ms_;
        int64_t next_ts = play_base_ts;

        if (is_max_speed_) {
            // 极速模式：在单周期墙钟预算（MAX_MODE_WALL_BUDGET_MS）内按时间块全速推进并放行数据，
            // 周期结束统一刷新一次快照与渲染，既能跑出高于 128x 的真实极速，又为 Qt 交互预留充足时间。
            while (next_ts < playback_ceiling) {
                int64_t step_target =
                    std::min(playback_ceiling, next_ts + MAX_MODE_CHUNK_SPAN_MS);
                if (feed_mode_ == FeedMode::FollowPlayback && step_target > sim_cursor_ts_ms_) {
                    sim_cursor_ts_ms_ = step_target;
                    if (EmitThroughGateUpTo(sim_cursor_ts_ms_)) {
                        changed = true;
                    } else if (step_target < playback_ceiling) {
                        // 若该时间段内无记录（稀疏大跨度数据），直接跳至下一条安全记录避免空转
                        const auto next_staged =
                            staging_queue_.PeekNextMatchingTimestamp(step_target, "any");
                        if (next_staged.has_value() && *next_staged <= playback_ceiling) {
                            step_target = *next_staged;
                            sim_cursor_ts_ms_ = std::max(sim_cursor_ts_ms_, step_target);
                            if (EmitThroughGateUpTo(sim_cursor_ts_ms_)) {
                                changed = true;
                            }
                        }
                    }
                }
                next_ts = step_target;
                if (budget_exceeded()) {
                    break;
                }
            }
            // 若待分发队列中仍有 <= sim_cursor_ts_ms_ 的尾帧（如加载刚结束），一并放行
            if (feed_mode_ == FeedMode::FollowPlayback && !staging_queue_.Empty()) {
                if (EmitThroughGateUpTo(std::max(sim_cursor_ts_ms_, next_ts))) {
                    changed = true;
                }
            }
        } else {
            fractional_data_ms_ += static_cast<double>(wall_dt_ms) * target_multiplier_;
            const int64_t delta_ms = static_cast<int64_t>(std::floor(fractional_data_ms_));
            if (delta_ms > 0) {
                fractional_data_ms_ -= static_cast<double>(delta_ms);
                next_ts = std::min(play_base_ts + delta_ms, playback_ceiling);
            }

            // 跟随回放模式下：仅当播放游标推进超过当前已放行前沿时，同步放行阶段二闸门（往回看历史绝不重复投喂）
            if (feed_mode_ == FeedMode::FollowPlayback && next_ts > sim_cursor_ts_ms_) {
                sim_cursor_ts_ms_ = next_ts;
                if (EmitThroughGateUpTo(sim_cursor_ts_ms_)) {
                    changed = true;
                }
            } else if (feed_mode_ == FeedMode::FollowPlayback && !staging_queue_.Empty()) {
                const auto first_staged = staging_queue_.FirstTsMs();
                if (first_staged.has_value() && *first_staged <= sim_cursor_ts_ms_) {
                    if (EmitThroughGateUpTo(sim_cursor_ts_ms_)) {
                        changed = true;
                    }
                }
            }
        }

        const int64_t advanced_ms = std::max<int64_t>(0, next_ts - play_base_ts);
        if (next_ts != state_.current_ts_ms) {
            RefreshSnapshotAt(next_ts);
            if (state_.current_ts_ms > state_.max_played_ts_ms) {
                state_.max_played_ts_ms = state_.current_ts_ms;
            }
            changed = true;
        }

        UpdateActualSpeedMetrics(wall_dt_ms, advanced_ms);

        // 后台加载完毕、待分发队列排空且播放游标已抵达末尾时自动暂停（保持会话存活至 Stop 以便接收异步尾帧）
        if (state_.loading_finished && staging_queue_.Empty() &&
            state_.current_ts_ms >= state_.loaded_end_ts_ms) {
            state_.status = PlaybackStatus::Paused;
            state_.actual_speed = 0.0;
            state_.actual_speed_text = "0.0x";
            changed = true;
        }
    }

    // 统计实际模拟投喂速率（待分发队列真正经由闸门下发给 Workspace 的数据时间推进速度）
    if (wall_dt_ms > 0) {
        const std::string prev_sim_speed_text = state_.actual_sim_speed_text;
        if (state_.loading_finished && staging_queue_.Empty()) {
            state_.actual_sim_speed = 0.0;
            state_.actual_sim_speed_text = "0.0x";
            sim_speed_window_wall_ms_ = 0;
            sim_speed_window_data_ms_ = 0;
        } else {
            const int64_t sim_advanced_ms =
                had_data_before ? std::max<int64_t>(0, sim_cursor_ts_ms_ - prev_sim_cursor) : 0;
            UpdateActualSimSpeedMetrics(wall_dt_ms, sim_advanced_ms);
        }
        if (state_.actual_sim_speed_text != prev_sim_speed_text) {
            changed = true;
        }
    }

    // 若后台异步算法线程新发布了输出到快照仓库，立即重算当前快照刷新视口与日志面板
    const uint64_t current_async_seq = async_publish_seq_.load();
    if (current_async_seq != last_seen_async_seq_) {
        last_seen_async_seq_ = current_async_seq;
        RefreshSnapshotAt(state_.current_ts_ms);
        changed = true;
    }

    SyncAdaptiveLoadBudget();
    SyncBoundsFromPipeline();
    if (prev_sim_cursor != state_.sim_cursor_ts_ms ||
        prev_loading_paused != state_.loading_paused) {
        changed = true;
    }

    if (changed && on_changed_) {
        on_changed_();
    }
}

CombinedMemoryStats PlaybackController::GetMemoryStats() const {
    CombinedMemoryStats stats;
    std::unordered_set<const DataPayload*> seen_payloads;
    uint64_t dedup_bytes = 0;
    int64_t total_refs = 0;

    staging_queue_.CollectMemoryStats(stats.staging_queue, seen_payloads, dedup_bytes, total_refs);
    store_.CollectMemoryStats(stats.snapshot_store, seen_payloads, dedup_bytes, total_refs);

    stats.deduplicated_payload_bytes = dedup_bytes;
    stats.total_record_overhead_bytes =
        stats.staging_queue.record_overhead_bytes + stats.snapshot_store.record_overhead_bytes;
    stats.total_estimated_bytes =
        stats.deduplicated_payload_bytes + stats.total_record_overhead_bytes;
    stats.unique_payload_count = static_cast<int64_t>(seen_payloads.size());
    stats.total_payload_refs = total_refs;
    return stats;
}

std::vector<std::string> PlaybackController::ListStepOptions() const {
    std::vector<std::string> options;
    options.push_back("any");

    // 从时间轴仓库枚举全部已发现轨道；若不同数据类型重名 Topic，自动补全 "type:topic" 消除歧义
    const auto descriptors = store_.ListTopics();
    std::map<std::string, int> name_counts;
    for (const auto& desc : descriptors) {
        ++name_counts[desc.topic];
    }

    for (const auto& desc : descriptors) {
        if (name_counts[desc.topic] > 1) {
            options.push_back(DataTypeToString(desc.data_type) + ":" + desc.topic);
        } else {
            options.push_back(desc.topic);
        }
    }

    return options;
}

void PlaybackController::SyncBoundsFromPipeline() {
    const TimelineBounds store_bounds = store_.GetBounds();
    const auto queue_first = staging_queue_.FirstTsMs();
    const bool has_any = store_bounds.has_data || queue_first.has_value();

    state_.has_data = has_any;
    if (has_any) {
        if (store_bounds.has_data && queue_first.has_value()) {
            state_.start_ts_ms = std::min(store_bounds.start_ts_ms, *queue_first);
        } else if (store_bounds.has_data) {
            state_.start_ts_ms = store_bounds.start_ts_ms;
        } else {
            state_.start_ts_ms = *queue_first;
        }
        state_.loaded_end_ts_ms =
            std::max(store_bounds.loaded_end_ts_ms, staging_queue_.LoadedEndTsMs());
        state_.ready_until_ts_ms =
            std::max(store_bounds.ready_until_ts_ms, staging_queue_.ReadyUntilTsMs());
    } else {
        state_.start_ts_ms = 0;
        state_.loaded_end_ts_ms = 0;
        state_.ready_until_ts_ms = 0;
    }

    state_.sim_cursor_ts_ms = sim_cursor_ts_ms_;
    if (has_any && sim_cursor_ts_ms_ > state_.max_played_ts_ms) {
        state_.max_played_ts_ms = sim_cursor_ts_ms_;
    }

    state_.loading = loader_.IsRunning();
    state_.loading_paused = loader_.IsAdaptivePaused();
    state_.loading_finished = loader_.IsFinished();
    state_.async_load_mode = AsyncLoadModeToString(async_load_mode_);
    state_.staging_queue_records = static_cast<int64_t>(staging_queue_.Size());
    state_.approx_memory_bytes = staging_queue_.ApproxMemoryBytes() + store_.ApproxMemoryBytes();
}

AdaptiveLoadBudget PlaybackController::BuildAdaptiveLoadBudget() const {
    AdaptiveLoadBudget budget;
    budget.mode = async_load_mode_;

    if (async_load_mode_ == AsyncLoadMode::FullSpeed) {
        budget.unlimited = true;
        return budget;
    }

    const bool playback_active = (state_.status == PlaybackStatus::Playing);
    const double playback_rate = playback_active ? target_multiplier_ : 0.0;
    const bool playback_max = playback_active && is_max_speed_;

    const bool sim_independent = (feed_mode_ == FeedMode::FixedSpeed);
    const double sim_rate = sim_independent ? fixed_sim_multiplier_ : 0.0;
    const bool sim_max = sim_independent && fixed_sim_is_max_;

    // 播放 / 仿真谁快就以谁为准：
    // - FollowPlayback 下由回放直接拉动，回放 MAX 时放开全速加载；
    // - FixedSpeed 下由独立模拟闸门消耗待分发队列，模拟 MAX 时放开全速加载，
    //   常规倍速下以 max(仿真前瞻需求, 受限回放前瞻需求) 为准。
    if ((!sim_independent && playback_max) || sim_max) {
        budget.unlimited = true;
        return budget;
    }

    budget.unlimited = false;

    const double init_rate = sim_independent ? sim_rate : playback_rate;
    budget.initial_lookahead_ms = ComputeAdaptiveHighBufferMs(init_rate);

    if (!state_.has_data) {
        budget.has_target = false;
        return budget;
    }

    budget.has_target = true;

    int64_t resume_ts = state_.current_ts_ms + ComputeAdaptiveLowBufferMs(playback_rate);
    int64_t target_ts = state_.current_ts_ms + ComputeAdaptiveHighBufferMs(playback_rate);

    if (sim_independent) {
        const int64_t sim_resume_ts = sim_cursor_ts_ms_ + ComputeAdaptiveLowBufferMs(sim_rate);
        const int64_t sim_target_ts = sim_cursor_ts_ms_ + ComputeAdaptiveHighBufferMs(sim_rate);
        const double capped_pb_rate =
            playback_max ? sim_rate : std::min(playback_rate, sim_rate);
        const int64_t pb_resume_ts =
            state_.current_ts_ms + ComputeAdaptiveLowBufferMs(capped_pb_rate);
        const int64_t pb_target_ts =
            state_.current_ts_ms + ComputeAdaptiveHighBufferMs(capped_pb_rate);
        resume_ts = std::max(sim_resume_ts, pb_resume_ts);
        target_ts = std::max(sim_target_ts, pb_target_ts);
    }

    if (step_demand_ts_ms_ > 0) {
        resume_ts = std::max(resume_ts, step_demand_ts_ms_);
        target_ts = std::max(target_ts, step_demand_ts_ms_);
    }

    budget.resume_watermark_ts_ms = resume_ts;
    budget.target_watermark_ts_ms = std::max(resume_ts, target_ts);
    return budget;
}

void PlaybackController::SyncAdaptiveLoadBudget() {
    loader_.UpdateAdaptiveBudget(BuildAdaptiveLoadBudget());
}

bool PlaybackController::EmitThroughGateUpTo(int64_t target_ts_ms) {
    std::vector<DataRecord> ready_batch = staging_queue_.PopUpTo(target_ts_ms);
    if (ready_batch.empty()) {
        return false;
    }

    const int64_t batch_end_ts = ready_batch.back().data_ts_ms;
    const bool need_dispatch = active_sim_ctx_ && active_sim_ctx_->HasSubscribers();

    // 统一分发闸门：同一时刻将默认 /input/... 写入快照中心，并同步/非阻塞投喂给当前仿真实例
    std::vector<DataRecord> dispatch_copy;
    if (need_dispatch) {
        dispatch_copy = ready_batch;
    }
    store_.AppendSortedBatch(std::move(ready_batch), batch_end_ts);

    if (need_dispatch) {
        for (const auto& raw_rec : dispatch_copy) {
            active_sim_ctx_->DispatchInput(raw_rec);
        }
    }

    sim_cursor_ts_ms_ = std::max(sim_cursor_ts_ms_, batch_end_ts);
    sim_cursor_atomic_ts_ms_.store(sim_cursor_ts_ms_);
    state_.sim_cursor_ts_ms = sim_cursor_ts_ms_;
    if (sim_cursor_ts_ms_ > state_.max_played_ts_ms) {
        state_.max_played_ts_ms = sim_cursor_ts_ms_;
    }
    return true;
}

void PlaybackController::TeardownWorkspaceSession() {
    session_active_.store(false);
    if (active_workspace_) {
        active_workspace_->OnStop();
        active_workspace_.reset();
    }
    active_sim_ctx_.reset();
    std::lock_guard<std::mutex> lock(pending_init_logs_mutex_);
    pending_init_logs_.clear();
}

void PlaybackController::FlushPendingInitLogs(int64_t anchor_ts_ms) {
    std::vector<DataRecord> pending;
    {
        std::lock_guard<std::mutex> lock(pending_init_logs_mutex_);
        if (pending_init_logs_.empty()) {
            return;
        }
        pending.swap(pending_init_logs_);
    }
    for (auto& rec : pending) {
        rec.data_ts_ms = anchor_ts_ms;
        rec.arrival_ts_ms = anchor_ts_ms;
        store_.AppendRecord(std::move(rec));
    }
    async_publish_seq_.fetch_add(1);
}

void PlaybackController::RefreshSnapshotAt(int64_t ts_ms) {
    state_.current_ts_ms = ts_ms;
    if (state_.has_data && ts_ms > state_.max_viewed_ts_ms) {
        state_.max_viewed_ts_ms = ts_ms;
    }
    current_snapshot_ = store_.BuildSnapshot(ts_ms);
}

void PlaybackController::UpdateActualSpeedMetrics(int64_t wall_dt_ms, int64_t advanced_data_ms) {
    speed_window_wall_ms_ += wall_dt_ms;
    speed_window_data_ms_ += advanced_data_ms;

    if (speed_window_wall_ms_ >= ACTUAL_SPEED_UPDATE_INTERVAL_MS) {
        const double measured =
            static_cast<double>(speed_window_data_ms_) / static_cast<double>(speed_window_wall_ms_);
        state_.actual_speed = measured;
        state_.actual_speed_text = FormatSpeedText(measured);

        speed_window_wall_ms_ = 0;
        speed_window_data_ms_ = 0;
    }
}

void PlaybackController::UpdateActualSimSpeedMetrics(int64_t wall_dt_ms, int64_t advanced_sim_ms) {
    sim_speed_window_wall_ms_ += wall_dt_ms;
    sim_speed_window_data_ms_ += advanced_sim_ms;

    if (sim_speed_window_wall_ms_ >= ACTUAL_SPEED_UPDATE_INTERVAL_MS) {
        const double measured = static_cast<double>(sim_speed_window_data_ms_) /
                                static_cast<double>(sim_speed_window_wall_ms_);
        state_.actual_sim_speed = measured;
        state_.actual_sim_speed_text = FormatSpeedText(measured);

        sim_speed_window_wall_ms_ = 0;
        sim_speed_window_data_ms_ = 0;
    }
}

bool PlaybackController::ParseSpeedLabel(const std::string& label,
                                         double& out_multiplier,
                                         bool& out_is_max) {
    if (label == "MAX" || label == "Max" || label == "max") {
        out_is_max = true;
        out_multiplier = 0.0;
        return true;
    }

    if (label.size() < 2 || (label.back() != 'x' && label.back() != 'X')) {
        return false;
    }

    try {
        const double val = std::stod(label.substr(0, label.size() - 1));
        if (!std::isfinite(val) || val <= 0.0) {
            return false;
        }
        out_is_max = false;
        out_multiplier = val;
        return true;
    } catch (...) {
        return false;
    }
}

std::string PlaybackController::FormatSpeedText(double speed) {
    // 保留底层 actual_speed / actual_sim_speed 原始浮点数不变，仅对展示字符串封顶：超过 1000.0x 显示无穷大符号 ∞
    if (!std::isfinite(speed) || speed > MAX_DISPLAY_SPEED_MULTIPLIER) {
        return "\xE2\x88\x9E";
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1) << std::max(0.0, speed) << 'x';
    return oss.str();
}

}  // namespace robot_replay
