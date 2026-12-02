#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "algo/algo_module.h"
#include "rpc/algo_runner.h"

namespace {

std::atomic<bool> g_stop_requested{false};

void SignalHandler(int /*signum*/) {
    g_stop_requested.store(true);
}

// 外部独立 CMake 子工程接入范例：
// 演示 IAlgoLogger 注入、AlgoVirtualClock 虚拟时钟、早期输出缓存、OccupancyMap3D 与逐图元着色输出、以及 Flush() 尾部排空。
class ExampleExternalAlgo final : public robot_replay::algo::IAlgoModule {
public:
    explicit ExampleExternalAlgo(std::string default_prefix)
        : default_prefix_(std::move(default_prefix)) {}

    robot_replay::algo::AlgoCapabilities Capabilities() const override {
        robot_replay::algo::AlgoCapabilities caps;
        caps.name = "external_algo_example";
        caps.version = "0.1.0";
        caps.default_output_prefix = default_prefix_;
        caps.subscriptions.push_back(
            {robot_replay::algo::DataType::Pose3D, "*"}
        );
        return caps;
    }

    bool Init(const robot_replay::algo::AlgoInitConfig& config,
              OutputCallback on_output,
              std::string& /*out_error*/) override {
        std::lock_guard<std::mutex> lock(mutex_);
        prefix_ = config.output_prefix.empty() ? default_prefix_ : config.output_prefix;
        on_output_ = std::move(on_output);

        // 演示：将第三方 SDK 的 logger 回调绑定到宿主注入的 Logger()，无需在算法侧过滤，直接完整回传原文
        EmitLog(0, "1, 1000 42 ExampleExternalAlgo:38 [INFO] Initialized session " + config.session_id);
        return true;
    }

    void OnInput(const robot_replay::algo::AlgoMessage& message) override {
        OutputCallback cb;
        std::string prefix;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cb = on_output_;
            prefix = prefix_;
        }
        if (!cb) {
            return;
        }

        // 演示：通过 VirtualClock() 驱动第三方 SDK 内部时钟（例如 rock_perceptor_set_chrono）
        const int64_t now_ms = VirtualClock() ? VirtualClock()->NowMs() : message.data_ts_ms;
        EmitLog(now_ms,
                "2, " + std::to_string(now_ms) + " 42 ExampleExternalAlgo:60 [DEBUG] Received " +
                    message.topic);

        if (const auto* pose = std::get_if<robot_replay::algo::Pose3D>(&message.payload)) {
            robot_replay::algo::OccupancyMap3D occ;
            occ.voxel_size_x = 0.1f;
            occ.voxel_size_y = 0.1f;
            occ.voxel_size_z = 0.1f;
            robot_replay::algo::Voxel3D voxel;
            voxel.x = static_cast<float>(pose->x);
            voxel.y = static_cast<float>(pose->y);
            voxel.z = static_cast<float>(pose->z) + 0.1f;
            voxel.value = 1.0f;
            voxel.color = robot_replay::algo::ColorRGBA{0.2f, 0.85f, 0.4f, 0.9f};
            occ.voxels.push_back(voxel);

            robot_replay::algo::AlgoMessage out;
            out.topic = prefix + "/occupancy_map_3d";
            out.data_type = robot_replay::algo::DataType::OccupancyMap3D;
            out.data_ts_ms = message.data_ts_ms;
            out.arrival_ts_ms = message.data_ts_ms;
            out.frame_id = "map";
            out.payload = std::move(occ);
            cb(std::move(out));
        }
    }

    void Flush() override {
        // 异步多线程算法应在此等待内部工作队列/DAG 计算完成并回传尾部输出
        EmitLog(0, "3, 0 42 ExampleExternalAlgo:92 [INFO] Flush complete");
    }

    void Shutdown() override {
        std::lock_guard<std::mutex> lock(mutex_);
        on_output_ = nullptr;
    }

private:
    std::string default_prefix_;
    std::mutex mutex_;
    std::string prefix_;
    OutputCallback on_output_;
};

}  // namespace

int main(int argc, char* argv[]) {
    std::string listen_address = "127.0.0.1:50052";
    std::string output_prefix = "/external";
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if ((arg == "--listen" || arg == "-l") && i + 1 < argc) {
            listen_address = argv[++i];
        } else if ((arg == "--output-prefix" || arg == "-p") && i + 1 < argc) {
            output_prefix = argv[++i];
        }
    }

    std::signal(SIGINT, SignalHandler);
    std::signal(SIGTERM, SignalHandler);

    auto algo = std::make_unique<ExampleExternalAlgo>(output_prefix);
    robot_replay::rpc::AlgoRunner runner(std::move(algo));

    std::string err;
    if (!runner.Start(listen_address, err)) {
        std::cerr << "[external_algo_server] " << err << "\n";
        return 1;
    }

    while (!g_stop_requested.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    runner.Shutdown();
    return 0;
}
