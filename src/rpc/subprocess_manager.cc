#include "rpc/subprocess_manager.h"

#include <chrono>
#include <filesystem>
#include <thread>

#if !defined(_WIN32)
#include <cerrno>
#include <csignal>
#include <cstring>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif
#endif

namespace robot_replay::rpc {

SubprocessManager::~SubprocessManager() {
    Stop();
}

bool SubprocessManager::Start(const std::string& executable_path,
                              const std::vector<std::string>& args,
                              std::string& out_error) {
    Stop();

    if (executable_path.empty()) {
        out_error = "Algorithm server executable path is empty";
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::exists(executable_path, ec)) {
        out_error = "Algorithm server executable not found: " + executable_path;
        return false;
    }

#if defined(_WIN32)
    (void)args;
    out_error = "Managed subprocess launch is not implemented on Windows yet; use Attach mode";
    return false;
#else
    if (::access(executable_path.c_str(), X_OK) != 0) {
        out_error = "Algorithm server executable is not executable: " + executable_path;
        return false;
    }

    std::vector<std::string> argv_storage;
    argv_storage.reserve(args.size() + 1);
    argv_storage.push_back(executable_path);
    for (const auto& a : args) {
        argv_storage.push_back(a);
    }

    std::vector<char*> argv_ptrs;
    argv_ptrs.reserve(argv_storage.size() + 1);
    for (auto& s : argv_storage) {
        argv_ptrs.push_back(s.data());
    }
    argv_ptrs.push_back(nullptr);

    const pid_t parent_pid = ::getpid();
    const pid_t child = ::fork();
    if (child < 0) {
        out_error = std::string("fork() failed: ") + std::strerror(errno);
        return false;
    }

    if (child == 0) {
#if defined(__linux__)
        // 父进程意外退出时自动向子进程发送 SIGTERM，防止残留孤儿算法进程
        ::prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (::getppid() != parent_pid) {
            ::_exit(127);
        }
#else
        (void)parent_pid;
#endif
        ::execv(executable_path.c_str(), argv_ptrs.data());
        ::_exit(127);
    }

    pid_ = static_cast<int64_t>(child);
    return true;
#endif
}

void SubprocessManager::Stop(int64_t graceful_timeout_ms) {
#if !defined(_WIN32)
    if (pid_ <= 0) {
        return;
    }

    const pid_t child = static_cast<pid_t>(pid_);
    int status = 0;
    const pid_t already = ::waitpid(child, &status, WNOHANG);
    if (already == child || (already < 0 && errno == ECHILD)) {
        pid_ = -1;
        return;
    }

    ::kill(child, SIGTERM);
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(std::max<int64_t>(100, graceful_timeout_ms));

    while (std::chrono::steady_clock::now() < deadline) {
        const pid_t res = ::waitpid(child, &status, WNOHANG);
        if (res == child || (res < 0 && errno == ECHILD)) {
            pid_ = -1;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    // 超时后强杀并阻塞回收，杜绝僵尸进程
    ::kill(child, SIGKILL);
    ::waitpid(child, &status, 0);
    pid_ = -1;
#else
    (void)graceful_timeout_ms;
    pid_ = -1;
#endif
}

bool SubprocessManager::IsRunning() const {
#if !defined(_WIN32)
    if (pid_ <= 0) {
        return false;
    }
    int status = 0;
    const pid_t res = ::waitpid(static_cast<pid_t>(pid_), &status, WNOHANG);
    return res == 0;
#else
    return false;
#endif
}

}  // namespace robot_replay::rpc
