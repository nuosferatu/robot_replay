#include "rpc/tof_dynamic_obstacle_sim_workspace.h"

#include <cstdlib>
#include <filesystem>
#include <utility>

namespace robot_replay::rpc {

namespace {

void PublishSimStatusLog(SimulationContext& ctx,
                         const std::string& tag,
                         const std::string& message) {
    auto log_payload = std::make_shared<robot_replay::TextLogPayload>();
    log_payload->tag = tag;
    log_payload->content = message;
    ctx.Publish(robot_replay::DataType::TextLog, "/algo/grpc_status", 0, std::move(log_payload), 0);
}

}  // namespace

TofDynamicObstacleSimWorkspace::TofDynamicObstacleSimWorkspace(std::string default_server_binary)
    : default_server_binary_(ResolveDefaultServerBinary(std::move(default_server_binary))) {}

TofDynamicObstacleSimWorkspace::~TofDynamicObstacleSimWorkspace() {
    OnStop();
}

std::string TofDynamicObstacleSimWorkspace::ResolveDefaultServerBinary(
    const std::string& explicit_hint) {
    std::error_code ec;
    if (!explicit_hint.empty() && std::filesystem::exists(explicit_hint, ec)) {
        return explicit_hint;
    }

    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    const std::filesystem::path candidates[] = {
        "/workspace/SHARE_DIR/tof_dynamic_obstacle_sim/tof_dynamic_obstacle_sim",
        cwd / "SHARE_DIR" / "tof_dynamic_obstacle_sim" / "tof_dynamic_obstacle_sim",
        cwd / "build_tof_sim" / "tof_dynamic_obstacle_sim",
        cwd / "sims" / "tof_dynamic_obstacle_sim" / "build" / "tof_dynamic_obstacle_sim",
        "/tmp/rr_tof_sim_build/tof_dynamic_obstacle_sim",
    };
    for (const auto& candidate : candidates) {
        if (std::filesystem::exists(candidate, ec)) {
            return candidate.string();
        }
    }
    return "/workspace/SHARE_DIR/tof_dynamic_obstacle_sim/tof_dynamic_obstacle_sim";
}

WorkspaceConfigSchema TofDynamicObstacleSimWorkspace::ConfigSchema() const {
    WorkspaceConfigSchema schema = BuildDefaultWorkspaceSchema();

    ConfigGroupSpec algo_group;
    algo_group.group_name = "algorithm";
    algo_group.title = "Algorithm (Nezha ToF Sim)";

    ConfigFieldSpec mode_field;
    mode_field.key = "mode";
    mode_field.label = "Process Mode";
    mode_field.tooltip =
        "Managed launches tof_dynamic_obstacle_sim automatically; Attach connects to an external server.";
    mode_field.widget = ConfigFieldWidget::Radio;
    mode_field.default_value = std::string(ALGO_MODE_MANAGED);
    mode_field.options = {ALGO_MODE_MANAGED, ALGO_MODE_ATTACH};
    algo_group.fields.push_back(std::move(mode_field));

    ConfigFieldSpec bin_field;
    bin_field.key = "server_binary";
    bin_field.label = "Server Binary";
    bin_field.tooltip = "Path to standalone tof_dynamic_obstacle_sim executable.";
    bin_field.widget = ConfigFieldWidget::TextInput;
    bin_field.default_value = default_server_binary_;
    bin_field.visible_when_key = "mode";
    bin_field.visible_when_value = ALGO_MODE_MANAGED;
    algo_group.fields.push_back(std::move(bin_field));

    ConfigFieldSpec endpoint_field;
    endpoint_field.key = "endpoint";
    endpoint_field.label = "Endpoint";
    endpoint_field.tooltip =
        "gRPC server address for Attach mode (e.g. 127.0.0.1:50051 or unix:///tmp/tof_sim.sock).";
    endpoint_field.widget = ConfigFieldWidget::TextInput;
    endpoint_field.default_value = std::string("127.0.0.1:50051");
    endpoint_field.visible_when_key = "mode";
    endpoint_field.visible_when_value = ALGO_MODE_ATTACH;
    algo_group.fields.push_back(std::move(endpoint_field));

    ConfigFieldSpec prefix_field;
    prefix_field.key = "output_prefix";
    prefix_field.label = "Output Topic Prefix";
    prefix_field.tooltip = "Topic prefix for Nezha ToF algorithm outputs.";
    prefix_field.widget = ConfigFieldWidget::TextInput;
    prefix_field.default_value = std::string("/algo");
    algo_group.fields.push_back(std::move(prefix_field));

    ConfigFieldSpec tof_conf_field;
    tof_conf_field.key = "tof_config_path";
    tof_conf_field.label = "ToF Config (.conf)";
    tof_conf_field.tooltip =
        "Optional path to dynamic_obstacle_tof.conf (sets RRPERC_TOF_CONFIG_PATH).";
    tof_conf_field.widget = ConfigFieldWidget::TextInput;
    tof_conf_field.default_value = std::string("");
    algo_group.fields.push_back(std::move(tof_conf_field));

    ConfigFieldSpec stair_field;
    stair_field.key = "enable_stair_detection";
    stair_field.label = "Enable Stair Detection";
    stair_field.tooltip = "Send NotifyStairDetect(enable) after controller_init.";
    stair_field.widget = ConfigFieldWidget::Checkbox;
    stair_field.default_value = true;
    algo_group.fields.push_back(std::move(stair_field));

    ConfigFieldSpec bp_field;
    bp_field.key = "backpressure_mode";
    bp_field.label = "Send Backpressure";
    bp_field.tooltip =
        "Block guarantees zero dropped frames for stateful Kalman/sync pipelines; Drop Oldest stays non-blocking.";
    bp_field.widget = ConfigFieldWidget::Radio;
    bp_field.default_value = std::string(BACKPRESSURE_BLOCK);
    bp_field.options = {BACKPRESSURE_BLOCK, BACKPRESSURE_DROP_OLDEST};
    algo_group.fields.push_back(std::move(bp_field));

    schema.groups.push_back(std::move(algo_group));
    return schema;
}

void TofDynamicObstacleSimWorkspace::OnStart(SimulationContext& ctx) {
    OnStop();

    GrpcAlgoBridgeOptions options;
    options.mode = ctx.GetStringParam("algorithm", "mode", ALGO_MODE_MANAGED);
    options.server_binary =
        ctx.GetStringParam("algorithm", "server_binary", default_server_binary_);
    if (options.mode == ALGO_MODE_ATTACH) {
        options.endpoint = ctx.GetStringParam("algorithm", "endpoint", "127.0.0.1:50051");
    } else {
        options.endpoint.clear();
        if (options.server_binary.empty()) {
            options.server_binary = default_server_binary_;
        }
        if (!options.server_binary.empty()) {
            std::error_code ec;
            const auto runtime_dir =
                std::filesystem::path(options.server_binary).parent_path() / "runtime";
            if (std::filesystem::exists(runtime_dir, ec) &&
                std::filesystem::is_directory(runtime_dir, ec)) {
                const char* existing_ld = std::getenv("LD_LIBRARY_PATH");
                options.env_vars["LD_LIBRARY_PATH"] =
                    (existing_ld && *existing_ld)
                        ? (runtime_dir.string() + ":" + existing_ld)
                        : runtime_dir.string();
            }
        }
    }
    options.output_prefix = ctx.GetStringParam("algorithm", "output_prefix", "/algo");
    const std::string bp_mode =
        ctx.GetStringParam("algorithm", "backpressure_mode", BACKPRESSURE_BLOCK);
    options.overflow_policy = (bp_mode == BACKPRESSURE_BLOCK) ? SendOverflowPolicy::Block
                                                              : SendOverflowPolicy::DropOldest;
    options.init_session_timeout_ms = 30000;
    options.stop_session_timeout_ms = 8000;
    options.stop_drain_timeout_ms = 8000;
    options.auto_subscribe = true;

    const std::string tof_conf = ctx.GetStringParam("algorithm", "tof_config_path", "");
    if (!tof_conf.empty()) {
        options.env_vars["RRPERC_TOF_CONFIG_PATH"] = tof_conf;
        options.extra_args.push_back("--tof-config");
        options.extra_args.push_back(tof_conf);
    }

    bridge_ = std::make_unique<GrpcAlgoBridge>();
    std::string error;
    if (!bridge_->Start(ctx, options, error)) {
        PublishSimStatusLog(ctx, "ERROR", "[tof_dynamic_obstacle_sim] " + error);
        bridge_.reset();
        return;
    }

    PublishSimStatusLog(
        ctx,
        "INFO",
        "[tof_dynamic_obstacle_sim] Connected to " + bridge_->Capabilities().algo_name + " (" +
            bridge_->ActiveEndpoint() + "), output_prefix=" + options.output_prefix
    );
}

void TofDynamicObstacleSimWorkspace::OnStop() {
    if (bridge_) {
        bridge_->Stop();
        bridge_.reset();
    }
}

AlgoTransportStats TofDynamicObstacleSimWorkspace::GetTransportStats() const {
    if (!bridge_) {
        return AlgoTransportStats{};
    }
    return bridge_->GetStats();
}

}  // namespace robot_replay::rpc
