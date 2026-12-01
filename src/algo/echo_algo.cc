#include "algo/echo_algo.h"

#include <utility>

namespace robot_replay::algo {

namespace {

std::string NormalizePrefix(std::string prefix) {
    while (!prefix.empty() && prefix.back() == '/') {
        prefix.pop_back();
    }
    if (!prefix.empty() && prefix.front() != '/') {
        prefix.insert(prefix.begin(), '/');
    }
    return prefix;
}

}  // namespace

EchoAlgo::EchoAlgo(std::string default_output_prefix)
    : default_output_prefix_(NormalizePrefix(std::move(default_output_prefix))) {}

AlgoCapabilities EchoAlgo::Capabilities() const {
    AlgoCapabilities caps;
    caps.name = "echo_algo";
    caps.version = "0.1.0";
    caps.default_output_prefix = default_output_prefix_.empty() ? "/echo" : default_output_prefix_;
    caps.subscriptions.push_back(SubscriptionSpec{DataType::Unknown, "*"});
    return caps;
}

bool EchoAlgo::Init(const AlgoInitConfig& config,
                    OutputCallback on_output,
                    std::string& out_error) {
    if (!on_output) {
        out_error = "Output callback must not be null";
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const std::string requested = NormalizePrefix(config.output_prefix);
    active_output_prefix_ =
        requested.empty() ? (default_output_prefix_.empty() ? "/echo" : default_output_prefix_)
                          : requested;
    on_output_ = std::move(on_output);
    initialized_ = true;
    return true;
}

void EchoAlgo::OnInput(const AlgoMessage& message) {
    OutputCallback cb;
    std::string prefix;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!initialized_ || !on_output_) {
            return;
        }
        cb = on_output_;
        prefix = active_output_prefix_;
    }

    // 透传测试：保持原始载荷与 data_ts_ms 不变，仅重写 topic 前缀避免与 /input/... 冲突
    AlgoMessage echoed = message;
    echoed.topic = BuildPrefixedTopic(prefix, message.topic);
    cb(std::move(echoed));
}

void EchoAlgo::Reset() {
    // Echo 测试算法无内部状态
}

void EchoAlgo::Shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    initialized_ = false;
    on_output_ = nullptr;
}

std::string EchoAlgo::BuildPrefixedTopic(const std::string& prefix,
                                         const std::string& input_topic) {
    const std::string norm_prefix = NormalizePrefix(prefix);
    if (norm_prefix.empty()) {
        return input_topic;
    }
    if (input_topic.empty()) {
        return norm_prefix;
    }
    if (input_topic.rfind(norm_prefix + "/", 0) == 0 || input_topic == norm_prefix) {
        return input_topic;
    }
    if (input_topic.front() == '/') {
        return norm_prefix + input_topic;
    }
    return norm_prefix + "/" + input_topic;
}

}  // namespace robot_replay::algo
