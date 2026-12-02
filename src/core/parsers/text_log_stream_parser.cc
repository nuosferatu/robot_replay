#include "core/parsers/text_log_stream_parser.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <limits>
#include <memory>
#include <utility>

namespace robot_replay {

namespace {

std::string_view TakeWhitespaceWord(std::string_view& text) {
    const size_t start = text.find_first_not_of(" \t");
    if (start == std::string_view::npos) {
        text = {};
        return {};
    }
    text.remove_prefix(start);
    const size_t end = text.find_first_of(" \t");
    const std::string_view word = (end == std::string_view::npos) ? text : text.substr(0, end);
    text.remove_prefix(word.size());
    return word;
}

bool ParseUnsignedInt64(std::string_view word, int64_t& out_value) {
    if (word.empty()) {
        return false;
    }
    uint64_t parsed = 0;
    const char* begin = word.data();
    const char* end = word.data() + word.size();
    const auto res = std::from_chars(begin, end, parsed);
    if (res.ec != std::errc{} || res.ptr != end ||
        parsed > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return false;
    }
    out_value = static_cast<int64_t>(parsed);
    return true;
}

std::string ToLowerAscii(std::string_view text) {
    std::string lower;
    lower.resize(text.size());
    std::transform(text.begin(), text.end(), lower.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return lower;
}

std::string_view TrimLineEnding(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
        line.remove_suffix(1);
    }
    return line;
}

}  // namespace

bool ParsePerceptorLogLineHeader(std::string_view line, PerceptorLogLineMeta& out_meta) {
    std::string_view cursor = line;
    const size_t comma = cursor.find_first_not_of("0123456789");
    if (comma == 0 || comma == std::string_view::npos || cursor[comma] != ',') {
        return false;
    }
    cursor.remove_prefix(comma + 1);

    const std::string_view time_word = TakeWhitespaceWord(cursor);
    const std::string_view process_word = TakeWhitespaceWord(cursor);
    const std::string_view location_word = TakeWhitespaceWord(cursor);
    if (process_word.empty()) {
        return false;
    }

    const size_t colon = location_word.rfind(':');
    if (colon == 0 || colon == std::string_view::npos) {
        return false;
    }

    int64_t ts_ms = 0;
    int64_t line_no = 0;
    if (!ParseUnsignedInt64(time_word, ts_ms) ||
        !ParseUnsignedInt64(location_word.substr(colon + 1), line_no)) {
        return false;
    }

    const size_t body_start = cursor.find_first_not_of(" \t");
    const std::string_view body =
        (body_start == std::string_view::npos) ? std::string_view{} : cursor.substr(body_start);

    out_meta.timestamp_ms = ts_ms;
    out_meta.process_id = std::string(process_word);
    out_meta.location = std::string(location_word);
    out_meta.body = std::string(body);
    return true;
}

std::string ClassifyPerceptorLogLineTag(std::string_view text) {
    const std::string lower = ToLowerAscii(text);

    if (lower.find("dispatching rockperceptormessagetype message") != std::string::npos) {
        return "DISPATCH";
    }
    if (lower.find("broadcasting message type") != std::string::npos) {
        return "RESPONSE";
    }
    if (lower.find("[fatal]") != std::string::npos ||
        lower.find("[critical]") != std::string::npos ||
        lower.find("[crit]") != std::string::npos ||
        lower.find("[f]") != std::string::npos) {
        return "FATAL";
    }
    if (lower.find("[err]") != std::string::npos ||
        lower.find("[error]") != std::string::npos ||
        lower.find("[e]") != std::string::npos) {
        return "ERROR";
    }
    if (lower.find("[warn]") != std::string::npos ||
        lower.find("[warning]") != std::string::npos ||
        lower.find("[w]") != std::string::npos) {
        return "WARN";
    }
    if (lower.find("[info]") != std::string::npos ||
        lower.find("[i]") != std::string::npos) {
        return "INFO";
    }
    if (lower.find("[debug]") != std::string::npos ||
        lower.find("[d]") != std::string::npos) {
        return "DEBUG";
    }
    if (lower.find("[trace]") != std::string::npos ||
        lower.find("[verbose]") != std::string::npos) {
        return "TRACE";
    }
    return "";
}

void PerceptorTextLogParser::ParseRecord(const DataRecord& input,
                                         std::vector<DataRecord>& out_records) {
    if (input.data_type != DataType::TextLog || !input.payload) {
        out_records.push_back(input);
        return;
    }

    const auto* src_payload = dynamic_cast<const TextLogPayload*>(input.payload.get());
    if (src_payload == nullptr) {
        out_records.push_back(input);
        return;
    }

    const std::string_view full_content(src_payload->content);
    if (full_content.empty()) {
        out_records.push_back(input);
        return;
    }

    // 按换行拆分为独立日志行（兼容单次 logger 回调写入多行缓冲的情况）
    size_t pos = 0;
    bool emitted_any = false;
    while (pos <= full_content.size()) {
        const size_t nl = full_content.find('\n', pos);
        const std::string_view raw_slice =
            (nl == std::string_view::npos) ? full_content.substr(pos)
                                           : full_content.substr(pos, nl - pos);
        const std::string_view line = TrimLineEnding(raw_slice);

        if (!line.empty()) {
            emitted_any = true;
            PerceptorLogLineMeta meta;
            const bool has_header = ParsePerceptorLogLineHeader(line, meta);

            auto dst_payload = std::make_shared<TextLogPayload>();
            dst_payload->content = std::string(line);
            dst_payload->fields = src_payload->fields;

            if (!src_payload->tag.empty()) {
                dst_payload->tag = src_payload->tag;
            } else {
                const std::string_view classify_target =
                    has_header ? std::string_view(meta.body) : line;
                dst_payload->tag = ClassifyPerceptorLogLineTag(classify_target);
            }

            if (has_header) {
                if (dst_payload->fields.find("pid") == dst_payload->fields.end() &&
                    !meta.process_id.empty()) {
                    dst_payload->fields["pid"] = meta.process_id;
                }
                if (dst_payload->fields.find("location") == dst_payload->fields.end() &&
                    !meta.location.empty()) {
                    dst_payload->fields["location"] = meta.location;
                }
            }

            DataRecord parsed = input;
            if (has_header && meta.timestamp_ms > 0 &&
                (prefer_header_timestamp_ || parsed.data_ts_ms <= 0)) {
                parsed.data_ts_ms = meta.timestamp_ms;
                if (parsed.arrival_ts_ms <= 0) {
                    parsed.arrival_ts_ms = meta.timestamp_ms;
                }
            }
            parsed.payload = std::move(dst_payload);

            std::vector<DataRecord> derived;
            for (const auto& deriver : derivers_) {
                deriver(parsed, has_header ? &meta : nullptr, derived);
            }

            out_records.push_back(std::move(parsed));
            for (auto& extra : derived) {
                out_records.push_back(std::move(extra));
            }
        }

        if (nl == std::string_view::npos) {
            break;
        }
        pos = nl + 1;
    }

    if (!emitted_any) {
        out_records.push_back(input);
    }
}

}  // namespace robot_replay
