#ifndef ROBOT_REPLAY_RPC_GRPC_ALGO_BRIDGE_H_
#define ROBOT_REPLAY_RPC_GRPC_ALGO_BRIDGE_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/workspace/simulation_workspace.h"
#include "rpc/algo_rpc_client.h"
#include "rpc/subprocess_manager.h"

namespace robot_replay::rpc {

inline constexpr const char* ALGO_MODE_MANAGED = "Managed";
inline constexpr const char* ALGO_MODE_ATTACH = "Attach";

// 通用 gRPC 算法桥接配置
struct GrpcAlgoBridgeOptions {
    std::string mode = ALGO_MODE_MANAGED;  // "Managed" 自动拉起子进程 / "Attach" 连接外部进程
    std::string server_binary;             // Managed 模式下的独立算法可执行文件路径
    std::string endpoint;                  // Attach 必填；Managed 留空时自动分配唯一 UDS 路径
    std::string output_prefix = "/algo";   // 传给算法 InitSession 的默认输出 Topic 前缀
    std::vector<std::string> extra_args;   // 传给子进程的附加命令行参数
    int64_t connect_timeout_ms = 4000;
    int64_t stop_drain_timeout_ms = 2000;

    // 输入订阅模式：
    // - auto_subscribe=true 时，按 override_subscriptions（非空）或算法握手声明自动订阅 SimulationContext；
    // - auto_subscribe=false 时，由业务 Workspace 自行订阅预处理后手动调用 Send()。
    bool auto_subscribe = true;
    std::vector<CoreSubscriptionSpec> override_subscriptions;

    // 可选输出拦截/加工钩子：返回 true 表示继续 Publish 到 TimelineStore（默认自动入库渲染器可选），
    // 返回 false 表示由业务 Workspace 自行消费、不自动发布。
    std::function<bool(robot_replay::DataRecord&)> output_hook;
};

// 通用 gRPC 算法桥接层（供任意 ISimulationWorkspace 复用）：
// - 封装子进程托管（Managed/Attach）、gRPC 握手建流、按需订阅转发与输出默认自动入库；
// - 业务 Workspace 只需几行代码即可接入独立进程算法，同时保留输入预处理与输出拦截扩展口。
class GrpcAlgoBridge {
public:
    GrpcAlgoBridge();
    ~GrpcAlgoBridge();

    GrpcAlgoBridge(const GrpcAlgoBridge&) = delete;
    GrpcAlgoBridge& operator=(const GrpcAlgoBridge&) = delete;

    bool Start(SimulationContext& ctx,
               const GrpcAlgoBridgeOptions& options,
               std::string& out_error);

    // 供业务 Workspace 手动喂入自定义/预处理后的数据
    bool Send(const robot_replay::DataRecord& record);

    void Stop();

    AlgoTransportStats GetStats() const;
    const std::string& ActiveEndpoint() const { return active_endpoint_; }
    const RemoteAlgoCapabilities& Capabilities() const { return capabilities_; }

private:
    static std::string GenerateTempUnixEndpoint();
    void RegisterSubscriptions(SimulationContext& ctx,
                               const std::vector<CoreSubscriptionSpec>& specs);

    SubprocessManager subprocess_;
    std::unique_ptr<GrpcAlgoClient> client_;
    RemoteAlgoCapabilities capabilities_;
    std::string active_endpoint_;
    std::string managed_unix_socket_path_;
    int64_t stop_drain_timeout_ms_ = 2000;
    bool managed_process_ = false;
};

}  // namespace robot_replay::rpc

#endif  // ROBOT_REPLAY_RPC_GRPC_ALGO_BRIDGE_H_
