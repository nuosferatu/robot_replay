#ifndef ROBOT_REPLAY_RPC_GRPC_ECHO_WORKSPACE_H_
#define ROBOT_REPLAY_RPC_GRPC_ECHO_WORKSPACE_H_

#include <memory>
#include <string>

#include "core/workspace/simulation_workspace.h"
#include "rpc/grpc_algo_bridge.h"

namespace robot_replay::rpc {

// 独立进程 gRPC Echo 联调工作区：
// - 通过 GrpcAlgoBridge 托管拉起（或 Attach 连接）封装了 libecho_algo.a 的独立进程 echo_algo_server；
// - 按算法握手声明自动订阅回放输入流并转发给独立进程；
// - 算法回传的 /echo/... 消息默认直接写入 TimelineStore，渲染器下拉框自动可选，零样板中转代码。
class GrpcEchoWorkspace : public ISimulationWorkspace {
public:
    static constexpr const char* WORKSPACE_NAME = "grpc_echo_test";

    explicit GrpcEchoWorkspace(std::string default_server_binary = "");
    ~GrpcEchoWorkspace() override;

    std::string Name() const override { return WORKSPACE_NAME; }

    WorkspaceConfigSchema ConfigSchema() const override;

    void OnStart(SimulationContext& ctx) override;

    void OnStop() override;

    AlgoTransportStats GetTransportStats() const;

    // 自动探测默认的 echo_algo_server 可执行文件路径
    static std::string ResolveDefaultServerBinary(const std::string& explicit_hint = "");

private:
    std::string default_server_binary_;
    std::unique_ptr<GrpcAlgoBridge> bridge_;
};

}  // namespace robot_replay::rpc

#endif  // ROBOT_REPLAY_RPC_GRPC_ECHO_WORKSPACE_H_
