#include "rpc/algo_rpc_client.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "rpc/algo_runner.h"
#include "rpc/record_codec.h"

namespace robot_replay::rpc {

namespace {

constexpr int64_t HEALTH_CHECK_RPC_TIMEOUT_MS = 250;

GrpcAlgoClientOptions SanitizeOptions(GrpcAlgoClientOptions opts) {
    if (opts.max_send_queue_size == 0) {
        opts.max_send_queue_size = 1;
    }
    opts.control_rpc_timeout_ms = std::max<int64_t>(200, opts.control_rpc_timeout_ms);
    opts.init_session_timeout_ms = std::max<int64_t>(500, opts.init_session_timeout_ms);
    opts.stop_session_timeout_ms = std::max<int64_t>(200, opts.stop_session_timeout_ms);
    opts.send_block_timeout_ms = std::max<int64_t>(0, opts.send_block_timeout_ms);
    return opts;
}

}  // namespace

GrpcAlgoClient::GrpcAlgoClient(GrpcAlgoClientOptions options)
    : options_(SanitizeOptions(options)) {}

GrpcAlgoClient::GrpcAlgoClient(size_t max_send_queue_size) {
    GrpcAlgoClientOptions opts;
    opts.max_send_queue_size = max_send_queue_size;
    options_ = SanitizeOptions(opts);
}

GrpcAlgoClient::~GrpcAlgoClient() {
    StopSession();
}

void GrpcAlgoClient::Configure(const GrpcAlgoClientOptions& options) {
    std::lock_guard<std::mutex> lock(options_mutex_);
    options_ = SanitizeOptions(options);
}

GrpcAlgoClientOptions GrpcAlgoClient::Options() const {
    std::lock_guard<std::mutex> lock(options_mutex_);
    return options_;
}

bool GrpcAlgoClient::Connect(const std::string& endpoint,
                             int64_t wait_ready_timeout_ms,
                             std::string& out_error) {
    StopSession();

    if (endpoint.empty()) {
        out_error = "gRPC endpoint must not be empty";
        SetLastError(out_error);
        return false;
    }

    grpc::ChannelArguments args;
    args.SetMaxReceiveMessageSize(MAX_GRPC_MESSAGE_BYTES);
    args.SetMaxSendMessageSize(MAX_GRPC_MESSAGE_BYTES);

    channel_ = grpc::CreateCustomChannel(endpoint, grpc::InsecureChannelCredentials(), args);
    stub_ = AlgoService::NewStub(channel_);

    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(std::max<int64_t>(100, wait_ready_timeout_ms));

    std::string last_rpc_err;
    while (true) {
        grpc::ClientContext ctx;
        ctx.set_deadline(std::chrono::system_clock::now() +
                         std::chrono::milliseconds(HEALTH_CHECK_RPC_TIMEOUT_MS));

        HealthCheckRequest req;
        HealthCheckResponse resp;
        const grpc::Status status = stub_->HealthCheck(&ctx, req, &resp);
        if (status.ok() && resp.healthy()) {
            std::lock_guard<std::mutex> lock(state_mutex_);
            endpoint_ = endpoint;
            connected_ = true;
            last_error_.clear();
            return true;
        }

        last_rpc_err = status.ok() ? resp.status_message() : status.error_message();
        if (std::chrono::steady_clock::now() >= deadline) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }

    out_error = "Failed to connect to algorithm server at " + endpoint +
                (last_rpc_err.empty() ? "" : (": " + last_rpc_err));
    SetLastError(out_error);
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        endpoint_ = endpoint;
        connected_ = false;
    }
    return false;
}

bool GrpcAlgoClient::GetCapabilities(RemoteAlgoCapabilities& out_caps, std::string& out_error) {
    if (!stub_) {
        out_error = "gRPC client is not connected";
        SetLastError(out_error);
        return false;
    }

    const GrpcAlgoClientOptions opts = Options();
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() +
                     std::chrono::milliseconds(opts.control_rpc_timeout_ms));

    CapabilitiesRequest req;
    CapabilitiesResponse resp;
    const grpc::Status status = stub_->GetCapabilities(&ctx, req, &resp);
    if (!status.ok()) {
        out_error = "GetCapabilities failed: " + status.error_message();
        SetLastError(out_error);
        return false;
    }

    out_caps = RemoteAlgoCapabilities{};
    out_caps.algo_name = resp.algo_name();
    out_caps.algo_version = resp.algo_version();
    out_caps.default_output_prefix = resp.default_output_prefix();
    for (const auto& sub : resp.subscriptions()) {
        out_caps.subscriptions.push_back(CoreSubscriptionSpec{
            FromProtoDataTypeToCore(sub.data_type()),
            sub.topic().empty() ? "*" : sub.topic()
        });
    }
    return true;
}

