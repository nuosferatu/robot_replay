#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

#include "rpc/algo_runner.h"
#include "tof_dynamic_obstacle_sim.h"

namespace {

std::atomic<bool> g_stop_requested{false};

void SignalHandler(int /*signum*/) {
    g_stop_requested.store(true);
}

void PrintUsage(const char* argv0) {
    std::cerr << "Usage: " << argv0
              << " [--listen <unix:///path.sock | 127.0.0.1:port>]"
              << " [--output-prefix </algo>]"
              << " [--tof-config </path/to/dynamic_obstacle_tof.conf>]\n";
}

}  // namespace

int main(int argc, char* argv[]) {
    std::string listen_address = "127.0.0.1:50051";
    std::string output_prefix = "/algo";
    std::string tof_config_path;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if ((arg == "--listen" || arg == "-l") && i + 1 < argc) {
            listen_address = argv[++i];
        } else if ((arg == "--output-prefix" || arg == "-p") && i + 1 < argc) {
            output_prefix = argv[++i];
        } else if ((arg == "--tof-config" || arg == "-c") && i + 1 < argc) {
            tof_config_path = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            PrintUsage(argv[0]);
            return 0;
        } else {
            std::cerr << "Unknown argument: " << arg << "\n";
            PrintUsage(argv[0]);
            return 1;
        }
    }

    std::signal(SIGINT, SignalHandler);
    std::signal(SIGTERM, SignalHandler);

    auto sim = std::make_unique<robot_replay::sims::TofDynamicObstacleSim>(
        output_prefix, tof_config_path);
    robot_replay::rpc::AlgoRunner runner(std::move(sim));

    std::string err;
    if (!runner.Start(listen_address, err)) {
        std::cerr << "[tof_dynamic_obstacle_sim] " << err << "\n";
        return 1;
    }

    std::cout << "[tof_dynamic_obstacle_sim] Listening on " << runner.ListenAddress()
              << " (bound_port=" << runner.BoundPort()
              << ", output_prefix=" << output_prefix << ")" << std::endl;

    while (!g_stop_requested.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    runner.Shutdown();
    std::cout << "[tof_dynamic_obstacle_sim] Shutdown complete." << std::endl;
    return 0;
}
