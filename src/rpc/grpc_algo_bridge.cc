#include "rpc/grpc_algo_bridge.h"

#include <atomic>
#include <cstdio>
#include <utility>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace robot_replay::rpc {

namespace {

std::atomic<uint64_t> g_bridge_seq{0};

std::string ExtractUnixPathIfAny(const std::string& endpoint) {
    constexpr const char* PREFIX = "unix://";
    const std::string prefix_str(PREFIX);
    if (endpoint.rfind(prefix_str, 0) == 0) {
        return endpoint.substr(prefix_str.size());
    }
    return {};
}

}  // namespace

GrpcAlgoBridge::GrpcAlgoBridge() : client_(std::make_unique<GrpcAlgoClient>()) {}

GrpcAlgoBridge::~GrpcAlgoBridge() {
    Stop();
}

std::string GrpcAlgoBridge::GenerateTempUnixEndpoint() {
    const uint64_t seq = g_bridge_seq.fetch_add(1) + 1;
#if !defined(_WIN32)
    const long pid = static_cast<long>(::getpid());
    return "unix:///tmp/robot_replay_algo_" + std::to_string(pid) + "_" + std::to_string(seq) +
           ".sock";
#else
    return "127.0.0.1:" + std::to_string(50100 + (seq % 1000));
#endif
}

bool GrpcAlgoBridge::Start(SimulationContext& ctx,
                           const GrpcAlgoBridgeOptions& options,
                           std::string& out_error) {
    Stop();

    stop_drain_timeout_ms_ = options.stop_drain_timeout_ms;
    managed_process_ = (options.mode != ALGO_MODE_ATTACH);

    if (managed_process_) {
        active_endpoint_ =
            options.endpoint.empty() ? GenerateTempUnixEndpoint() : options.endpoint;
        managed_unix_socket_path_ = ExtractUnixPathIfAny(active_endpoint_);

        std::vector<std::string> args = {"--listen", active_endpoint_};
        if (!options.output_prefix.empty()) {
            args.push_back("--output-prefix");
            args.push_back(options.output_prefix);
        }
        for (const auto& extra : options.extra_args) {
            args.push_back(extra);
        }

        if (!subprocess_.Start(options.server_binary, args, out_error)) {
            Stop();
            return false;
        }
    } else {
        active_endpoint_ = options.endpoint;
        managed_unix_socket_path_.clear();
    }

    if (!client_->Connect(active_endpoint_, options.connect_timeout_ms, out_error)) {
        Stop();
        return false;
    }

    std::string cap_error;
    if (!client_->GetCapabilities(capabilities_, cap_error)) {
        capabilities_ = RemoteAlgoCapabilities{};
    }

    const uint64_t sid = g_bridge_seq.fetch_add(1) + 1;
    const std::string session_id = "session_" + std::to_string(sid);
    const std::string config_json = ctx.Config().ToJsonString(false);

    auto output_hook = options.output_hook;
    std::vector<CoreSubscriptionSpec> active_subs;
    const bool started = client_->StartSession(
        session_id,
        config_json,
        options.output_prefix,
        [&ctx, output_hook](robot_replay::DataRecord record) mutable {
            if (output_hook && !output_hook(record)) {
                return;
            }
            // 默认自动写入快照中心，渲染器下拉列表即可直接选中该 Topic
            ctx.Publish(std::move(record));
        },
        active_subs,
        out_error
    );
    if (!started) {
        Stop();
        return false;
    }

    if (options.auto_subscribe) {
        const auto& effective_subs =
            !options.override_subscriptions.empty() ? options.override_subscriptions : active_subs;
        RegisterSubscriptions(ctx, effective_subs);
    }

    return true;
}

bool GrpcAlgoBridge::Send(const robot_replay::DataRecord& record) {
    if (!client_) {
        return false;
    }
    return client_->Send(record);
}

void GrpcAlgoBridge::Stop() {
    if (client_) {
        client_->StopSession(stop_drain_timeout_ms_);
    }
    if (managed_process_) {
        subprocess_.Stop();
        if (!managed_unix_socket_path_.empty()) {
            std::remove(managed_unix_socket_path_.c_str());
            managed_unix_socket_path_.clear();
        }
        managed_process_ = false;
    }
    active_endpoint_.clear();
}

AlgoTransportStats GrpcAlgoBridge::GetStats() const {
    if (!client_) {
        return AlgoTransportStats{};
    }
    return client_->GetStats();
}

void GrpcAlgoBridge::RegisterSubscriptions(SimulationContext& ctx,
                                           const std::vector<CoreSubscriptionSpec>& specs) {
    if (specs.empty()) {
        return;
    }

    bool subscribed_all = false;
    for (const auto& spec : specs) {
        const bool wildcard_topic = spec.topic.empty() || spec.topic == "*";
        if (spec.data_type == robot_replay::DataType::Unknown && wildcard_topic) {
            if (!subscribed_all) {
                subscribed_all = true;
                ctx.SubscribeAll([this](const robot_replay::DataRecord& rec) { Send(rec); });
            }
            break;
        }
    }
    if (subscribed_all) {
        return;
    }

    for (const auto& spec : specs) {
        const bool wildcard_topic = spec.topic.empty() || spec.topic == "*";
        if (spec.data_type == robot_replay::DataType::Unknown) {
            const std::string wanted_topic = spec.topic;
            ctx.SubscribeAll([this, wanted_topic](const robot_replay::DataRecord& rec) {
                if (rec.topic == wanted_topic) {
                    Send(rec);
                }
            });
        } else if (wildcard_topic) {
            ctx.SubscribeByType(spec.data_type,
                                [this](const robot_replay::DataRecord& rec) { Send(rec); });
        } else {
            ctx.Subscribe(spec.data_type, spec.topic,
                          [this](const robot_replay::DataRecord& rec) { Send(rec); });
        }
    }
}

}  // namespace robot_replay::rpc
