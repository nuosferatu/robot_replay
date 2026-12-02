#include "rpc/algo_runner.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <thread>
#include <utility>
#include <vector>

#include "rpc/algo_message_codec.h"

namespace robot_replay::rpc {

namespace {

constexpr const char* UNIX_PREFIX = "unix://";
constexpr size_t MAX_EARLY_OUTPUT_BUFFER = 8192;

std::string NormalizeLogTopic(const std::string& explicit_log_topic,
                              const std::string& output_prefix) {
    if (!explicit_log_topic.empty()) {
        return explicit_log_topic;
    }
    std::string prefix = output_prefix;
    while (!prefix.empty() && prefix.back() == '/') {
        prefix.pop_back();
    }
    if (prefix.empty()) {
        return "/algo/log";
    }
    if (prefix.front() != '/') {
        prefix.insert(prefix.begin(), '/');
    }
    return prefix + "/log";
}

// 单个 StreamData 双向流的串行写队列（确保 grpc::ServerReaderWriter::Write 仅在单线程调用）
class StreamWriteQueue {
public:
    explicit StreamWriteQueue(grpc::ServerReaderWriter<DataEnvelope, DataEnvelope>* stream)
        : stream_(stream) {
        writer_thread_ = std::thread([this]() { WriterLoop(); });
    }

    ~StreamWriteQueue() {
        Abort();
        Join();
    }

    bool Enqueue(DataEnvelope envelope) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (closing_ || aborted_) {
            return false;
        }
        queue_.push_back(std::move(envelope));
        cv_.notify_one();
        return true;
    }

    // 停止接收新输出，等待已有队列排空后再退出写线程（保证尾部输出不丢失）
    void CloseAfterDrain() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closing_ = true;
        }
        cv_.notify_all();
    }

    // 立即中止写线程（用于服务端强停或客户端异常断连）
    void Abort() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            aborted_ = true;
            closing_ = true;
            queue_.clear();
        }
        cv_.notify_all();
    }

    void Join() {
        if (writer_thread_.joinable()) {
            writer_thread_.join();
        }
    }

private:
    void WriterLoop() {
        while (true) {
            DataEnvelope next;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this]() { return aborted_ || !queue_.empty() || closing_; });
                if (aborted_) {
                    return;
                }
                if (queue_.empty()) {
                    if (closing_) {
                        return;
                    }
                    continue;
                }
                next = std::move(queue_.front());
                queue_.pop_front();
            }

            if (stream_ == nullptr || !stream_->Write(next)) {
                Abort();
                return;
            }
        }
    }

    grpc::ServerReaderWriter<DataEnvelope, DataEnvelope>* stream_ = nullptr;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<DataEnvelope> queue_;
    bool closing_ = false;
    bool aborted_ = false;
    std::thread writer_thread_;
};

std::string ExtractUnixPath(const std::string& address) {
    const std::string prefix(UNIX_PREFIX);
    if (address.rfind(prefix, 0) == 0) {
        return address.substr(prefix.size());
    }
    return {};
}

}  // namespace

class AlgoRunner::ServiceImpl final : public AlgoService::Service {
public:
    class RunnerLogger final : public algo::IAlgoLogger {
    public:
        explicit RunnerLogger(ServiceImpl* owner) : owner_(owner) {}

        void Log(int64_t data_ts_ms,
                 std::string raw_text,
                 std::string tag,
                 std::string topic) override {
            LogWithFields(data_ts_ms, std::move(raw_text), std::move(tag), {}, std::move(topic));
        }

        void LogWithFields(int64_t data_ts_ms,
                           std::string raw_text,
                           std::string tag,
                           std::map<std::string, std::string> fields,
                           std::string topic) override {
            if (owner_ == nullptr) {
                return;
            }
            owner_->HandleInjectedLog(
                data_ts_ms, std::move(raw_text), std::move(tag), std::move(fields), std::move(topic));
        }

    private:
        ServiceImpl* owner_ = nullptr;
    };

    explicit ServiceImpl(algo::IAlgoModule* module)
        : module_(module),
          virtual_clock_(std::make_shared<algo::AlgoVirtualClock>()),
          runner_logger_(std::make_shared<RunnerLogger>(this)) {
        if (module_ != nullptr) {
            module_->SetVirtualClock(virtual_clock_);
            module_->SetLogger(runner_logger_);
        }
    }

