#include "core/api/json_value.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace robot_replay {

namespace {

std::string EscapeJsonString(const std::string& input) {
    std::string escaped;
    escaped.reserve(input.size() + 2);
    escaped.push_back('"');

    for (char ch : input) {
        switch (ch) {
            case '"':
                escaped += "\\\"";
                break;
            case '\\':
                escaped += "\\\\";
                break;
            case '\b':
                escaped += "\\b";
                break;
            case '\f':
                escaped += "\\f";
                break;
            case '\n':
                escaped += "\\n";
                break;
            case '\r':
                escaped += "\\r";
                break;
            case '\t':
                escaped += "\\t";
                break;
            default:
                escaped.push_back(ch);
                break;
        }
    }

    escaped.push_back('"');
    return escaped;
}

void AppendIndent(std::string& output, int indent_spaces, int depth) {
    output.append(static_cast<size_t>(indent_spaces * depth), ' ');
}

}  // namespace

JsonValue JsonValue::MakeObject(Object entries) {
    return JsonValue(std::move(entries));
}

JsonValue JsonValue::MakeArray(Array items) {
    return JsonValue(std::move(items));
}

JsonValue::Type JsonValue::GetType() const {
    return static_cast<Type>(data_.index());
}

std::optional<bool> JsonValue::AsBool() const {
    if (const auto* value = std::get_if<bool>(&data_)) {
        return *value;
    }
    return std::nullopt;
}

std::optional<int64_t> JsonValue::AsInt() const {
    if (const auto* value = std::get_if<int64_t>(&data_)) {
        return *value;
    }
    return std::nullopt;
}

std::optional<double> JsonValue::AsDouble() const {
    if (const auto* value = std::get_if<double>(&data_)) {
        return *value;
    }
    if (const auto* value = std::get_if<int64_t>(&data_)) {
        return static_cast<double>(*value);
    }
    return std::nullopt;
}

std::optional<std::string> JsonValue::AsString() const {
    if (const auto* value = std::get_if<std::string>(&data_)) {
        return *value;
    }
    return std::nullopt;
}

const JsonValue::Array* JsonValue::AsArray() const {
    return std::get_if<Array>(&data_);
}

const JsonValue::Object* JsonValue::AsObject() const {
    return std::get_if<Object>(&data_);
}

const JsonValue* JsonValue::FindField(const std::string& key) const {
    const auto* object = AsObject();
    if (object == nullptr) {
        return nullptr;
    }

    const auto it = object->find(key);
    if (it == object->end()) {
        return nullptr;
    }

    return &it->second;
}

void JsonValue::SetField(const std::string& key, JsonValue value) {
    if (!IsObject()) {
        data_ = Object{};
    }
    std::get<Object>(data_)[key] = std::move(value);
}

void JsonValue::PushBack(JsonValue value) {
    if (!IsArray()) {
        data_ = Array{};
    }
    std::get<Array>(data_).push_back(std::move(value));
}

std::string JsonValue::ToJsonString(bool pretty, int indent_spaces) const {
    std::string output;
    AppendJson(output, pretty, indent_spaces, 0);
    return output;
}

void JsonValue::AppendJson(std::string& output, bool pretty, int indent_spaces, int depth) const {
    switch (GetType()) {
        case Type::Null:
            output += "null";
            return;

        case Type::Bool:
            output += std::get<bool>(data_) ? "true" : "false";
            return;

        case Type::Int:
            output += std::to_string(std::get<int64_t>(data_));
            return;

        case Type::Double: {
            const double val = std::get<double>(data_);
            if (!std::isfinite(val)) {
                output += "null";
                return;
            }
            std::ostringstream stream;
            stream << std::setprecision(10) << val;
            output += stream.str();
            return;
        }

        case Type::String:
            output += EscapeJsonString(std::get<std::string>(data_));
            return;

        case Type::Array: {
            const auto& arr = std::get<Array>(data_);
            if (arr.empty()) {
                output += "[]";
                return;
            }

            output.push_back('[');
            for (size_t i = 0; i < arr.size(); ++i) {
                if (i > 0) {
                    output.push_back(',');
                }
                if (pretty) {
                    output.push_back('\n');
                    AppendIndent(output, indent_spaces, depth + 1);
                }
                arr[i].AppendJson(output, pretty, indent_spaces, depth + 1);
            }

            if (pretty) {
                output.push_back('\n');
                AppendIndent(output, indent_spaces, depth);
            }
            output.push_back(']');
            return;
        }

        case Type::Object: {
            const auto& obj = std::get<Object>(data_);
            if (obj.empty()) {
                output += "{}";
                return;
            }

            output.push_back('{');
            bool first = true;
            for (const auto& [key, val] : obj) {
                if (!first) {
                    output.push_back(',');
                }
                first = false;

                if (pretty) {
                    output.push_back('\n');
                    AppendIndent(output, indent_spaces, depth + 1);
                }
                output += EscapeJsonString(key);
                output += pretty ? ": " : ":";
                val.AppendJson(output, pretty, indent_spaces, depth + 1);
            }

            if (pretty) {
                output.push_back('\n');
                AppendIndent(output, indent_spaces, depth);
            }
            output.push_back('}');
            return;
        }
    }
}

