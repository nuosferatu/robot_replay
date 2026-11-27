#ifndef ROBOT_REPLAY_CORE_API_JSON_VALUE_H_
#define ROBOT_REPLAY_CORE_API_JSON_VALUE_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace robot_replay {

// 轻量、零第三方依赖的结构化数据容器，供 AI-Native 的 CommandRegistry 与
// ProbeRegistry 使用，支持简洁的 JSON 序列化并便于后续接入 MCP 桥接层。
class JsonValue {
public:
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;

    enum class Type {
        Null,
        Bool,
        Int,
        Double,
        String,
        Array,
        Object
    };

    JsonValue() : data_(std::monostate{}) {}
    JsonValue(std::nullptr_t) : data_(std::monostate{}) {}
    JsonValue(bool value) : data_(value) {}
    JsonValue(int value) : data_(static_cast<int64_t>(value)) {}
    JsonValue(int64_t value) : data_(value) {}
    JsonValue(double value) : data_(value) {}
    JsonValue(const char* value) : data_(std::string(value)) {}
    JsonValue(std::string value) : data_(std::move(value)) {}
    JsonValue(Array value) : data_(std::move(value)) {}
    JsonValue(Object value) : data_(std::move(value)) {}

    static JsonValue MakeObject(Object entries = {});
    static JsonValue MakeArray(Array items = {});

    Type GetType() const;

    bool IsNull() const { return GetType() == Type::Null; }
    bool IsBool() const { return GetType() == Type::Bool; }
    bool IsInt() const { return GetType() == Type::Int; }
    bool IsDouble() const { return GetType() == Type::Double; }
    bool IsNumber() const { return IsInt() || IsDouble(); }
    bool IsString() const { return GetType() == Type::String; }
    bool IsArray() const { return GetType() == Type::Array; }
    bool IsObject() const { return GetType() == Type::Object; }

    std::optional<bool> AsBool() const;
    std::optional<int64_t> AsInt() const;
    std::optional<double> AsDouble() const;
    std::optional<std::string> AsString() const;

    const Array* AsArray() const;
    const Object* AsObject() const;

    const JsonValue* FindField(const std::string& key) const;
    void SetField(const std::string& key, JsonValue value);
    void PushBack(JsonValue value);

    std::string ToJsonString(bool pretty = false, int indent_spaces = 4) const;

    // 轻量零依赖 JSON 解析器（用于读取 preferences.json 与 workspace 配置文件）
    static std::optional<JsonValue> Parse(std::string_view json_text);

private:
    using Storage = std::variant<std::monostate, bool, int64_t, double, std::string, Array, Object>;

    void AppendJson(std::string& output, bool pretty, int indent_spaces, int depth) const;

    Storage data_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_API_JSON_VALUE_H_
