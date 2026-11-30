#ifndef ROBOT_REPLAY_CORE_WORKSPACE_TOF_DYNAMIC_OBSTACLE_WORKSPACE_H_
#define ROBOT_REPLAY_CORE_WORKSPACE_TOF_DYNAMIC_OBSTACLE_WORKSPACE_H_

#include <string>

#include "core/workspace/simulation_workspace.h"

namespace robot_replay {

// tof_dynamic_obstacle 仿真工作区：
// - 除保留解析器默认发布的 /input/... 通道外，订阅 MultiTofPoints 聚合点云；
// - 按传感器 tof_id（0=top, 1=rear, 2=bottom）拆分为独立的 PointCloud3D 点云，
//   分别发布到 /sim/tof/top、/sim/tof/rear、/sim/tof/bottom 三个点云 Topic。
class TofDynamicObstacleWorkspace : public ISimulationWorkspace {
public:
    static constexpr const char* WORKSPACE_NAME = "tof_dynamic_obstacle";
    static constexpr const char* TOPIC_TOP = "/sim/tof/top";
    static constexpr const char* TOPIC_REAR = "/sim/tof/rear";
    static constexpr const char* TOPIC_BOTTOM = "/sim/tof/bottom";

    std::string Name() const override { return WORKSPACE_NAME; }

    void OnStart(SimulationContext& ctx) override;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_WORKSPACE_TOF_DYNAMIC_OBSTACLE_WORKSPACE_H_