namespace {

// 轻量递归下降 JSON 解析器
class JsonParser {
public:
    explicit JsonParser(std::string_view text) : text_(text) {}

    std::optional<JsonValue> ParseRoot() {
        SkipWhitespace();
        auto val = ParseValue();
        if (!val.has_value()) {
            return std::nullopt;
        }
        SkipWhitespace();
        if (pos_ != text_.size()) {
            return std::nullopt;
        }
        return val;
    }

private:
    void SkipWhitespace() {
        while (pos_ < text_.size() &&
               std::isspace(static_cast<unsigned char>(text_[pos_])) != 0) {
            ++pos_;
        }
    }

    bool Consume(char expected) {
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool ConsumeLiteral(std::string_view literal) {
        if (text_.substr(pos_, literal.size()) == literal) {
            pos_ += literal.size();
            return true;
        }
        return false;
    }

    std::optional<JsonValue> ParseValue() {
        SkipWhitespace();
        if (pos_ >= text_.size()) {
            return std::nullopt;
        }

        const char ch = text_[pos_];
        if (ch == '{') {
            return ParseObject();
        }
        if (ch == '[') {
            return ParseArray();
        }
        if (ch == '"') {
            auto str = ParseString();
            if (!str.has_value()) {
                return std::nullopt;
            }
            return JsonValue(std::move(*str));
        }
        if (ch == 't') {
            return ConsumeLiteral("true") ? std::optional<JsonValue>(JsonValue(true)) : std::nullopt;
        }
        if (ch == 'f') {
            return ConsumeLiteral("false") ? std::optional<JsonValue>(JsonValue(false)) : std::nullopt;
        }
        if (ch == 'n') {
            return ConsumeLiteral("null") ? std::optional<JsonValue>(JsonValue(nullptr)) : std::nullopt;
        }
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch)) != 0) {
            return ParseNumber();
        }
        return std::nullopt;
    }

    std::optional<std::string> ParseString() {
        if (!Consume('"')) {
            return std::nullopt;
        }

        std::string out;
        while (pos_ < text_.size()) {
            const char ch = text_[pos_++];
            if (ch == '"') {
                return out;
            }
            if (ch == '\\') {
                if (pos_ >= text_.size()) {
                    return std::nullopt;
                }
                const char esc = text_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(ch);
            }
        }
        return std::nullopt;
    }

    std::optional<JsonValue> ParseNumber() {
        const size_t start = pos_;
        if (text_[pos_] == '-') {
            ++pos_;
        }

        bool has_digits = false;
        while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_])) != 0) {
            has_digits = true;
            ++pos_;
        }
        if (!has_digits) {
            return std::nullopt;
        }

        bool is_float = false;
        if (pos_ < text_.size() && text_[pos_] == '.') {
            is_float = true;
            ++pos_;
            while (pos_ < text_.size() &&
                   std::isdigit(static_cast<unsigned char>(text_[pos_])) != 0) {
                ++pos_;
            }
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
                ++pos_;
            }
            while (pos_ < text_.size() &&
                   std::isdigit(static_cast<unsigned char>(text_[pos_])) != 0) {
                ++pos_;
            }
        }

        const std::string token(text_.substr(start, pos_ - start));
        try {
            if (is_float) {
                return JsonValue(std::stod(token));
            }
            return JsonValue(static_cast<int64_t>(std::stoll(token)));
        } catch (...) {
            return std::nullopt;
        }
    }

    std::optional<JsonValue> ParseArray() {
        if (!Consume('[')) {
            return std::nullopt;
        }
        JsonValue arr = JsonValue::MakeArray();
        SkipWhitespace();
        if (Consume(']')) {
            return arr;
        }

        while (true) {
            auto elem = ParseValue();
            if (!elem.has_value()) {
                return std::nullopt;
            }
            arr.PushBack(std::move(*elem));
            SkipWhitespace();
            if (Consume(']')) {
                return arr;
            }
            if (!Consume(',')) {
                return std::nullopt;
            }
        }
    }

    std::optional<JsonValue> ParseObject() {
        if (!Consume('{')) {
            return std::nullopt;
        }
        JsonValue obj = JsonValue::MakeObject();
        SkipWhitespace();
        if (Consume('}')) {
            return obj;
        }

        while (true) {
            SkipWhitespace();
            auto key = ParseString();
            if (!key.has_value()) {
                return std::nullopt;
            }
            SkipWhitespace();
            if (!Consume(':')) {
                return std::nullopt;
            }
            auto val = ParseValue();
            if (!val.has_value()) {
                return std::nullopt;
            }
            obj.SetField(*key, std::move(*val));
            SkipWhitespace();
            if (Consume('}')) {
                return obj;
            }
            if (!Consume(',')) {
                return std::nullopt;
            }
        }
    }

    std::string_view text_;
    size_t pos_ = 0;
};

}  // namespace

std::optional<JsonValue> JsonValue::Parse(std::string_view json_text) {
    JsonParser parser(json_text);
    return parser.ParseRoot();
}

}  // namespace robot_replay