    void ShutdownActiveSession() {
        std::shared_ptr<StreamWriteQueue> writer;
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            writer = std::move(active_writer_);
            session_initialized_ = false;
            session_accepting_outputs_ = false;
            active_session_id_.clear();
            pending_early_outputs_.clear();
        }
        if (writer) {
            writer->Abort();
        }
        if (module_ != nullptr) {
            module_->Shutdown();
        }
    }

    grpc::Status HealthCheck(grpc::ServerContext* /*context*/,
                             const HealthCheckRequest* /*request*/,
                             HealthCheckResponse* response) override {
        response->set_healthy(module_ != nullptr);
        response->set_status_message(module_ != nullptr ? "ok" : "algo module missing");
        return grpc::Status::OK;
    }

    grpc::Status GetCapabilities(grpc::ServerContext* /*context*/,
                                 const CapabilitiesRequest* /*request*/,
                                 CapabilitiesResponse* response) override {
        if (module_ == nullptr) {
            return grpc::Status(grpc::StatusCode::INTERNAL, "algo module missing");
        }
        const algo::AlgoCapabilities caps = module_->Capabilities();
        response->set_algo_name(caps.name);
        response->set_algo_version(caps.version);
        response->set_default_output_prefix(caps.default_output_prefix);
        for (const auto& sub : caps.subscriptions) {
            auto* dst = response->add_subscriptions();
            dst->set_data_type(ToProtoDataType(sub.data_type));
            dst->set_topic(sub.topic);
        }
        return grpc::Status::OK;
    }

    grpc::Status InitSession(grpc::ServerContext* /*context*/,
                             const InitSessionRequest* request,
                             InitSessionResponse* response) override {
        if (module_ == nullptr) {
            response->set_ok(false);
            response->set_error_message("algo module missing");
            return grpc::Status::OK;
        }

        bool need_shutdown_prev = false;
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            need_shutdown_prev = session_initialized_;
            session_initialized_ = false;
            session_accepting_outputs_ = false;
            pending_early_outputs_.clear();
        }
        if (need_shutdown_prev) {
            module_->Shutdown();
        }

        const std::string log_topic =
            NormalizeLogTopic(request->log_topic(), request->output_prefix());

        virtual_clock_->Reset(0);
        module_->SetVirtualClock(virtual_clock_);
        module_->SetLogger(runner_logger_);

        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            active_session_id_ = request->session_id();
            active_log_topic_ = log_topic;
            output_seq_.store(0);
            // 允许 Init() 阶段立即产生的早期输出/日志进入待发送缓存，待 StreamData 建流后按序冲刷
            session_accepting_outputs_ = true;
        }

        algo::AlgoInitConfig cfg;
        cfg.session_id = request->session_id();
        cfg.config_json = request->config_json();
        cfg.output_prefix = request->output_prefix();
        cfg.log_topic = log_topic;

        std::string init_error;
        const bool ok = module_->Init(
            cfg,
            [this](algo::AlgoMessage out_msg) { HandleAlgoOutput(std::move(out_msg)); },
            init_error
        );

        if (!ok) {
            {
                std::lock_guard<std::mutex> lock(session_mutex_);
                session_accepting_outputs_ = false;
                pending_early_outputs_.clear();
                active_session_id_.clear();
            }
            response->set_ok(false);
            response->set_error_message(init_error.empty() ? "algo init failed" : init_error);
            return grpc::Status::OK;
        }

        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            session_initialized_ = true;
        }

        const algo::AlgoCapabilities caps = module_->Capabilities();
        for (const auto& sub : caps.subscriptions) {
            auto* dst = response->add_active_subscriptions();
            dst->set_data_type(ToProtoDataType(sub.data_type));
            dst->set_topic(sub.topic);
        }
        response->set_ok(true);
        return grpc::Status::OK;
    }

    grpc::Status StopSession(grpc::ServerContext* /*context*/,
                             const StopSessionRequest* request,
                             StopSessionResponse* response) override {
        std::shared_ptr<StreamWriteQueue> writer;
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            if (!request->session_id().empty() && !active_session_id_.empty() &&
                request->session_id() != active_session_id_) {
                response->set_ok(true);
                return grpc::Status::OK;
            }
            writer = active_writer_;
            session_initialized_ = false;
            session_accepting_outputs_ = false;
            active_session_id_.clear();
            pending_early_outputs_.clear();
        }

        if (module_ != nullptr) {
            module_->Shutdown();
        }
        if (writer) {
            writer->CloseAfterDrain();
        }
        response->set_ok(true);
        return grpc::Status::OK;
    }

    grpc::Status StreamData(
        grpc::ServerContext* /*context*/,
        grpc::ServerReaderWriter<DataEnvelope, DataEnvelope>* stream) override {
        if (module_ == nullptr) {
            return grpc::Status(grpc::StatusCode::INTERNAL, "algo module missing");
        }

        auto writer = std::make_shared<StreamWriteQueue>(stream);
        std::deque<DataEnvelope> early_batch;
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            active_writer_ = writer;
            early_batch.swap(pending_early_outputs_);
        }

        // 先按顺序冲刷 InitSession 阶段缓存的早期输出/日志，确保建流前输出零丢失
        for (auto& env : early_batch) {
            writer->Enqueue(std::move(env));
        }

        // 通知算法双向流已就绪（适合需要在建流后下发初始事件的适配器）
        module_->OnStreamReady();

        DataEnvelope incoming;
        while (stream->Read(&incoming)) {
            algo::AlgoMessage algo_msg;
            if (!DecodeAlgoMessage(incoming, algo_msg)) {
                continue;
            }
            if (algo_msg.data_ts_ms > 0) {
                virtual_clock_->Advance(algo_msg.data_ts_ms);
            }
            module_->OnInput(algo_msg);
        }

        // 关键顺序：客户端 WritesDone() 后，先通知算法排空内部异步多线程队列/DAG，
        // 待尾部所有 on_output / logger 回调完成后再关闭输出流，防止尾部结果丢失。
        module_->Flush();

        writer->CloseAfterDrain();
        writer->Join();

        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            if (active_writer_ == writer) {
                active_writer_.reset();
            }
        }
        return grpc::Status::OK;
    }

