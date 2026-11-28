#ifndef ROBOT_REPLAY_CORE_WORKSPACE_DEFAULT_WORKSPACE_H_
#define ROBOT_REPLAY_CORE_WORKSPACE_DEFAULT_WORKSPACE_H_

#include <string>

#include "core/workspace/simulation_workspace.h"

namespace robot_replay {

// 默认工作区（default）对应的 C++ 仿真实例：
// 当前作为空骨架实现，展示工作区如何通过 SimulationContext 订阅解析器输入并二次发布到快照中心；
// 即使不编写任何额外订阅逻辑，解析器默认发布至 /input/... 的数据仍会进入快照供可视化回放。
class DefaultWorkspace : public ISimulationWorkspace {
public:
    std::string Name() const override { return "default"; }

    void OnStart(SimulationContext& ctx) override;
    void OnStop() override;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_WORKSPACE_DEFAULT_WORKSPACE_H_
