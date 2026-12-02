#ifndef ROBOT_REPLAY_RPC_GRPC_ALGO_BRIDGE_H_
#define ROBOT_REPLAY_RPC_GRPC_ALGO_BRIDGE_H_

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/parsers/text_log_stream_parser.h"
#include "core/workspace/simulation_workspace.h"
#include "rpc/algo_rpc_client.h"
#include "rpc/subprocess_manager.h"

namespace robot_replay::rpc {

inline constexpr const char* ALGO_MODE_MANAGED = "Managed";
inline constexpr const char* ALGO_MODE_ATTACH = "Attach";
inline constexpr const char* BACKPRESSURE_DROP_OLDEST = "Drop Oldest";
inline constexpr const char* BACKPRESSURE_BLOCK = "Block";

// 通用 gRPC 算法桥接配置
struct GrpcAlgoBridgeOptions {
    std::string mode = ALGO_MODE_MANAGED;  // "Managed" 自动拉起子进程 / "Attach" 连接外部进程
    std::string server_binary;             // Managed 模式下的独立算法可执行文件路径
    std::string working_directory;         // Managed 模式下的子进程工作目录（留空则继承父进程）
    std::map<std::string, std::string> env_vars;  // Managed 模式下叠加注入的环境变量（如 LD_LIBRARY_PATH / 配置文件路径）
    std::string endpoint;                  // Attach 必填；Managed 留空时自动分配唯一 UDS 路径
    std::string output_prefix = "/algo";   // 传给算法 InitSession 的默认输出 Topic 前缀
    std::string log_topic;                 // 可选：传给算法注入 logger 回传 TextLog 的默认 Topic（留空则由服务端取 <output_prefix>/log）
    std::vector<std::string> extra_args;   // 传给子进程的附加命令行参数

    // 连接与会话控制面超时配置（适配大模型冷启动加载与多线程 SDK 回收）
    int64_t connect_timeout_ms = 5000;
    int64_t control_rpc_timeout_ms = 5000;
    int64_t init_session_timeout_ms = 30000;
    int64_t stop_session_timeout_ms = 5000;
    int64_t stop_drain_timeout_ms = 5000;

    // 数据面发送队列与背压配置（默认 DropOldest；强时序算法可切为 Block 实现零丢帧）
    size_t max_send_queue_size = 4096;
    SendOverflowPolicy overflow_policy = SendOverflowPolicy::DropOldest;
    int64_t send_block_timeout_ms = 0;

    // 子进程输出捕获与异常崩溃诊断
    bool capture_subprocess_output = true;
    bool publish_subprocess_stderr_log = true;
    std::string subprocess_stderr_topic = "/algo/process_stderr";
    std::function<void(bool is_stderr, const std::string& line)> on_process_output;
    std::function<void(int exit_code, int term_signal)> on_process_exit;

    // 专用文本日志动态解析器：
    // 算法通过注入的 IAlgoLogger 完整回传原始文本，主工具侧由此解析器动态解析时间戳、标签分类与派生记录并发布。
    // 若 text_log_parser 为空且 enable_default_text_log_parser=true，默认使用 PerceptorTextLogParser。
    bool enable_default_text_log_parser = true;
    std::shared_ptr<robot_replay::ITextLogParser> text_log_parser;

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
// - 封装子进程托管（Managed/Attach、环境变量/cwd/stderr 捕获与崩溃监测）、gRPC 握手建流、
//   背压控制、专用文本日志动态解析发布与按需订阅转发；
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
    std::string RecentProcessStderr(size_t max_lines = 8) const;

private:
    static std::string GenerateTempUnixEndpoint();
    void RegisterSubscriptions(SimulationContext& ctx,
                               const std::vector<CoreSubscriptionSpec>& specs);

    SubprocessManager subprocess_;
    std::unique_ptr<GrpcAlgoClient> client_;
    RemoteAlgoCapabilities capabilities_;
    std::string active_endpoint_;
    std::string managed_unix_socket_path_;
    int64_t stop_drain_timeout_ms_ = 5000;
    bool managed_process_ = false;
    std::shared_ptr<std::atomic<bool>> alive_flag_;
};

}  // namespace robot_replay::rpc

#endif  // ROBOT_REPLAY_RPC_GRPC_ALGO_BRIDGE_H_
