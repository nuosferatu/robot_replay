#include "rpc/grpc_algo_bridge.h"

#include <atomic>
#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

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

    alive_flag_ = std::make_shared<std::atomic<bool>>(true);
    stop_drain_timeout_ms_ = options.stop_drain_timeout_ms;
    managed_process_ = (options.mode != ALGO_MODE_ATTACH);

    GrpcAlgoClientOptions client_opts;
    client_opts.max_send_queue_size = options.max_send_queue_size;
    client_opts.overflow_policy = options.overflow_policy;
    client_opts.send_block_timeout_ms = options.send_block_timeout_ms;
    client_opts.control_rpc_timeout_ms = options.control_rpc_timeout_ms;
    client_opts.init_session_timeout_ms = options.init_session_timeout_ms;
    client_opts.stop_session_timeout_ms = options.stop_session_timeout_ms;
    client_->Configure(client_opts);

    if (managed_process_) {
        active_endpoint_ =
            options.endpoint.empty() ? GenerateTempUnixEndpoint() : options.endpoint;
        managed_unix_socket_path_ = ExtractUnixPathIfAny(active_endpoint_);

        SubprocessOptions proc_opts;
        proc_opts.executable_path = options.server_binary;
        proc_opts.working_directory = options.working_directory;
        proc_opts.env_vars = options.env_vars;
        proc_opts.capture_output = options.capture_subprocess_output;
        proc_opts.args = {"--listen", active_endpoint_};
        if (!options.output_prefix.empty()) {
            proc_opts.args.push_back("--output-prefix");
            proc_opts.args.push_back(options.output_prefix);
        }
        for (const auto& extra : options.extra_args) {
            proc_opts.args.push_back(extra);
        }

        const auto alive = alive_flag_;
        const bool pub_stderr = options.publish_subprocess_stderr_log;
        const std::string stderr_topic =
            options.subprocess_stderr_topic.empty() ? "/algo/process_stderr"
                                                    : options.subprocess_stderr_topic;
        auto user_on_output = options.on_process_output;
        proc_opts.on_output =
            [&ctx, alive, pub_stderr, stderr_topic, user_on_output](
                bool is_stderr, const std::string& line) {
                if (!alive->load()) {
                    return;
                }
                if (user_on_output) {
                    user_on_output(is_stderr, line);
                }
                if (is_stderr && pub_stderr) {
                    auto payload = std::make_shared<robot_replay::TextLogPayload>();
                    payload->tag = "STDERR";
                    payload->content = line;
                    ctx.Publish(robot_replay::DataType::TextLog, stderr_topic, 0, std::move(payload), 0);
                }
            };

        auto user_on_exit = options.on_process_exit;
        proc_opts.on_exit = [&ctx, alive, stderr_topic, user_on_exit](int exit_code, int term_sig) {
            if (!alive->load()) {
                return;
            }
            auto payload = std::make_shared<robot_replay::TextLogPayload>();
            payload->tag = "ERROR";
            payload->content = (term_sig > 0)
                                   ? ("Algorithm subprocess crashed with signal " +
                                      std::to_string(term_sig))
                                   : ("Algorithm subprocess exited unexpectedly (code=" +
                                      std::to_string(exit_code) + ")");
            ctx.Publish(robot_replay::DataType::TextLog, stderr_topic, 0, std::move(payload), 0);
            if (user_on_exit) {
                user_on_exit(exit_code, term_sig);
            }
        };

        if (!subprocess_.Start(proc_opts, out_error)) {
            Stop();
            return false;
        }
    } else {
        active_endpoint_ = options.endpoint;
        managed_unix_socket_path_.clear();
    }

    if (!client_->Connect(active_endpoint_, options.connect_timeout_ms, out_error)) {
        if (managed_process_) {
            const std::string stderr_summary = subprocess_.RecentStderrSummary();
            if (!stderr_summary.empty()) {
                out_error += " | stderr: " + stderr_summary;
            }
        }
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

    std::shared_ptr<robot_replay::ITextLogParser> active_log_parser = options.text_log_parser;
    if (!active_log_parser && options.enable_default_text_log_parser) {
        active_log_parser = std::make_shared<robot_replay::PerceptorTextLogParser>(true);
    }
    if (active_log_parser) {
        active_log_parser->Reset();
    }

    auto output_hook = options.output_hook;
    std::vector<CoreSubscriptionSpec> active_subs;
    const bool started = client_->StartSession(
        session_id,
        config_json,
        options.output_prefix,
        [&ctx, output_hook, active_log_parser](robot_replay::DataRecord record) mutable {
            // 对算法完整回传的原始 TextLog，先经专用动态文本解析器解析（拆分行、提标签/时间戳与派生记录）
            if (record.data_type == robot_replay::DataType::TextLog && active_log_parser) {
                std::vector<robot_replay::DataRecord> parsed_records;
                active_log_parser->ParseRecord(record, parsed_records);
                for (auto& out_rec : parsed_records) {
                    if (output_hook && !output_hook(out_rec)) {
                        continue;
                    }
                    ctx.Publish(std::move(out_rec));
                }
                return;
            }

            if (output_hook && !output_hook(record)) {
                return;
            }
            // 默认自动写入快照中心，渲染器下拉列表即可直接选中该 Topic
            ctx.Publish(std::move(record));
        },
        active_subs,
        out_error,
        options.log_topic
    );
    if (!started) {
        if (managed_process_) {
            const std::string stderr_summary = subprocess_.RecentStderrSummary();
            if (!stderr_summary.empty()) {
                out_error += " | stderr: " + stderr_summary;
            }
        }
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
    if (alive_flag_) {
        alive_flag_->store(false);
    }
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

std::string GrpcAlgoBridge::RecentProcessStderr(size_t max_lines) const {
    return subprocess_.RecentStderrSummary(max_lines);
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
