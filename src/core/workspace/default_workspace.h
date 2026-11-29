#ifndef ROBOT_REPLAY_CORE_WORKSPACE_DEFAULT_WORKSPACE_H_
#define ROBOT_REPLAY_CORE_WORKSPACE_DEFAULT_WORKSPACE_H_

#include <string>
#include <vector>

#include "core/workspace/simulation_workspace.h"

namespace robot_replay {

// 默认工作区（default）对应的 C++ 仿真实例：
// 1. 订阅解析器发布的 Pose3D（/input/localization/pose），持续组装完整路径并发布到 /sim/path/trajectory；
// 2. 订阅解析器发布的聚合 MarkerArray（/input/markers/all），按图元类型拆分为独立 MarkerArray
//    并分流发布到 /sim/markers/<primitive_type>。
class DefaultWorkspace : public ISimulationWorkspace {
public:
    std::string Name() const override { return "default"; }

    void OnStart(SimulationContext& ctx) override;
    void OnStop() override;

private:
    std::vector<PathPoint> trajectory_points_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_WORKSPACE_DEFAULT_WORKSPACE_H_
