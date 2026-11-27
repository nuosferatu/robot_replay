#include "core/api/probe_registry.h"

namespace robot_replay {

ProbeResult ProbeResult::Success(JsonValue payload) {
    ProbeResult result;
    result.ok = true;
    result.data = std::move(payload);
    return result;
}

ProbeResult ProbeResult::Failure(std::string message) {
    ProbeResult result;
    result.ok = false;
    result.error_message = std::move(message);
    return result;
}

JsonValue ProbeResult::ToJson() const {
    JsonValue root = JsonValue::MakeObject();
    root.SetField("ok", ok);
    if (!ok) {
        root.SetField("error", error_message);
    }
    root.SetField("data", data);
    return root;
}

JsonValue ProbeDescriptor::ToJson() const {
    JsonValue root = JsonValue::MakeObject();
    root.SetField("name", name);
    root.SetField("description", description);
    return root;
}

bool ProbeRegistry::RegisterProbe(ProbeDescriptor descriptor, ProbeHandler handler) {
    if (descriptor.name.empty() || !handler) {
        return false;
    }

    const std::string key = descriptor.name;
    auto [it, inserted] = probes_.emplace(
        key,
        Entry{std::move(descriptor), std::move(handler)}
    );
    return inserted;
}

bool ProbeRegistry::HasProbe(const std::string& name) const {
    return probes_.find(name) != probes_.end();
}

ProbeResult ProbeRegistry::Query(const std::string& name, const JsonValue& query) const {
    const auto it = probes_.find(name);
    if (it == probes_.end()) {
        return ProbeResult::Failure("Unknown probe: " + name);
    }

    return it->second.handler(query);
}

std::vector<ProbeDescriptor> ProbeRegistry::ListProbes() const {
    std::vector<ProbeDescriptor> list;
    list.reserve(probes_.size());

    for (const auto& [name, entry] : probes_) {
        list.push_back(entry.descriptor);
    }

    return list;
}

JsonValue ProbeRegistry::DescribeAllAsJson() const {
    JsonValue list = JsonValue::MakeArray();

    for (const auto& [name, entry] : probes_) {
        list.PushBack(entry.descriptor.ToJson());
    }

    return list;
}

}  // namespace robot_replay
