#ifndef ROBOT_REPLAY_RPC_TOF_DYNAMIC_OBSTACLE_SIM_WORKSPACE_H_
#define ROBOT_REPLAY_RPC_TOF_DYNAMIC_OBSTACLE_SIM_WORKSPACE_H_

#include <memory>
#include <string>

#include "core/workspace/simulation_workspace.h"
#include "rpc/grpc_algo_bridge.h"

namespace robot_replay::rpc {

// Nezha ToF 动态障碍物与楼梯检测 gRPC 联调工作区：
// - 托管拉起（或 Attach 连接）独立子工程构建的 tof_dynamic_obstacle_sim 进程；
// - 默认开启 Block 背压零丢帧模式与 30s 大模型冷启动超时；
// - 自动订阅 Pose3D 与 MultiTofPoints 喂入独立进程，算法输出的 OccupancyMap3D /
//   MarkerArray / Path / PointCloud3D / Pose3D / Details / TextLog 自动入库可视化。
class TofDynamicObstacleSimWorkspace : public ISimulationWorkspace {
public:
    static constexpr const char* WORKSPACE_NAME = "tof_dynamic_obstacle_sim";

    explicit TofDynamicObstacleSimWorkspace(std::string default_server_binary = "");
    ~TofDynamicObstacleSimWorkspace() override;

    std::string Name() const override { return WORKSPACE_NAME; }

    WorkspaceConfigSchema ConfigSchema() const override;

    void OnStart(SimulationContext& ctx) override;

    void OnStop() override;

    AlgoTransportStats GetTransportStats() const;

    static std::string ResolveDefaultServerBinary(const std::string& explicit_hint = "");

private:
    std::string default_server_binary_;
    std::unique_ptr<GrpcAlgoBridge> bridge_;
};

}  // namespace robot_replay::rpc

#endif  // ROBOT_REPLAY_RPC_TOF_DYNAMIC_OBSTACLE_SIM_WORKSPACE_H_
