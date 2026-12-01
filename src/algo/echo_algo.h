#ifndef ROBOT_REPLAY_ALGO_ECHO_ALGO_H_
#define ROBOT_REPLAY_ALGO_ECHO_ALGO_H_

#include <mutex>
#include <string>

#include "algo/algo_module.h"

namespace robot_replay::algo {

// 最小测试静态库实现（Echo / Passthrough）：
// 不执行任何算法计算，仅将收到的消息加上输出前缀后原样回调转发出去，用于验证跨进程 gRPC 闭环。
class EchoAlgo : public IAlgoModule {
public:
    explicit EchoAlgo(std::string default_output_prefix = "/echo");

    AlgoCapabilities Capabilities() const override;

    bool Init(const AlgoInitConfig& config,
              OutputCallback on_output,
              std::string& out_error) override;

    void OnInput(const AlgoMessage& message) override;

    void Reset() override;

    void Shutdown() override;

    static std::string BuildPrefixedTopic(const std::string& prefix,
                                          const std::string& input_topic);

private:
    std::string default_output_prefix_;

    mutable std::mutex mutex_;
    std::string active_output_prefix_;
    OutputCallback on_output_;
    bool initialized_ = false;
};

}  // namespace robot_replay::algo

#endif  // ROBOT_REPLAY_ALGO_ECHO_ALGO_H_
