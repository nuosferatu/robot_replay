#include "core/playback/playback_controller.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace robot_replay {

namespace {

constexpr int64_t ACTUAL_SPEED_UPDATE_INTERVAL_MS = 300;
constexpr int64_t MAX_MODE_STEP_BUDGET_EVENTS = 2;

}  // namespace

PlaybackController::PlaybackController(DualBufferConfig buffer_config)
    : loader_(store_, buffer_config) {}

PlaybackController::~PlaybackController() {
    loader_.StopAndReset();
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
        // 首次播放或 Stop 后重新播放：从绝对洁净状态启动后台异步加载
        store_.Clear();
        current_snapshot_ = WorldSnapshot{};
        state_.has_data = false;
        state_.start_ts_ms = 0;
        state_.current_ts_ms = 0;
        state_.max_played_ts_ms = 0;
        state_.loaded_end_ts_ms = 0;
        state_.ready_until_ts_ms = 0;
        fractional_data_ms_ = 0.0;
        speed_window_wall_ms_ = 0;
        speed_window_data_ms_ = 0;
        state_.actual_speed = 0.0;
        state_.actual_speed_text = "0.0x";

        if (!loader_.Start(state_.log_directory)) {
            return false;
        }
    } else if (state_.status == PlaybackStatus::Paused && state_.has_data &&
               state_.loading_finished && state_.current_ts_ms >= state_.loaded_end_ts_ms) {
        // 已播至末尾后再次点 Play，从头重看已记录快照
        RefreshSnapshotAt(state_.start_ts_ms);
    }

    state_.status = PlaybackStatus::Playing;
    SyncBoundsFromStore();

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

    if (on_changed_) {
        on_changed_();
    }
}

void PlaybackController::Stop() {
    loader_.StopAndReset();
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
    state_.status = PlaybackStatus::Stopped;

    fractional_data_ms_ = 0.0;
    speed_window_wall_ms_ = 0;
    speed_window_data_ms_ = 0;

    if (on_changed_) {
        on_changed_();
    }
}

bool PlaybackController::Seek(int64_t target_ts_ms) {
    SyncBoundsFromStore();
    if (!state_.has_data) {
        return false;
    }

    // 仅允许在已播放并生成快照的区间 [start_ts_ms, max_played_ts_ms] 内自由跳转回看
    const int64_t upper_bound = std::max(state_.start_ts_ms, state_.max_played_ts_ms);
    const int64_t clamped = std::clamp(target_ts_ms, state_.start_ts_ms, upper_bound);
    RefreshSnapshotAt(clamped);

    if (on_changed_) {
        on_changed_();
    }
    return true;
}

bool PlaybackController::StepNext() {
    SyncBoundsFromStore();
    if (!state_.has_data) {
        return false;
    }

    // 单步操作自动切入暂停态，确保逐帧观察稳定
    if (state_.status == PlaybackStatus::Playing) {
        state_.status = PlaybackStatus::Paused;
        state_.actual_speed = 0.0;
        state_.actual_speed_text = "0.0x";
    }

    const auto next_ts = store_.FindNextTimestamp(state_.current_ts_ms, state_.step_filter);
    if (!next_ts.has_value()) {
        return false;
    }

    RefreshSnapshotAt(*next_ts);
    if (state_.current_ts_ms > state_.max_played_ts_ms) {
        state_.max_played_ts_ms = state_.current_ts_ms;
    }

    if (on_changed_) {
        on_changed_();
    }
    return true;
}

bool PlaybackController::StepPrev() {
    SyncBoundsFromStore();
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

void PlaybackController::Tick(int64_t wall_dt_ms) {
    if (state_.status == PlaybackStatus::Stopped) {
        return;
    }

    const bool had_data_before = state_.has_data;
    const int64_t prev_loaded_end = state_.loaded_end_ts_ms;
    const bool prev_finished = state_.loading_finished;
    const int64_t prev_ts = state_.current_ts_ms;

    SyncBoundsFromStore();

    bool changed = (had_data_before != state_.has_data) ||
                   (prev_loaded_end != state_.loaded_end_ts_ms) ||
                   (prev_finished != state_.loading_finished);

    if (!state_.has_data) {
        if (changed && on_changed_) {
            on_changed_();
        }
        return;
    }

    // 首次拿到可播数据时，立刻定位到起始帧并产出首帧快照
    if (!had_data_before) {
        state_.current_ts_ms = state_.start_ts_ms;
        state_.max_played_ts_ms = state_.start_ts_ms;
        RefreshSnapshotAt(state_.start_ts_ms);
        changed = true;
    }

    if (state_.status == PlaybackStatus::Playing && wall_dt_ms > 0) {
        int64_t next_ts = state_.current_ts_ms;

        if (is_max_speed_) {
            // 极速模式：跳过墙钟等待，每个周期连续向前跨步直到追上当前安全水位线
            for (int64_t step = 0; step < MAX_MODE_STEP_BUDGET_EVENTS; ++step) {
                const auto candidate = store_.FindNextTimestamp(next_ts, "any");
                if (!candidate.has_value()) {
                    break;
                }
                next_ts = *candidate;
            }
        } else {
            fractional_data_ms_ += static_cast<double>(wall_dt_ms) * target_multiplier_;
            const int64_t delta_ms = static_cast<int64_t>(std::floor(fractional_data_ms_));
            if (delta_ms > 0) {
                fractional_data_ms_ -= static_cast<double>(delta_ms);
                next_ts = std::min(state_.current_ts_ms + delta_ms, state_.ready_until_ts_ms);
            }
        }

        const int64_t advanced_ms = std::max<int64_t>(0, next_ts - prev_ts);
        if (next_ts != state_.current_ts_ms) {
            RefreshSnapshotAt(next_ts);
            if (state_.current_ts_ms > state_.max_played_ts_ms) {
                state_.max_played_ts_ms = state_.current_ts_ms;
            }
            changed = true;
        }

        UpdateActualSpeedMetrics(wall_dt_ms, advanced_ms);

        // 后台加载完毕且播放游标已抵达末尾时自动暂停，保留完整快照区间供回看
        if (state_.loading_finished && state_.current_ts_ms >= state_.loaded_end_ts_ms) {
            state_.status = PlaybackStatus::Paused;
            state_.actual_speed = 0.0;
            state_.actual_speed_text = "0.0x";
            changed = true;
        }
    }

    if (changed && on_changed_) {
        on_changed_();
    }
}

std::vector<std::string> PlaybackController::ListStepOptions() const {
    std::vector<std::string> options;
    options.push_back("any");

    for (const auto& [topic_name, slice] : current_snapshot_.topics) {
        options.push_back(topic_name);
    }

    return options;
}

void PlaybackController::SyncBoundsFromStore() {
    const TimelineBounds bounds = store_.GetBounds();
    state_.has_data = bounds.has_data;
    state_.start_ts_ms = bounds.start_ts_ms;
    state_.loaded_end_ts_ms = bounds.loaded_end_ts_ms;
    state_.ready_until_ts_ms = bounds.ready_until_ts_ms;
    state_.loading = loader_.IsRunning();
    state_.loading_finished = loader_.IsFinished();
}

void PlaybackController::RefreshSnapshotAt(int64_t ts_ms) {
    state_.current_ts_ms = ts_ms;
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
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1) << std::max(0.0, speed) << 'x';
    return oss.str();
}

}  // namespace robot_replay
