#ifndef ROBOT_REPLAY_CORE_WORKSPACE_WORKSPACE_CONFIG_SCHEMA_H_
#define ROBOT_REPLAY_CORE_WORKSPACE_WORKSPACE_CONFIG_SCHEMA_H_

#include <functional>
#include <string>
#include <vector>

#include "core/api/json_value.h"

namespace robot_replay {

// 工作区参数配置项的 UI 控件类型：
// - JSON 文件（config.json）仅保存纯粹的数据键值；
// - 具体每个字段按什么控件显示、有哪些下拉/单选候选项、数值如何校验，均由 C++ Schema 显式定义。
enum class ConfigFieldWidget {
    Checkbox,   // 布尔开关
    Dropdown,   // 下拉列表单选
    Radio,      // 单选按钮组
    TextInput   // 文本/数值编辑框（支持附加校验回调）
};

inline std::string ConfigFieldWidgetToString(ConfigFieldWidget widget) {
    switch (widget) {
        case ConfigFieldWidget::Checkbox:
            return "checkbox";
        case ConfigFieldWidget::Dropdown:
            return "dropdown";
        case ConfigFieldWidget::Radio:
            return "radio";
        case ConfigFieldWidget::TextInput:
            return "text_input";
    }
    return "checkbox";
}

// 单个参数配置项的 C++ 描述元信息（类似渲染器属性定义，与 config.json 数据完全解耦）
struct ConfigFieldSpec {
    std::string key;                     // 对应 config.json 第二层键名
    std::string label;                   // 界面展示标签（为空时默认展示 key）
    std::string tooltip;                 // 可选参数悬浮提示文案（为空时回退读取外部 tooltips.json）
    ConfigFieldWidget widget = ConfigFieldWidget::Checkbox;
    JsonValue default_value;             // 默认数据值
    std::vector<std::string> options;    // Dropdown / Radio 的候选选项列表

    // 可选同组条件显隐：例如 sim_speed 仅在 feed_mode == "Fixed Speed" 时显示
    std::string visible_when_key;
    std::string visible_when_value;

    // 可选自定义校验器（返回空串表示合法，否则返回错误原因）
    std::function<std::string(const JsonValue&)> validator;

    std::string DisplayLabel() const {
        return label.empty() ? key : label;
    }

    // 按字段类型与约束校验新值合法性
    bool ValidateValue(const JsonValue& value, std::string& out_error) const {
        if (widget == ConfigFieldWidget::Checkbox) {
            if (!value.IsBool()) {
                out_error = "Field '" + key + "' expects a boolean value";
                return false;
            }
        } else if (widget == ConfigFieldWidget::Dropdown || widget == ConfigFieldWidget::Radio) {
            if (!value.IsString() || !value.AsString().has_value()) {
                out_error = "Field '" + key + "' expects a string option";
                return false;
            }
            const std::string chosen = *value.AsString();
            bool matched = options.empty();
            for (const auto& opt : options) {
                if (opt == chosen) {
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                out_error = "Invalid option '" + chosen + "' for field '" + key + "'";
                return false;
            }
        } else if (widget == ConfigFieldWidget::TextInput) {
            if (!value.IsString() && !value.IsNumber()) {
                out_error = "Field '" + key + "' expects a string or number value";
                return false;
            }
        }

        if (validator) {
            const std::string err = validator(value);
            if (!err.empty()) {
                out_error = err;
                return false;
            }
        }
        return true;
    }
};

// 第一层分组描述（对应 config.json 第一层键名，窗口内以加大加粗字体显示组名）
struct ConfigGroupSpec {
    std::string group_name;
    std::string title;
    std::vector<ConfigFieldSpec> fields;

    std::string DisplayTitle() const {
        return title.empty() ? group_name : title;
    }
};

// 某个 Workspace 完整的参数配置 Schema
struct WorkspaceConfigSchema {
    std::vector<ConfigGroupSpec> groups;

    // 由 Schema 自动生成该工作区纯净的默认 config.json 数据对象
    JsonValue BuildDefaultConfig() const {
        JsonValue root = JsonValue::MakeObject();
        for (const auto& group : groups) {
            JsonValue group_obj = JsonValue::MakeObject();
            for (const auto& field : group.fields) {
                group_obj.SetField(field.key, field.default_value);
            }
            root.SetField(group.group_name, std::move(group_obj));
        }
        return root;
    }

    const ConfigFieldSpec* FindField(const std::string& group_name,
                                     const std::string& key) const {
        for (const auto& group : groups) {
            if (group.group_name != group_name) {
                continue;
            }
            for (const auto& field : group.fields) {
                if (field.key == key) {
                    return &field;
                }
            }
        }
        return nullptr;
    }
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_WORKSPACE_WORKSPACE_CONFIG_SCHEMA_H_
