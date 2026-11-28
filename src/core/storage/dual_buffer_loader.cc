#include "core/storage/dual_buffer_loader.h"

#include <algorithm>
#include <chrono>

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

    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        stats_ = BufferStats{};
        stats_.running = true;
        stats_.finished = false;
        stats_.active_directory = directory.string();
    }

    stop_requested_.store(false);
    running_.store(true);
    finished_.store(false);

    worker_ = std::thread(
        &DualBufferLoader::WorkerLoop,
        this,
        directory,
        std::move(workspace_config),
        std::move(on_progress)
    );
    return true;
}

void DualBufferLoader::StopAndReset() {
    stop_requested_.store(true);
    if (worker_.joinable()) {
        worker_.join();
    }
    running_.store(false);
    finished_.store(false);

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
        bool eof = false;
    };

    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec)) {
        if (entry.is_regular_file()) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());

    std::vector<ActiveSource> sources;
    for (const auto& file_path : files) {
        auto candidates = CreateBuiltinParsers();
        for (auto& parser : candidates) {
            if (!parser || !IsParserEnabledInConfig(workspace_config, parser->Name())) {
                continue;
            }
            if (parser->CanParse(file_path) && parser->Open(file_path)) {
                sources.push_back({std::move(parser), false});
                break;
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        stats_.files_opened = static_cast<int64_t>(sources.size());
    }

    // 双层 Buffer：backing_buffer 承接文件异步读入，front_window 执行滑动排序与 80% 推出至待分发队列
    std::vector<DataRecord> backing_buffer;
    std::vector<DataRecord> front_window;
    const size_t capacity = std::max<size_t>(8, config_.front_window_capacity);
    const size_t emit_count = std::max<size_t>(
        1,
        static_cast<size_t>(static_cast<double>(capacity) * config_.flush_ratio)
    );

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

        const size_t actual_count = std::min(count_to_commit, front_window.size());
        std::vector<DataRecord> ready_batch;
        ready_batch.reserve(actual_count);

        for (size_t i = 0; i < actual_count; ++i) {
            ready_batch.push_back(std::move(front_window[i]));
        }
        front_window.erase(
            front_window.begin(),
            front_window.begin() + static_cast<std::ptrdiff_t>(actual_count)
        );

        const int64_t watermark_ts = ready_batch.back().data_ts_ms;
        const size_t committed_count = ready_batch.size();
        staging_queue_.PushSortedBatch(std::move(ready_batch), watermark_ts);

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
            }
            snapshot_stats = stats_;
        }

        if (on_progress) {
            on_progress(snapshot_stats);
        }
    };

    // 2. 主循环：轮询所有打开的文件解析器，边读入后备 Buffer 边补满前台窗口重排提交
    while (!stop_requested_.load()) {
        bool any_active = false;
        backing_buffer.clear();

        for (auto& src : sources) {
            if (src.eof || stop_requested_.load()) {
                continue;
            }
            std::vector<DataRecord> chunk;
            if (src.parser->ReadNextBatch(config_.read_batch_per_file, chunk)) {
                any_active = true;
                for (auto& rec : chunk) {
                    backing_buffer.push_back(std::move(rec));
                }
            } else {
                src.eof = true;
                src.parser->Close();
            }
        }

        if (!backing_buffer.empty()) {
            {
                std::lock_guard<std::mutex> lock(stats_mutex_);
                stats_.records_read += static_cast<int64_t>(backing_buffer.size());
            }
            for (auto& rec : backing_buffer) {
                front_window.push_back(std::move(rec));
            }
        }

        // 前台排序窗口满载时，排序并推出前 80% 安全数据，保留末尾 20% 等待下批新帧吸收局部乱序
        while (!stop_requested_.load() && front_window.size() >= capacity) {
            commit_slice(emit_count, false);
        }

        if (!any_active) {
            break;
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
                final_stats = stats_;
            }
            if (on_progress) {
                on_progress(final_stats);
            }
        }
        staging_queue_.MarkFinished();
        finished_.store(true);
    }

    for (auto& src : sources) {
        src.parser->Close();
    }
    running_.store(false);
}

}  // namespace robot_replay
