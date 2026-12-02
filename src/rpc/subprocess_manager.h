#ifndef ROBOT_REPLAY_RPC_SUBPROCESS_MANAGER_H_
#define ROBOT_REPLAY_RPC_SUBPROCESS_MANAGER_H_

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace robot_replay::rpc {

// 独立算法子进程启动选项（支持工作目录、环境变量注入、标准输出/错误流捕获与异常退出监听）
struct SubprocessOptions {
    std::string executable_path;
    std::vector<std::string> args;
    std::string working_directory;
    // 叠加到继承环境变量之上的自定义环境变量（如 LD_LIBRARY_PATH、RRPERC_TOF_CONFIG_PATH）
    std::map<std::string, std::string> env_vars;
    bool capture_output = true;
    // 子进程每输出一行 stdout / stderr 时回调（is_stderr=true 表示 stderr）
    std::function<void(bool is_stderr, const std::string& line)> on_output;
    // 子进程退出或崩溃时回调（正常退出时 term_signal==0；被信号杀死/段错误时 exit_code==-1 且 term_signal>0）
    std::function<void(int exit_code, int term_signal)> on_exit;
};

// 独立算法子进程托管适配器：
// 负责在 Managed 模式下启动算法进程、注入环境变量与 cwd、捕获 stdout/stderr、监测崩溃以及 Stop 时优雅回收。
class SubprocessManager {
public:
    SubprocessManager() = default;
    ~SubprocessManager();

    SubprocessManager(const SubprocessManager&) = delete;
    SubprocessManager& operator=(const SubprocessManager&) = delete;

    bool Start(const SubprocessOptions& options, std::string& out_error);

    // 便捷重载（保持旧版调用兼容）
    bool Start(const std::string& executable_path,
               const std::vector<std::string>& args,
               std::string& out_error);

    // 优雅停止子进程：先发送 SIGTERM 并等待 graceful_timeout_ms，超时则 SIGKILL 兜底回收
    void Stop(int64_t graceful_timeout_ms = 1500);

    bool IsRunning() const;
    int64_t Pid() const;
    bool HasExited() const;
    int ExitCode() const;
    int TermSignal() const;

    // 返回最近捕获的 stderr 摘要（便于连接失败或子进程崩溃时直接定位缺库/配置错误）
    std::string RecentStderrSummary(size_t max_lines = 8) const;

private:
    void ReadPipeLoop(int fd,
                      bool is_stderr,
                      std::function<void(bool, const std::string&)> on_output);
    void WatcherLoop(int64_t child_pid, std::function<void(int, int)> on_exit);

    mutable std::mutex state_mutex_;
    std::condition_variable exit_cv_;
    int64_t pid_ = -1;
    bool exited_ = true;
    int exit_code_ = 0;
    int term_signal_ = 0;
    std::atomic<bool> stopping_{false};

    mutable std::mutex stderr_mutex_;
    std::deque<std::string> recent_stderr_;

    std::thread stdout_thread_;
    std::thread stderr_thread_;
    std::thread watcher_thread_;
};

}  // namespace robot_replay::rpc

#endif  // ROBOT_REPLAY_RPC_SUBPROCESS_MANAGER_H_