private:
    void HandleInjectedLog(int64_t data_ts_ms,
                           std::string raw_text,
                           std::string tag,
                           std::map<std::string, std::string> fields,
                           std::string topic) {
        std::string resolved_topic = std::move(topic);
        if (resolved_topic.empty()) {
            std::lock_guard<std::mutex> lock(session_mutex_);
            resolved_topic = active_log_topic_.empty() ? "/algo/log" : active_log_topic_;
        }

        const int64_t ts_ms = (data_ts_ms > 0) ? data_ts_ms : virtual_clock_->NowMs();
        algo::AlgoMessage msg;
        msg.topic = std::move(resolved_topic);
        msg.data_type = algo::DataType::TextLog;
        msg.data_ts_ms = ts_ms;
        msg.arrival_ts_ms = ts_ms;

        algo::TextLog payload;
        payload.tag = std::move(tag);
        payload.content = std::move(raw_text);
        payload.fields = std::move(fields);
        msg.payload = std::move(payload);

        HandleAlgoOutput(std::move(msg));
    }

    void HandleAlgoOutput(algo::AlgoMessage out_msg) {
        std::shared_ptr<StreamWriteQueue> writer;
        std::string session_id;
        bool accepting = false;
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            writer = active_writer_;
            session_id = active_session_id_;
            accepting = session_accepting_outputs_;
        }
        if (!writer && !accepting) {
            return;
        }

        DataEnvelope envelope;
        const uint64_t seq = output_seq_.fetch_add(1) + 1;
        if (!EncodeAlgoMessage(out_msg, session_id, seq, envelope)) {
            return;
        }

        if (writer) {
            writer->Enqueue(std::move(envelope));
            return;
        }

        // StreamData 尚未建流时先进入有序缓冲区，建流后按序冲刷
        std::lock_guard<std::mutex> lock(session_mutex_);
        if (active_writer_) {
            active_writer_->Enqueue(std::move(envelope));
        } else if (session_accepting_outputs_) {
            if (pending_early_outputs_.size() >= MAX_EARLY_OUTPUT_BUFFER) {
                pending_early_outputs_.pop_front();
            }
            pending_early_outputs_.push_back(std::move(envelope));
        }
    }

    algo::IAlgoModule* module_ = nullptr;
    std::shared_ptr<algo::AlgoVirtualClock> virtual_clock_;
    std::shared_ptr<RunnerLogger> runner_logger_;

    std::mutex session_mutex_;
    bool session_initialized_ = false;
    bool session_accepting_outputs_ = false;
    std::string active_session_id_;
    std::string active_log_topic_;
    std::shared_ptr<StreamWriteQueue> active_writer_;
    std::deque<DataEnvelope> pending_early_outputs_;
    std::atomic<uint64_t> output_seq_{0};
};

AlgoRunner::AlgoRunner(std::unique_ptr<algo::IAlgoModule> module)
    : module_(std::move(module)), service_(std::make_unique<ServiceImpl>(module_.get())) {}

AlgoRunner::~AlgoRunner() {
    Shutdown();
}

bool AlgoRunner::Start(const std::string& listen_address, std::string& out_error) {
    if (!module_) {
        out_error = "Algo module must not be null";
        return false;
    }
    if (listen_address.empty()) {
        out_error = "Listen address must not be empty";
        return false;
    }

    listen_address_ = listen_address;
    unix_socket_path_ = ExtractUnixPath(listen_address_);
    CleanupUnixSocketIfNeeded();

    grpc::ServerBuilder builder;
    builder.SetMaxReceiveMessageSize(MAX_GRPC_MESSAGE_BYTES);
    builder.SetMaxSendMessageSize(MAX_GRPC_MESSAGE_BYTES);
    builder.AddListeningPort(listen_address_, grpc::InsecureServerCredentials(), &bound_port_);
    builder.RegisterService(service_.get());

    server_ = builder.BuildAndStart();
    if (!server_) {
        out_error = "Failed to start gRPC server on " + listen_address_;
        CleanupUnixSocketIfNeeded();
        return false;
    }
    return true;
}

void AlgoRunner::Wait() {
    if (server_) {
        server_->Wait();
    }
}

void AlgoRunner::Shutdown() {
    if (shutting_down_.exchange(true)) {
        return;
    }
    if (service_) {
        service_->ShutdownActiveSession();
    }
    if (server_) {
        const auto deadline = std::chrono::system_clock::now() + std::chrono::milliseconds(1000);
        server_->Shutdown(deadline);
        server_->Wait();
        server_.reset();
    }
    CleanupUnixSocketIfNeeded();
}

void AlgoRunner::CleanupUnixSocketIfNeeded() {
    if (!unix_socket_path_.empty()) {
        std::remove(unix_socket_path_.c_str());
    }
}

}  // namespace robot_replay::rpc
