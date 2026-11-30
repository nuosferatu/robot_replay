#include "core/storage/dual_buffer_loader.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <limits>

#include "core/parsers/builtin_parsers.h"

namespace robot_replay {

namespace {

// 统计当前窗口排序前存在多少处时间戳逆序，用于过程可视化诊断
int64_t CountOutOfOrderTransitions(const std::vector<DataRecord>& window) {
    int64_t count = 0;
    for (size_t i = 1; i < window.size(); ++i) {
        if (window[i].data_ts_ms < window[i - 1].data_ts_ms) {
            ++count;
        }
    }
    return count;
}

}  // namespace

DualBufferLoader::DualBufferLoader(OrderedStagingQueue& staging_queue, DualBufferConfig config)
    : staging_queue_(staging_queue), config_(config) {}

DualBufferLoader::~DualBufferLoader() {
    StopAndReset();
}

bool DualBufferLoader::Start(const std::filesystem::path& directory,
                             JsonValue workspace_config,
                             ProgressCallback on_progress) {
    StopAndReset();

    if (directory.empty() || !std::filesystem::exists(directory) ||
        !std::filesystem::is_directory(directory)) {
        return false;
    }

    AsyncLoadMode initial_mode = AsyncLoadMode::FullSpeed;
    bool initial_unlimited = true;
    int64_t initial_target = 0;
    {
        std::lock_guard<std::mutex> lock(budget_mutex_);
        initial_mode = budget_.mode;
        initial_unlimited = (budget_.mode == AsyncLoadMode::FullSpeed) || budget_.unlimited;
        initial_target = budget_.has_target ? budget_.target_watermark_ts_ms : 0;
    }

    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        stats_ = BufferStats{};
        stats_.running = true;
        stats_.finished = false;
        stats_.adaptive_paused = false;
        stats_.load_mode = AsyncLoadModeToString(initial_mode);
        stats_.adaptive_target_ts_ms = initial_unlimited ? 0 : initial_target;
        stats_.active_directory = directory.string();
    }

    stop_requested_.store(false);
    running_.store(true);
    finished_.store(false);
    adaptive_paused_.store(false);

    worker_ = std::thread(
        &DualBufferLoader::WorkerLoop,
        this,
        directory,
        std::move(workspace_config),
        std::move(on_progress)
    );
    return true;
}

void DualBufferLoader::UpdateAdaptiveBudget(const AdaptiveLoadBudget& budget) {
    {
        std::lock_guard<std::mutex> lock(budget_mutex_);
        budget_ = budget;
    }
    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        stats_.load_mode = AsyncLoadModeToString(budget.mode);
        stats_.adaptive_target_ts_ms =
            (budget.mode == AsyncLoadMode::FullSpeed || budget.unlimited || !budget.has_target)
                ? 0
                : budget.target_watermark_ts_ms;
    }
    budget_cv_.notify_all();
}

void DualBufferLoader::StopAndReset() {
    {
        std::lock_guard<std::mutex> lock(budget_mutex_);
        stop_requested_.store(true);
    }
    budget_cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    running_.store(false);
    finished_.store(false);
    adaptive_paused_.store(false);

    std::lock_guard<std::mutex> lock(stats_mutex_);
    stats_ = BufferStats{};
}

BufferStats DualBufferLoader::GetStats() const {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    return stats_;
}