bool GrpcAlgoClient::StartSession(const std::string& session_id,
                                  const std::string& config_json,
                                  const std::string& output_prefix,
                                  ReceiveCallback on_receive,
                                  std::vector<CoreSubscriptionSpec>& out_active_subs,
                                  std::string& out_error,
                                  const std::string& log_topic) {
    if (!stub_) {
        out_error = "gRPC client is not connected";
        SetLastError(out_error);
        return false;
    }

    StopSession();

    const GrpcAlgoClientOptions opts = Options();
    {
        grpc::ClientContext ctx;
        ctx.set_deadline(std::chrono::system_clock::now() +
                         std::chrono::milliseconds(opts.init_session_timeout_ms));

        InitSessionRequest req;
        req.set_session_id(session_id);
        req.set_config_json(config_json);
        req.set_output_prefix(output_prefix);
        if (!log_topic.empty()) {
            req.set_log_topic(log_topic);
        }

        InitSessionResponse resp;
        const grpc::Status status = stub_->InitSession(&ctx, req, &resp);
        if (!status.ok()) {
            out_error = "InitSession RPC failed: " + status.error_message();
            SetLastError(out_error);
            return false;
        }
        if (!resp.ok()) {
            out_error = resp.error_message().empty() ? "InitSession rejected by algorithm"
                                                     : resp.error_message();
            SetLastError(out_error);
            return false;
        }

        out_active_subs.clear();
        for (const auto& sub : resp.active_subscriptions()) {
            out_active_subs.push_back(CoreSubscriptionSpec{
                FromProtoDataTypeToCore(sub.data_type()),
                sub.topic().empty() ? "*" : sub.topic()
            });
        }
    }

    session_id_ = session_id;
    on_receive_ = std::move(on_receive);
    send_seq_.store(0);
    sent_count_.store(0);
    received_count_.store(0);
    dropped_count_.store(0);
    blocked_send_count_.store(0);
    skipped_unsupported_count_.store(0);

    {
        std::lock_guard<std::mutex> lock(send_mutex_);
        send_queue_.clear();
        send_closing_ = false;
        send_aborted_ = false;
    }

    stream_context_ = std::make_unique<grpc::ClientContext>();
    stream_ = stub_->StreamData(stream_context_.get());
    if (!stream_) {
        out_error = "Failed to open StreamData bidirectional stream";
        SetLastError(out_error);
        stream_context_.reset();
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        session_active_ = true;
        last_error_.clear();
    }

    reader_finished_.store(false);
    writer_thread_ = std::thread([this]() { WriterLoop(); });
    reader_thread_ = std::thread([this]() { ReaderLoop(); });
    return true;
}

bool GrpcAlgoClient::Send(const robot_replay::DataRecord& record) {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!session_active_) {
            return false;
        }
    }

    if (!IsSupportedRpcDataType(record.data_type)) {
        skipped_unsupported_count_.fetch_add(1);
        return false;
    }

    DataEnvelope envelope;
    const uint64_t seq = send_seq_.fetch_add(1) + 1;
    if (!EncodeDataRecord(record, session_id_, seq, envelope)) {
        skipped_unsupported_count_.fetch_add(1);
        return false;
    }

    const GrpcAlgoClientOptions opts = Options();
    {
        std::unique_lock<std::mutex> lock(send_mutex_);
        if (send_closing_ || send_aborted_) {
            return false;
        }
        if (send_queue_.size() >= opts.max_send_queue_size) {
            if (opts.overflow_policy == SendOverflowPolicy::Block) {
                blocked_send_count_.fetch_add(1);
                auto has_space_or_closed = [this, limit = opts.max_send_queue_size]() {
                    return send_closing_ || send_aborted_ || send_queue_.size() < limit;
                };
                if (opts.send_block_timeout_ms > 0) {
                    const bool ok = send_space_cv_.wait_for(
                        lock,
                        std::chrono::milliseconds(opts.send_block_timeout_ms),
                        has_space_or_closed);
                    if (!ok) {
                        dropped_count_.fetch_add(1);
                        return false;
                    }
                } else {
                    send_space_cv_.wait(lock, has_space_or_closed);
                }
                if (send_closing_ || send_aborted_) {
                    return false;
                }
            } else {
                // DropOldest：有界队列溢出保护，丢弃最旧未发送帧并记录统计，绝不阻塞主播放时钟
                send_queue_.pop_front();
                dropped_count_.fetch_add(1);
            }
        }
        send_queue_.push_back(std::move(envelope));
    }
    send_cv_.notify_one();
    return true;
}

