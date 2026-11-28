#ifndef ROBOT_REPLAY_CORE_WORKSPACE_WORKSPACE_REGISTRY_H_
#define ROBOT_REPLAY_CORE_WORKSPACE_WORKSPACE_REGISTRY_H_

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/workspace/simulation_workspace.h"

namespace robot_replay {

// 工作区仿真实例注册表：
// - 管理具名 C++ 仿真工作区工厂函数（内置注册 "default"）；
// - 对仅有 JSON 布局文件、未编写 C++ 仿真类的纯布局工作区，自动回退为空仿真实例。
class WorkspaceRegistry {
public:
    using Factory = std::function<std::unique_ptr<ISimulationWorkspace>()>;

    WorkspaceRegistry();

    void Register(const std::string& name, Factory factory);

    std::unique_ptr<ISimulationWorkspace> Create(const std::string& name) const;

    std::vector<std::string> ListRegisteredNames() const;

private:
    std::map<std::string, Factory> factories_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_WORKSPACE_WORKSPACE_REGISTRY_H_
