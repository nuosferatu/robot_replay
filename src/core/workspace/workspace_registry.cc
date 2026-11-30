#include "core/workspace/workspace_registry.h"

#include "core/parsers/builtin_parsers.h"
#include "core/workspace/default_workspace.h"
#include "core/workspace/tof_dynamic_obstacle_workspace.h"

namespace robot_replay {

namespace {

// 纯 JSON 布局工作区的默认空仿真实例：不订阅也不额外发布，仅沿用默认解析器开关配置
class EmptySimulationWorkspace : public ISimulationWorkspace {
public:
    explicit EmptySimulationWorkspace(std::string name) : name_(std::move(name)) {}

    std::string Name() const override { return name_; }

    void OnStart(SimulationContext& /*ctx*/) override {}

private:
    std::string name_;
};

}  // namespace

WorkspaceConfigSchema BuildDefaultWorkspaceSchema() {
    WorkspaceConfigSchema schema;

    // 1. 解析器启停分组（Checkbox）
    ConfigGroupSpec parser_group;
    parser_group.group_name = "parser";
    parser_group.title = "Parser";
    for (const auto& parser : CreateBuiltinParsers()) {
        if (!parser) {
            continue;
        }
        ConfigFieldSpec field;
        field.key = parser->Name();
        field.label = parser->Name();
        field.widget = ConfigFieldWidget::Checkbox;
        field.default_value = true;
        parser_group.fields.push_back(std::move(field));
    }
    schema.groups.push_back(std::move(parser_group));

    // 2. 仿真投喂模式分组（Radio：默认 Follow Playback，切换 Fixed Speed 后显示模拟速率下拉框）
    ConfigGroupSpec sim_group;
    sim_group.group_name = "simulation";
    sim_group.title = "Simulation";

    ConfigFieldSpec feed_mode;
    feed_mode.key = "feed_mode";
    feed_mode.label = "Feed Mode";
    feed_mode.widget = ConfigFieldWidget::Radio;
    feed_mode.default_value = std::string(FEED_MODE_FOLLOW_PLAYBACK);
    feed_mode.options = {FEED_MODE_FOLLOW_PLAYBACK, FEED_MODE_FIXED_SPEED};
    sim_group.fields.push_back(std::move(feed_mode));

    ConfigFieldSpec sim_speed;
    sim_speed.key = "sim_speed";
    sim_speed.label = "Simulation Speed";
    sim_speed.widget = ConfigFieldWidget::Dropdown;
    sim_speed.default_value = std::string("1x");
    sim_speed.options = {"0.1x", "0.5x", "1x", "2x", "4x", "8x", "16x", "32x", "64x", "128x", "MAX"};
    sim_speed.visible_when_key = "feed_mode";
    sim_speed.visible_when_value = FEED_MODE_FIXED_SPEED;
    sim_group.fields.push_back(std::move(sim_speed));

    schema.groups.push_back(std::move(sim_group));
    return schema;
}

JsonValue BuildDefaultParserConfig() {
    return BuildDefaultWorkspaceSchema().BuildDefaultConfig();
}

JsonValue MergeWorkspaceConfig(const JsonValue& defaults, const JsonValue& persisted) {
    JsonValue merged = defaults.IsObject() ? defaults : JsonValue::MakeObject();
    const auto* persisted_obj = persisted.AsObject();
    if (persisted_obj == nullptr) {
        return merged;
    }

    for (const auto& [group_name, group_val] : *persisted_obj) {
        const auto* persisted_group = group_val.AsObject();
        if (persisted_group == nullptr) {
            continue;
        }

        JsonValue merged_group = JsonValue::MakeObject();
        if (const auto* default_grp = merged.FindField(group_name);
            default_grp != nullptr && default_grp->AsObject() != nullptr) {
            merged_group = *default_grp;
        }

        for (const auto& [key, val] : *persisted_group) {
            merged_group.SetField(key, val);
        }
        merged.SetField(group_name, std::move(merged_group));
    }

    return merged;
}

bool IsParserEnabledInConfig(const JsonValue& config, const std::string& parser_name) {
    const JsonValue* parser_group = config.FindField("parser");
    if (parser_group == nullptr || !parser_group->IsObject()) {
        return true;
    }
    const JsonValue* flag = parser_group->FindField(parser_name);
    if (flag == nullptr || !flag->AsBool().has_value()) {
        // config.json 已显式定义 parser 分组时，未列出的解析器视为不启用
        return false;
    }
    return *flag->AsBool();
}

std::string GetFeedModeFromConfig(const JsonValue& config) {
    const JsonValue* sim_group = config.FindField("simulation");
    if (sim_group == nullptr || !sim_group->IsObject()) {
        return FEED_MODE_FOLLOW_PLAYBACK;
    }
    const JsonValue* val = sim_group->FindField("feed_mode");
    if (val == nullptr || !val->AsString().has_value() || val->AsString()->empty()) {
        return FEED_MODE_FOLLOW_PLAYBACK;
    }
    return *val->AsString();
}

std::string GetFixedSimSpeedFromConfig(const JsonValue& config) {
    const JsonValue* sim_group = config.FindField("simulation");
    if (sim_group == nullptr || !sim_group->IsObject()) {
        return "1x";
    }
    const JsonValue* val = sim_group->FindField("sim_speed");
    if (val == nullptr || !val->AsString().has_value() || val->AsString()->empty()) {
        return "1x";
    }
    return *val->AsString();
}

WorkspaceRegistry::WorkspaceRegistry() {
    Register("default", []() { return std::make_unique<DefaultWorkspace>(); });
    Register(TofDynamicObstacleWorkspace::WORKSPACE_NAME, []() {
        return std::make_unique<TofDynamicObstacleWorkspace>();
    });
}

void WorkspaceRegistry::Register(const std::string& name, Factory factory) {
    if (!name.empty() && factory) {
        factories_[name] = std::move(factory);
    }
}

std::unique_ptr<ISimulationWorkspace> WorkspaceRegistry::Create(const std::string& name) const {
    if (const auto it = factories_.find(name); it != factories_.end()) {
        return it->second();
    }
    return std::make_unique<EmptySimulationWorkspace>(name.empty() ? "default" : name);
}

std::vector<std::string> WorkspaceRegistry::ListRegisteredNames() const {
    std::vector<std::string> names;
    names.reserve(factories_.size());
    for (const auto& [name, _] : factories_) {
        names.push_back(name);
    }
    return names;
}

}  // namespace robot_replay