void GrpcAlgoClient::StopSession(int64_t drain_timeout_ms) {
    bool was_active = false;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        was_active = session_active_;
        session_active_ = false;
    }

    if (!was_active && !writer_thread_.joinable() && !reader_thread_.joinable()) {
        return;
    }

    // 1. 通知写线程排空队列并调用 WritesDone()（同时唤醒可能处于 Block 背压中的发送方）
    {
        std::lock_guard<std::mutex> lock(send_mutex_);
        send_closing_ = true;
    }
    send_cv_.notify_all();
    send_space_cv_.notify_all();

    if (writer_thread_.joinable()) {
        writer_thread_.join();
    }

    // 2. 等待读线程把服务端 Flush 后的全部尾部响应收完；超时则主动 Cancel 防挂死
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(std::max<int64_t>(100, drain_timeout_ms));
    while (!reader_finished_.load() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    if (!reader_finished_.load() && stream_context_) {
        stream_context_->TryCancel();
    }

    if (reader_thread_.joinable()) {
        reader_thread_.join();
    }

    if (stream_) {
        stream_->Finish();
        stream_.reset();
    }
    stream_context_.reset();

    // 3. 发送控制面 StopSession，确保算法内部状态与线程按可配置超时优雅释放
    if (stub_ && !session_id_.empty()) {
        const GrpcAlgoClientOptions opts = Options();
        grpc::ClientContext ctx;
        ctx.set_deadline(std::chrono::system_clock::now() +
                         std::chrono::milliseconds(opts.stop_session_timeout_ms));
        StopSessionRequest req;
        req.set_session_id(session_id_);
        StopSessionResponse resp;
        stub_->StopSession(&ctx, req, &resp);
    }

    session_id_.clear();
    on_receive_ = nullptr;
}

AlgoTransportStats GrpcAlgoClient::GetStats() const {
    AlgoTransportStats stats;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        stats.connected = connected_;
        stats.session_active = session_active_;
        stats.endpoint = endpoint_;
        stats.last_error = last_error_;
    }
    stats.sent_count = sent_count_.load();
    stats.received_count = received_count_.load();
    stats.dropped_count = dropped_count_.load();
    stats.blocked_send_count = blocked_send_count_.load();
    stats.skipped_unsupported_count = skipped_unsupported_count_.load();
    return stats;
}

void GrpcAlgoClient::WriterLoop() {
    while (true) {
        DataEnvelope next;
        {
            std::unique_lock<std::mutex> lock(send_mutex_);
            send_cv_.wait(lock, [this]() {
                return send_aborted_ || !send_queue_.empty() || send_closing_;
            });
            if (send_aborted_) {
                break;
            }
            if (send_queue_.empty()) {
                if (send_closing_) {
                    break;
                }
                continue;
            }
            next = std::move(send_queue_.front());
            send_queue_.pop_front();
        }
        send_space_cv_.notify_one();

        if (!stream_ || !stream_->Write(next)) {
            SetLastError("StreamData write failed");
            {
                std::lock_guard<std::mutex> lock(send_mutex_);
                send_aborted_ = true;
                send_queue_.clear();
            }
            send_space_cv_.notify_all();
            break;
        }
        sent_count_.fetch_add(1);
    }

    if (stream_) {
        stream_->WritesDone();
    }
}

void GrpcAlgoClient::ReaderLoop() {
    DataEnvelope incoming;
    while (stream_ && stream_->Read(&incoming)) {
        robot_replay::DataRecord record;
        if (!DecodeDataRecord(incoming, record)) {
            continue;
        }
        received_count_.fetch_add(1);
        if (on_receive_) {
            on_receive_(std::move(record));
        }
    }
    reader_finished_.store(true);
}

void GrpcAlgoClient::SetLastError(const std::string& error) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    last_error_ = error;
}

}  // namespace robot_replay::rpc
