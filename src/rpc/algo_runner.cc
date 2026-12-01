#include "rpc/algo_runner.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <thread>
#include <utility>

#include "rpc/algo_message_codec.h"

namespace robot_replay::rpc {

namespace {

constexpr const char* UNIX_PREFIX = "unix://";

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
    explicit ServiceImpl(algo::IAlgoModule* module) : module_(module) {}

    void ShutdownActiveSession() {
        std::shared_ptr<StreamWriteQueue> writer;
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            writer = std::move(active_writer_);
            session_initialized_ = false;
            active_session_id_.clear();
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

        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            if (session_initialized_) {
                module_->Shutdown();
                session_initialized_ = false;
            }
            active_session_id_ = request->session_id();
            output_seq_.store(0);
        }

        algo::AlgoInitConfig cfg;
        cfg.session_id = request->session_id();
        cfg.config_json = request->config_json();
        cfg.output_prefix = request->output_prefix();

        std::string init_error;
        const bool ok = module_->Init(
            cfg,
            [this](algo::AlgoMessage out_msg) { HandleAlgoOutput(std::move(out_msg)); },
            init_error
        );

        if (!ok) {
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
            active_session_id_.clear();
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
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            active_writer_ = writer;
        }

        DataEnvelope incoming;
        while (stream->Read(&incoming)) {
            algo::AlgoMessage algo_msg;
            if (!DecodeAlgoMessage(incoming, algo_msg)) {
                continue;
            }
            module_->OnInput(algo_msg);
        }

        // 客户端写端关闭后，排空所有尚未写出的算法输出再返回 OK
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
    void HandleAlgoOutput(algo::AlgoMessage out_msg) {
        std::shared_ptr<StreamWriteQueue> writer;
        std::string session_id;
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            writer = active_writer_;
            session_id = active_session_id_;
        }
        if (!writer) {
            return;
        }

        DataEnvelope envelope;
        const uint64_t seq = output_seq_.fetch_add(1) + 1;
        if (!EncodeAlgoMessage(out_msg, session_id, seq, envelope)) {
            return;
        }
        writer->Enqueue(std::move(envelope));
    }

    algo::IAlgoModule* module_ = nullptr;
    std::mutex session_mutex_;
    bool session_initialized_ = false;
    std::string active_session_id_;
    std::shared_ptr<StreamWriteQueue> active_writer_;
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
        const auto deadline = std::chrono::system_clock::now() + std::chrono::milliseconds(500);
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
