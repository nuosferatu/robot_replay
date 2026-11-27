#ifndef ROBOT_REPLAY_CORE_API_PROBE_REGISTRY_H_
#define ROBOT_REPLAY_CORE_API_PROBE_REGISTRY_H_

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/api/json_value.h"

namespace robot_replay {

struct ProbeResult {
    bool ok = false;
    std::string error_message;
    JsonValue data = JsonValue::MakeObject();

    static ProbeResult Success(JsonValue payload);
    static ProbeResult Failure(std::string message);

    JsonValue ToJson() const;
};

struct ProbeDescriptor {
    std::string name;
    std::string description;

    JsonValue ToJson() const;
};

using ProbeHandler = std::function<ProbeResult(const JsonValue& query)>;

// 只读结构化可观测接口，供界面诊断面板、单元测试以及未来 AI / MCP 工具直接读取
// 应用状态与内部数据，无需截图识别或耦合底层模块内部细节。
class ProbeRegistry {
public:
    bool RegisterProbe(ProbeDescriptor descriptor, ProbeHandler handler);
    bool HasProbe(const std::string& name) const;

    ProbeResult Query(const std::string& name,
                      const JsonValue& query = JsonValue::MakeObject()) const;

    std::vector<ProbeDescriptor> ListProbes() const;
    JsonValue DescribeAllAsJson() const;

private:
    struct Entry {
        ProbeDescriptor descriptor;
        ProbeHandler handler;
    };

    std::map<std::string, Entry> probes_;
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_API_PROBE_REGISTRY_H_
