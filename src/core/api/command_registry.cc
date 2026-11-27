#include "core/api/command_registry.h"

namespace robot_replay {

CommandResult CommandResult::Success(JsonValue payload) {
    CommandResult result;
    result.ok = true;
    result.data = std::move(payload);
    return result;
}

CommandResult CommandResult::Failure(std::string message) {
    CommandResult result;
    result.ok = false;
    result.error_message = std::move(message);
    return result;
}

JsonValue CommandResult::ToJson() const {
    JsonValue root = JsonValue::MakeObject();
    root.SetField("ok", ok);
    if (!ok) {
        root.SetField("error", error_message);
    }
    root.SetField("data", data);
    return root;
}

JsonValue CommandDescriptor::ToJson() const {
    JsonValue root = JsonValue::MakeObject();
    root.SetField("name", name);
    root.SetField("description", description);

    JsonValue param_list = JsonValue::MakeArray();
    for (const auto& param : params) {
        JsonValue item = JsonValue::MakeObject();
        item.SetField("name", param.name);
        item.SetField("type", param.type);
        item.SetField("description", param.description);
        item.SetField("required", param.required);
        param_list.PushBack(std::move(item));
    }

    root.SetField("params", std::move(param_list));
    return root;
}

bool CommandRegistry::RegisterCommand(CommandDescriptor descriptor, CommandHandler handler) {
    if (descriptor.name.empty() || !handler) {
        return false;
    }

    const std::string key = descriptor.name;
    auto [it, inserted] = commands_.emplace(
        key,
        Entry{std::move(descriptor), std::move(handler)}
    );
    return inserted;
}

bool CommandRegistry::HasCommand(const std::string& name) const {
    return commands_.find(name) != commands_.end();
}

CommandResult CommandRegistry::Execute(const std::string& name, const JsonValue& args) const {
    const auto it = commands_.find(name);
    if (it == commands_.end()) {
        return CommandResult::Failure("Unknown command: " + name);
    }

    return it->second.handler(args);
}

std::vector<CommandDescriptor> CommandRegistry::ListCommands() const {
    std::vector<CommandDescriptor> list;
    list.reserve(commands_.size());

    for (const auto& [name, entry] : commands_) {
        list.push_back(entry.descriptor);
    }

    return list;
}

JsonValue CommandRegistry::DescribeAllAsJson() const {
    JsonValue list = JsonValue::MakeArray();

    for (const auto& [name, entry] : commands_) {
        list.PushBack(entry.descriptor.ToJson());
    }

    return list;
}

}  // namespace robot_replay
