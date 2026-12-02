#ifndef ROBOT_REPLAY_SIMS_TOF_DYNAMIC_OBSTACLE_SIM_H_
#define ROBOT_REPLAY_SIMS_TOF_DYNAMIC_OBSTACLE_SIM_H_

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "algo/algo_module.h"
#include "perceptor_msg_types.h"

namespace robot_replay::sims {

// 基于 base_tools_2 NezhaDynamicObstacleTofSim 移植的独立算法进程适配器：
// - 实现纯 C++17 robot_replay::algo::IAlgoModule 接口；
// - 通过 AlgoRunner 暴露标准 gRPC AlgoService，与 Robot Replay 主程序跨进程通信；
// - 对接 libperceptor.a（init / dispatch / callback / finish / set_logger / set_chrono / shared_memory）。
class TofDynamicObstacleSim final : public robot_replay::algo::IAlgoModule {
public:
    explicit TofDynamicObstacleSim(std::string default_output_prefix = "/algo",
                                   std::string default_tof_config_path = "");
    ~TofDynamicObstacleSim() override;

    robot_replay::algo::AlgoCapabilities Capabilities() const override;

    bool Init(const robot_replay::algo::AlgoInitConfig& config,
              OutputCallback on_output,
              std::string& out_error) override;

    void OnStreamReady() override;

    void OnInput(const robot_replay::algo::AlgoMessage& message) override;

    void Flush() override;

    void Shutdown() override;

private:
    void DispatchSlamPose3D(const robot_replay::algo::Pose3D& pose, int64_t data_ts_ms);
    void DispatchMultiTof(const robot_replay::algo::MultiTofPoints& tof, int64_t data_ts_ms);

    static timestamp_t ChronoTrampoline();
    static int LoggerTrampoline(int module, int level, int line, const char* function,
                                const char* format, ...);
    static void PerceptorCallbackTrampoline(const message_t* message);

    void HandlePerceptorMessage(const message_t* message);

    void PublishSyncedFrame(const dynamic_obstacle_tof_merged_frame_debug_3d_t& frame);
    void PublishFilteredCloud(const dynamic_obstacle_tof_filtered_cloud_debug_3d_t& cloud);
    void PublishOccupancyMap(const dynamic_obstacle_tof_point_counts_debug_3d_t& point_counts);
    void PublishOrientedBoxes(const dynamic_obstacle_tof_oriented_box_debug_3d_t& result);
    void PublishTrackerTrajectories(const dynamic_obstacle_tof_tracker_debug_result_3d_t& result);
    void PublishStairRectangles(const dynamic_obstacle_tof_environment_rectangles_debug_3d_t& result);
    void PublishStairGeometry(const dynamic_obstacle_tof_stair_geometry_debug_3d_t& result);

    void EmitOutput(robot_replay::algo::AlgoMessage msg);
    void FinishPerceptor();

    std::string default_output_prefix_;
    std::string default_tof_config_path_;

    static inline std::atomic<TofDynamicObstacleSim*> active_instance_{nullptr};
    // SDK 在 controller_finish 后仍保留共享内存缓冲区指针，因此须覆盖整个进程生命周期
    static inline shared_stair_detect_data_t stair_memory_{};

    std::mutex state_mutex_;
    std::string output_prefix_ = "/algo";
    OutputCallback on_output_;
    bool perceptor_initialized_ = false;
    bool enable_stair_detection_ = true;
    uint_t log_level_ = 7;

    std::mutex track_mutex_;
    std::map<uint_t, std::vector<robot_replay::algo::PathPoint>> track_histories_;
};

}  // namespace robot_replay::sims

#endif  // ROBOT_REPLAY_SIMS_TOF_DYNAMIC_OBSTACLE_SIM_H_