void DualBufferLoader::WorkerLoop(std::filesystem::path directory,
                                  JsonValue workspace_config,
                                  ProgressCallback on_progress) {
    // 1. 扫描目录并为每个匹配文件绑定已启用的解析器；在当前工作区配置中禁用的解析器直接跳过，不执行初始化
    struct ActiveSource {
        std::unique_ptr<IFileParser> parser;
        std::deque<DataRecord> pending;
        int64_t min_pending_ts_ms = std::numeric_limits<int64_t>::max();
        bool eof = false;

        void RefreshMinTs() {
            if (pending.empty()) {
                min_pending_ts_ms = std::numeric_limits<int64_t>::max();
                return;
            }
            int64_t min_ts = pending.front().data_ts_ms;
            const size_t scan_limit = std::min<size_t>(pending.size(), 8);
            for (size_t i = 1; i < scan_limit; ++i) {
                min_ts = std::min(min_ts, pending[i].data_ts_ms);
            }
            min_pending_ts_ms = min_ts;
        }
    };

    std::vector<std::filesystem::path> entries;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec)) {
        if (entry.is_regular_file() || entry.is_directory()) {
            entries.push_back(entry.path());
        }
    }
    std::sort(entries.begin(), entries.end());

    std::vector<ActiveSource> sources;
    for (const auto& entry_path : entries) {
        auto candidates = CreateBuiltinParsers();
        for (auto& parser : candidates) {
            if (!parser || !IsParserEnabledInConfig(workspace_config, parser->Name())) {
                continue;
            }
            if (parser->CanParse(entry_path) && parser->Open(entry_path)) {
                ActiveSource src;
                src.parser = std::move(parser);
                sources.push_back(std::move(src));
                break;
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        stats_.files_opened = static_cast<int64_t>(sources.size());
    }

    // 双层 Buffer：各文件按时间前沿对齐预读入后备队列，优先推进最慢文件，
    // 前台窗口按所有未结束文件中“最慢文件的时间戳”作为安全水位线推出，杜绝快文件虚高水位线与跨分钟乱序。
    std::vector<DataRecord> front_window;
    const size_t capacity = std::max<size_t>(8, config_.front_window_capacity);
    const size_t emit_count = std::max<size_t>(
        1,
        static_cast<size_t>(static_cast<double>(capacity) * config_.flush_ratio)
    );
    const size_t batch_size = std::max<size_t>(1, config_.read_batch_per_file);
    const size_t pull_burst = std::max<size_t>(1, std::min<size_t>(batch_size, capacity / 8));

    auto refill_source = [&](ActiveSource& src) {
        if (src.eof || !src.pending.empty() || stop_requested_.load()) {
            return;
        }
        std::vector<DataRecord> chunk;
        chunk.reserve(batch_size);
        if (src.parser->ReadNextBatch(batch_size, chunk) && !chunk.empty()) {
            for (auto& rec : chunk) {
                src.pending.push_back(std::move(rec));
            }
            src.RefreshMinTs();
        } else {
            src.eof = true;
            src.min_pending_ts_ms = std::numeric_limits<int64_t>::max();
            src.parser->Close();
        }
    };

    // 预读所有源的首批记录，获取每个文件的初始时间前沿
    bool has_first_ts = false;
    int64_t first_ts_ms = std::numeric_limits<int64_t>::max();
    for (auto& src : sources) {
        refill_source(src);
        if (!src.pending.empty()) {
            has_first_ts = true;
            first_ts_ms = std::min(first_ts_ms, src.min_pending_ts_ms);
        }
    }

    bool has_committed_watermark = false;
    int64_t committed_watermark_ts = 0;
    bool in_load_burst = true;

    // 迟滞双水位自适应评估（调用前必须持有 budget_mutex_）：
    // 返回 {should_pause, effective_target_ts_ms}
    auto evaluate_adaptive_state_locked = [&]() -> std::pair<bool, int64_t> {
        if (stop_requested_.load() ||
            budget_.mode == AsyncLoadMode::FullSpeed ||
            budget_.unlimited) {
            in_load_burst = true;
            return {false, std::numeric_limits<int64_t>::max()};
        }

        if (!has_committed_watermark) {
            in_load_burst = true;
            if (has_first_ts) {
                return {false, first_ts_ms + std::max<int64_t>(1000, budget_.initial_lookahead_ms)};
            }
            return {false, std::numeric_limits<int64_t>::max()};
        }

        int64_t effective_resume_ts = budget_.resume_watermark_ts_ms;
        int64_t effective_target_ts = budget_.target_watermark_ts_ms;
        if (!budget_.has_target) {
            const int64_t init_high = std::max<int64_t>(1000, budget_.initial_lookahead_ms);
            const int64_t init_low = std::max<int64_t>(500, init_high / 2);
            effective_resume_ts = first_ts_ms + init_low;
            effective_target_ts = first_ts_ms + init_high;
        }

        if (in_load_burst) {
            if (committed_watermark_ts >= effective_target_ts) {
                in_load_burst = false;
                return {true, effective_target_ts};
            }
            return {false, effective_target_ts};
        }

        if (committed_watermark_ts < effective_resume_ts) {
            in_load_burst = true;
            return {false, effective_target_ts};
        }
        return {true, effective_target_ts};
    };

    auto compute_slowest_active_ts = [&]() -> std::pair<bool, int64_t> {
        bool has_active = false;
        int64_t slowest_ts = std::numeric_limits<int64_t>::max();
        for (const auto& src : sources) {
            if (!src.pending.empty()) {
                has_active = true;
                slowest_ts = std::min(slowest_ts, src.min_pending_ts_ms);
            }
        }
        return {has_active, slowest_ts};
    };

    auto commit_slice = [&](size_t count_to_commit, bool final_flush) {
        if (front_window.empty() || count_to_commit == 0) {
            return;
        }

        const int64_t inversions = CountOutOfOrderTransitions(front_window);
        std::stable_sort(
            front_window.begin(),
            front_window.end(),
            [](const DataRecord& a, const DataRecord& b) {
                return a.data_ts_ms < b.data_ts_ms;
            }
        );

        size_t actual_count = std::min(count_to_commit, front_window.size());
        const auto [has_active, slowest_active_ts] = compute_slowest_active_ts();
        if (!final_flush && has_active) {
            // 仅推出时间戳不超过最慢活跃文件前沿的安全记录；若窗口异常堆积（例如单文件存在大时间断层），保底推出避免内存膨胀
            size_t safe_count = 0;
            while (safe_count < actual_count &&
                   front_window[safe_count].data_ts_ms <= slowest_active_ts) {
                ++safe_count;
            }
            if (safe_count > 0) {
                actual_count = safe_count;
            } else if (front_window.size() < capacity * 4) {
                return;
            }
        }

        std::vector<DataRecord> ready_batch;
        ready_batch.reserve(actual_count);

        for (size_t i = 0; i < actual_count; ++i) {
            ready_batch.push_back(std::move(front_window[i]));
        }
        front_window.erase(
            front_window.begin(),
            front_window.begin() + static_cast<std::ptrdiff_t>(actual_count)
        );

        int64_t watermark_ts = ready_batch.back().data_ts_ms;
        if (!final_flush && has_active) {
            // 安全水位线严格以最慢活跃文件为准，绝不被跑得快的文件虚高拉前
            watermark_ts = std::min(watermark_ts, slowest_active_ts);
        }

        const size_t committed_count = ready_batch.size();
        staging_queue_.PushSortedBatch(std::move(ready_batch), watermark_ts);
        if (!has_committed_watermark) {
            has_committed_watermark = true;
            committed_watermark_ts = watermark_ts;
        } else {
            committed_watermark_ts = std::max(committed_watermark_ts, watermark_ts);
        }

        BufferStats snapshot_stats;
        {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            stats_.records_committed += static_cast<int64_t>(committed_count);
            stats_.reorder_flushes += 1;
            stats_.out_of_order_fixed += inversions;
            stats_.watermark_ts_ms = watermark_ts;
            if (final_flush) {
                stats_.running = false;
                stats_.finished = true;
                stats_.adaptive_paused = false;
            }
            snapshot_stats = stats_;
        }

        if (on_progress) {
            on_progress(snapshot_stats);
        }
    };

    // 2. 主循环：每步优先从当前时间戳最落后的文件拉取记录进入前台窗口，保证多文件齐头并进
    while (!stop_requested_.load()) {
        // 自适应背压闸门：当已提交安全水位达到高水位时休眠，待降至低水位、切换全速模式或 Stop 时唤醒
        int64_t adaptive_target_ts = std::numeric_limits<int64_t>::max();
        bool adaptive_active = false;
        {
            std::unique_lock<std::mutex> lock(budget_mutex_);
            auto eval = evaluate_adaptive_state_locked();
            if (eval.first) {
                const AsyncLoadMode paused_mode = budget_.mode;
                const int64_t paused_target = eval.second;
                adaptive_paused_.store(true);
                lock.unlock();
                {
                    std::lock_guard<std::mutex> s_lock(stats_mutex_);
                    stats_.adaptive_paused = true;
                    stats_.load_mode = AsyncLoadModeToString(paused_mode);
                    stats_.adaptive_target_ts_ms = paused_target;
                }
                lock.lock();
                budget_cv_.wait(lock, [&]() {
                    eval = evaluate_adaptive_state_locked();
                    return !eval.first;
                });
                adaptive_paused_.store(false);
                const AsyncLoadMode resumed_mode = budget_.mode;
                const int64_t resumed_target = eval.second;
                const bool is_unlim =
                    (resumed_mode == AsyncLoadMode::FullSpeed) || budget_.unlimited;
                lock.unlock();
                {
                    std::lock_guard<std::mutex> s_lock(stats_mutex_);
                    stats_.adaptive_paused = false;
                    stats_.load_mode = AsyncLoadModeToString(resumed_mode);
                    stats_.adaptive_target_ts_ms = is_unlim ? 0 : resumed_target;
                }
                adaptive_active = !is_unlim;
                adaptive_target_ts = resumed_target;
            } else {
                adaptive_active =
                    (budget_.mode == AsyncLoadMode::Adaptive) && !budget_.unlimited;
                adaptive_target_ts = eval.second;
            }
        }
        if (stop_requested_.load()) {
            break;
        }

        size_t best_idx = sources.size();
        int64_t best_ts = std::numeric_limits<int64_t>::max();
        for (size_t i = 0; i < sources.size(); ++i) {
            if (!sources[i].pending.empty() && sources[i].pending.front().data_ts_ms < best_ts) {
                best_ts = sources[i].pending.front().data_ts_ms;
                best_idx = i;
            }
        }

        if (best_idx == sources.size()) {
            break;
        }

        auto& chosen = sources[best_idx];
        size_t pulled = 0;
        const int64_t burst_ts_limit = best_ts + 50;
        while (!chosen.pending.empty() && pulled < pull_burst) {
            if (pulled > 0 && chosen.pending.front().data_ts_ms > burst_ts_limit) {
                break;
            }
            front_window.push_back(std::move(chosen.pending.front()));
            chosen.pending.pop_front();
            ++pulled;
        }

        if (chosen.pending.empty()) {
            refill_source(chosen);
        } else {
            chosen.RefreshMinTs();
        }

        if (pulled > 0) {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            stats_.records_read += static_cast<int64_t>(pulled);
        }

        // 前台排序窗口满载时，排序并推出安全有序前缀，保留末尾 20% 吸收局部乱序
        if (front_window.size() >= capacity) {
            const size_t size_before = front_window.size();
            commit_slice(emit_count, false);
            if (front_window.size() == size_before && config_.throttle_delay_ms > 0) {
                // 等待最慢文件追赶时不空转休眠
                continue;
            }
        } else if (adaptive_active && !front_window.empty() &&
                   adaptive_target_ts < std::numeric_limits<int64_t>::max()) {
            // 自适应模式下，若所有活跃文件的下一待读时间戳均已推进至目标高水位（或全部读完），
            // 即使前台窗口尚未攒满，也立即提交安全前缀，避免低频日志卡在窗口内无法及时进入休眠
            const auto [has_active, slowest_active_ts] = compute_slowest_active_ts();
            if (!has_active || slowest_active_ts >= adaptive_target_ts) {
                commit_slice(front_window.size(), false);
            }
        }

        if (config_.throttle_delay_ms > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(config_.throttle_delay_ms));
        }
    }

    // 3. 文件全部读完后，将前台窗口剩余 20% 排序并一次性收尾提交
    if (!stop_requested_.load()) {
        if (!front_window.empty()) {
            commit_slice(front_window.size(), true);
        } else {
            BufferStats final_stats;
            {
                std::lock_guard<std::mutex> lock(stats_mutex_);
                stats_.running = false;
                stats_.finished = true;
                stats_.adaptive_paused = false;
                final_stats = stats_;
            }
            if (on_progress) {
                on_progress(final_stats);
            }
        }
        staging_queue_.MarkFinished();
        finished_.store(true);
    }

    adaptive_paused_.store(false);
    for (auto& src : sources) {
        src.parser->Close();
    }
    running_.store(false);
}

}  // namespace robot_replay
