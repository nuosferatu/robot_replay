#include "rpc/grpc_echo_workspace.h"

#include <filesystem>
#include <utility>

namespace robot_replay::rpc {

namespace {

void PublishBridgeStatusLog(SimulationContext& ctx,
                            const std::string& tag,
                            const std::string& message) {
    auto log_payload = std::make_shared<robot_replay::TextLogPayload>();
    log_payload->tag = tag;
    log_payload->content = message;
    ctx.Publish(robot_replay::DataType::TextLog, "/algo/grpc_status", 0, std::move(log_payload), 0);
}

}  // namespace

GrpcEchoWorkspace::GrpcEchoWorkspace(std::string default_server_binary)
    : default_server_binary_(ResolveDefaultServerBinary(default_server_binary)) {}

GrpcEchoWorkspace::~GrpcEchoWorkspace() {
    OnStop();
}

std::string GrpcEchoWorkspace::ResolveDefaultServerBinary(const std::string& explicit_hint) {
    std::error_code ec;
    if (!explicit_hint.empty() && std::filesystem::exists(explicit_hint, ec)) {
        return explicit_hint;
    }

#ifdef ROBOT_REPLAY_ECHO_SERVER_BIN
    const std::string build_bin = ROBOT_REPLAY_ECHO_SERVER_BIN;
    if (!build_bin.empty() && std::filesystem::exists(build_bin, ec)) {
        return build_bin;
    }
#endif

    const std::filesystem::path cwd_candidate =
        std::filesystem::current_path(ec) / "build" / "src" / "rpc" / "echo_algo_server";
    if (std::filesystem::exists(cwd_candidate, ec)) {
        return cwd_candidate.string();
    }

    return explicit_hint;
}

WorkspaceConfigSchema GrpcEchoWorkspace::ConfigSchema() const {
    WorkspaceConfigSchema schema = BuildDefaultWorkspaceSchema();

    ConfigGroupSpec algo_group;
    algo_group.group_name = "algorithm";
    algo_group.title = "Algorithm (gRPC)";

    ConfigFieldSpec mode_field;
    mode_field.key = "mode";
    mode_field.label = "Process Mode";
    mode_field.tooltip =
        "Managed launches echo_algo_server automatically; Attach connects to an already running server.";
    mode_field.widget = ConfigFieldWidget::Radio;
    mode_field.default_value = std::string(ALGO_MODE_MANAGED);
    mode_field.options = {ALGO_MODE_MANAGED, ALGO_MODE_ATTACH};
    algo_group.fields.push_back(std::move(mode_field));

    ConfigFieldSpec bin_field;
    bin_field.key = "server_binary";
    bin_field.label = "Server Binary";
    bin_field.tooltip = "Path to the standalone gRPC algorithm server executable.";
    bin_field.widget = ConfigFieldWidget::TextInput;
    bin_field.default_value = default_server_binary_;
    bin_field.visible_when_key = "mode";
    bin_field.visible_when_value = ALGO_MODE_MANAGED;
    algo_group.fields.push_back(std::move(bin_field));

    ConfigFieldSpec endpoint_field;
    endpoint_field.key = "endpoint";
    endpoint_field.label = "Endpoint";
    endpoint_field.tooltip =
        "gRPC server address for Attach mode (e.g. 127.0.0.1:50051 or unix:///tmp/echo.sock).";
    endpoint_field.widget = ConfigFieldWidget::TextInput;
    endpoint_field.default_value = std::string("127.0.0.1:50051");
    endpoint_field.visible_when_key = "mode";
    endpoint_field.visible_when_value = ALGO_MODE_ATTACH;
    algo_group.fields.push_back(std::move(endpoint_field));

    ConfigFieldSpec prefix_field;
    prefix_field.key = "output_prefix";
    prefix_field.label = "Output Topic Prefix";
    prefix_field.tooltip = "Prefix added to echoed topics so they appear cleanly in renderers.";
    prefix_field.widget = ConfigFieldWidget::TextInput;
    prefix_field.default_value = std::string("/echo");
    algo_group.fields.push_back(std::move(prefix_field));

    ConfigFieldSpec bp_field;
    bp_field.key = "backpressure_mode";
    bp_field.label = "Send Backpressure";
    bp_field.tooltip =
        "Drop Oldest keeps UI non-blocking; Block applies backpressure to guarantee zero frame loss.";
    bp_field.widget = ConfigFieldWidget::Radio;
    bp_field.default_value = std::string(BACKPRESSURE_DROP_OLDEST);
    bp_field.options = {BACKPRESSURE_DROP_OLDEST, BACKPRESSURE_BLOCK};
    algo_group.fields.push_back(std::move(bp_field));

    schema.groups.push_back(std::move(algo_group));
    return schema;
}

void GrpcEchoWorkspace::OnStart(SimulationContext& ctx) {
    OnStop();

    GrpcAlgoBridgeOptions options;
    options.mode = ctx.GetStringParam("algorithm", "mode", ALGO_MODE_MANAGED);
    options.server_binary =
        ctx.GetStringParam("algorithm", "server_binary", default_server_binary_);
    if (options.mode == ALGO_MODE_ATTACH) {
        options.endpoint = ctx.GetStringParam("algorithm", "endpoint", "127.0.0.1:50051");
    } else {
        // Managed 模式自动分配唯一 UDS 路径，避免多实例端口冲突
        options.endpoint.clear();
        if (options.server_binary.empty()) {
            options.server_binary = default_server_binary_;
        }
    }
    options.output_prefix = ctx.GetStringParam("algorithm", "output_prefix", "/echo");
    const std::string bp_mode =
        ctx.GetStringParam("algorithm", "backpressure_mode", BACKPRESSURE_DROP_OLDEST);
    options.overflow_policy = (bp_mode == BACKPRESSURE_BLOCK) ? SendOverflowPolicy::Block
                                                              : SendOverflowPolicy::DropOldest;
    options.auto_subscribe = true;

    bridge_ = std::make_unique<GrpcAlgoBridge>();
    std::string error;
    if (!bridge_->Start(ctx, options, error)) {
        PublishBridgeStatusLog(ctx, "ERROR", "[grpc_echo_test] " + error);
        bridge_.reset();
        return;
    }

    PublishBridgeStatusLog(
        ctx,
        "INFO",
        "[grpc_echo_test] Connected to " + bridge_->Capabilities().algo_name + " (" +
            bridge_->ActiveEndpoint() + "), output_prefix=" + options.output_prefix
    );
}

void GrpcEchoWorkspace::OnStop() {
    if (bridge_) {
        bridge_->Stop();
        bridge_.reset();
    }
}

AlgoTransportStats GrpcEchoWorkspace::GetTransportStats() const {
    if (!bridge_) {
        return AlgoTransportStats{};
    }
    return bridge_->GetStats();
}

}  // namespace robot_replay::rpc
