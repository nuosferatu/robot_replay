#ifndef ROBOT_REPLAY_RPC_ALGO_RPC_CLIENT_H_
#define ROBOT_REPLAY_RPC_ALGO_RPC_CLIENT_H_

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <grpcpp/grpcpp.h>

#include "algo_service.grpc.pb.h"
#include "core/model/data_types.h"

namespace robot_replay::rpc {

// 发送队列满时的背压策略：
// - DropOldest：丢弃最旧未发送帧，绝不阻塞 UI / 播放主线程（适合实时预览）；
// - Block：阻塞等待队列腾出空间，保证强时序/卡尔曼跟踪类算法在高倍速与 MAX 模式下零丢帧。
enum class SendOverflowPolicy {
    DropOldest = 0,
    Block = 1
};

// gRPC 客户端可配置传输与控制面超时参数
struct GrpcAlgoClientOptions {
    size_t max_send_queue_size = 4096;
    SendOverflowPolicy overflow_policy = SendOverflowPolicy::DropOldest;
    int64_t send_block_timeout_ms = 0;       // Block 模式下单次等待上限（0 表示一直等到有空位或会话结束）
    int64_t control_rpc_timeout_ms = 5000;   // GetCapabilities 等控制面 RPC 超时
    int64_t init_session_timeout_ms = 30000; // InitSession 超时（兼容大体积模型冷启动加载）
    int64_t stop_session_timeout_ms = 5000;  // StopSession RPC 超时（兼容多线程 SDK 回收）
};

// 算法声明的订阅条目（已映射至核心 DataType）
struct CoreSubscriptionSpec {
    robot_replay::DataType data_type = robot_replay::DataType::Unknown;
    std::string topic = "*";
};

// 算法服务能力摘要
struct RemoteAlgoCapabilities {
    std::string algo_name;
    std::string algo_version;
    std::string default_output_prefix;
    std::vector<CoreSubscriptionSpec> subscriptions;
};

// 传输层运行观测统计（便于日志与调试探针排查收发帧数、丢帧、背压阻塞与错误）
struct AlgoTransportStats {
    bool connected = false;
    bool session_active = false;
    uint64_t sent_count = 0;
    uint64_t received_count = 0;
    uint64_t dropped_count = 0;
    uint64_t blocked_send_count = 0;
    uint64_t skipped_unsupported_count = 0;
    std::string endpoint;
    std::string last_error;
};

// 回放侧跨进程传输抽象接口：
// 屏蔽底层 IPC 实现（当前为 gRPC 双向流，未来可扩展为 gRPC 控制面 + SHM 数据面）。
class IAlgoTransport {
public:
    using ReceiveCallback = std::function<void(robot_replay::DataRecord)>;

    virtual ~IAlgoTransport() = default;

    virtual bool Connect(const std::string& endpoint,
                         int64_t wait_ready_timeout_ms,
                         std::string& out_error) = 0;

    virtual bool GetCapabilities(RemoteAlgoCapabilities& out_caps, std::string& out_error) = 0;

    virtual bool StartSession(const std::string& session_id,
                              const std::string& config_json,
                              const std::string& output_prefix,
                              ReceiveCallback on_receive,
                              std::vector<CoreSubscriptionSpec>& out_active_subs,
                              std::string& out_error,
                              const std::string& log_topic = "") = 0;

    // 入队发送（依据 SendOverflowPolicy 支持 DropOldest 非阻塞或 Block 零丢帧背压）
    virtual bool Send(const robot_replay::DataRecord& record) = 0;

    // 优雅结束会话：排空发送队列、等待服务端 Flush 尾部回包并关闭流，再触发 StopSession RPC
    virtual void StopSession(int64_t drain_timeout_ms = 5000) = 0;

    virtual AlgoTransportStats GetStats() const = 0;
};

// 基于 gRPC 双向流（StreamData）的传输实现
class GrpcAlgoClient : public IAlgoTransport {
public:
    explicit GrpcAlgoClient(GrpcAlgoClientOptions options = GrpcAlgoClientOptions{});
    explicit GrpcAlgoClient(size_t max_send_queue_size);
    ~GrpcAlgoClient() override;

    GrpcAlgoClient(const GrpcAlgoClient&) = delete;
    GrpcAlgoClient& operator=(const GrpcAlgoClient&) = delete;

    void Configure(const GrpcAlgoClientOptions& options);
    GrpcAlgoClientOptions Options() const;

    bool Connect(const std::string& endpoint,
                 int64_t wait_ready_timeout_ms,
                 std::string& out_error) override;

    bool GetCapabilities(RemoteAlgoCapabilities& out_caps, std::string& out_error) override;

    bool StartSession(const std::string& session_id,
                      const std::string& config_json,
                      const std::string& output_prefix,
                      ReceiveCallback on_receive,
                      std::vector<CoreSubscriptionSpec>& out_active_subs,
                      std::string& out_error,
                      const std::string& log_topic = "") override;

    bool Send(const robot_replay::DataRecord& record) override;

    void StopSession(int64_t drain_timeout_ms = 5000) override;

    AlgoTransportStats GetStats() const override;

private:
    void WriterLoop();
    void ReaderLoop();
    void SetLastError(const std::string& error);

    mutable std::mutex options_mutex_;
    GrpcAlgoClientOptions options_;

    std::shared_ptr<grpc::Channel> channel_;
    std::unique_ptr<AlgoService::Stub> stub_;

    std::unique_ptr<grpc::ClientContext> stream_context_;
    std::unique_ptr<grpc::ClientReaderWriter<DataEnvelope, DataEnvelope>> stream_;

    std::string endpoint_;
    std::string session_id_;
    ReceiveCallback on_receive_;

    mutable std::mutex state_mutex_;
    bool connected_ = false;
    bool session_active_ = false;
    std::string last_error_;

    std::mutex send_mutex_;
    std::condition_variable send_cv_;
    std::condition_variable send_space_cv_;
    std::deque<DataEnvelope> send_queue_;
    bool send_closing_ = false;
    bool send_aborted_ = false;

    std::thread writer_thread_;
    std::thread reader_thread_;
    std::atomic<bool> reader_finished_{true};

    std::atomic<uint64_t> send_seq_{0};
    std::atomic<uint64_t> sent_count_{0};
    std::atomic<uint64_t> received_count_{0};
    std::atomic<uint64_t> dropped_count_{0};
    std::atomic<uint64_t> blocked_send_count_{0};
    std::atomic<uint64_t> skipped_unsupported_count_{0};
};

}  // namespace robot_replay::rpc

#endif  // ROBOT_REPLAY_RPC_ALGO_RPC_CLIENT_H_
