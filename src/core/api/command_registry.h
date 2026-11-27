#ifndef ROBOT_REPLAY_CORE_API_COMMAND_REGISTRY_H_
#define ROBOT_REPLAY_CORE_API_COMMAND_REGISTRY_H_

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/api/json_value.h"

namespace robot_replay {

struct CommandResult {
    bool ok = false;
    std::string error_message;
    JsonValue data = JsonValue::MakeObject();

    static CommandResult Success(JsonValue payload = JsonValue::MakeObject());
    static CommandResult Failure(std::string message);

    JsonValue ToJson() const;
};

struct CommandParamSpec {
    std::string name;
    std::string type;
    std::string description;
    bool required = true;
};

struct CommandDescriptor {
    std::string name;
    std::string description;
    std::vector<CommandParamSpec> params;

    JsonValue ToJson() const;
};

using CommandHandler = std::function<CommandResult(const JsonValue& args)>;

// UI 层与未来外部自动化 / MCP 适配器共用的统一命令分发中心。
// 所有状态修改均通过已注册命令执行，杜绝模块间的侵入式直接调用。
class CommandRegistry {
public:
    bool RegisterCommand(CommandDescriptor descriptor, CommandHandler handler);
    bool HasCommand(const std::string& name) const;

    CommandResult Execute(const std::string& name,
                          const JsonValue& args = JsonValue::MakeObject()) const;

    std::vector<CommandDescriptor> ListCommands() const;
    JsonValue DescribeAllAsJson() const;

private:
    struct Entry {
        CommandDescriptor descriptor;
        CommandHandler handler;
    };

    std::map<std::string, Entry> commands_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_API_COMMAND_REGISTRY_H_
