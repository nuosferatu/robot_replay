#ifndef ROBOT_REPLAY_RPC_SUBPROCESS_MANAGER_H_
#define ROBOT_REPLAY_RPC_SUBPROCESS_MANAGER_H_

#include <cstdint>
#include <string>
#include <vector>

namespace robot_replay::rpc {

// 独立算法子进程托管适配器：
// 负责在 Managed 模式下启动算法进程、传递命令行参数、防孤儿进程以及 Stop 时优雅回收。
class SubprocessManager {
public:
    SubprocessManager() = default;
    ~SubprocessManager();

    SubprocessManager(const SubprocessManager&) = delete;
    SubprocessManager& operator=(const SubprocessManager&) = delete;

    bool Start(const std::string& executable_path,
               const std::vector<std::string>& args,
               std::string& out_error);

    // 优雅停止子进程：先发送 SIGTERM 并等待 graceful_timeout_ms，超时则 SIGKILL 兜底回收
    void Stop(int64_t graceful_timeout_ms = 1500);

    bool IsRunning() const;
    int64_t Pid() const { return pid_; }

private:
    int64_t pid_ = -1;
};

}  // namespace robot_replay::rpc

#endif  // ROBOT_REPLAY_RPC_SUBPROCESS_MANAGER_H_
