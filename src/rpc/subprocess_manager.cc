#include "rpc/subprocess_manager.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <sstream>
#include <utility>

#if !defined(_WIN32)
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif
extern char** environ;
#endif

namespace robot_replay::rpc {

namespace {

constexpr size_t MAX_RECENT_STDERR_LINES = 32;

#if !defined(_WIN32)
void SetCloseOnExec(int fd) {
    if (fd >= 0) {
        const int flags = ::fcntl(fd, F_GETFD);
        if (flags >= 0) {
            ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
        }
    }
}

std::vector<std::string> BuildMergedEnvironment(
    const std::map<std::string, std::string>& overrides) {
    std::map<std::string, std::string> merged;
    if (environ != nullptr) {
        for (char** env = environ; *env != nullptr; ++env) {
            const std::string entry(*env);
            const size_t eq = entry.find('=');
            if (eq != std::string::npos) {
                merged[entry.substr(0, eq)] = entry.substr(eq + 1);
            }
        }
    }
    for (const auto& [k, v] : overrides) {
        if (!k.empty()) {
            merged[k] = v;
        }
    }
    std::vector<std::string> result;
    result.reserve(merged.size());
    for (const auto& [k, v] : merged) {
        result.push_back(k + "=" + v);
    }
    return result;
}
#endif

}  // namespace

SubprocessManager::~SubprocessManager() {
    Stop();
}

bool SubprocessManager::Start(const std::string& executable_path,
                              const std::vector<std::string>& args,
                              std::string& out_error) {
    SubprocessOptions options;
    options.executable_path = executable_path;
    options.args = args;
    return Start(options, out_error);
}

bool SubprocessManager::Start(const SubprocessOptions& options, std::string& out_error) {
    Stop();

    if (options.executable_path.empty()) {
        out_error = "Algorithm server executable path is empty";
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::exists(options.executable_path, ec)) {
        out_error = "Algorithm server executable not found: " + options.executable_path;
        return false;
    }

    if (!options.working_directory.empty()) {
        if (!std::filesystem::exists(options.working_directory, ec) ||
            !std::filesystem::is_directory(options.working_directory, ec)) {
            out_error = "Algorithm working directory does not exist: " + options.working_directory;
            return false;
        }
    }

#if defined(_WIN32)
    out_error = "Managed subprocess launch is not implemented on Windows yet; use Attach mode";
    return false;
#else
    if (::access(options.executable_path.c_str(), X_OK) != 0) {
        out_error = "Algorithm server executable is not executable: " + options.executable_path;
        return false;
    }

    std::vector<std::string> argv_storage;
    argv_storage.reserve(options.args.size() + 1);
    argv_storage.push_back(options.executable_path);
    for (const auto& a : options.args) {
        argv_storage.push_back(a);
    }

    std::vector<char*> argv_ptrs;
    argv_ptrs.reserve(argv_storage.size() + 1);
    for (auto& s : argv_storage) {
        argv_ptrs.push_back(s.data());
    }
    argv_ptrs.push_back(nullptr);

    std::vector<std::string> env_storage = BuildMergedEnvironment(options.env_vars);
    std::vector<char*> env_ptrs;
    env_ptrs.reserve(env_storage.size() + 1);
    for (auto& s : env_storage) {
        env_ptrs.push_back(s.data());
    }
    env_ptrs.push_back(nullptr);

    int stdout_pipe[2] = {-1, -1};
    int stderr_pipe[2] = {-1, -1};
    if (options.capture_output) {
        if (::pipe(stdout_pipe) != 0) {
            out_error = std::string("pipe(stdout) failed: ") + std::strerror(errno);
            return false;
        }
        if (::pipe(stderr_pipe) != 0) {
            ::close(stdout_pipe[0]);
            ::close(stdout_pipe[1]);
            out_error = std::string("pipe(stderr) failed: ") + std::strerror(errno);
            return false;
        }
        SetCloseOnExec(stdout_pipe[0]);
        SetCloseOnExec(stderr_pipe[0]);
    }

    {
        std::lock_guard<std::mutex> lock(stderr_mutex_);
        recent_stderr_.clear();
    }

    const std::string cwd_copy = options.working_directory;
    const pid_t parent_pid = ::getpid();
    const pid_t child = ::fork();
    if (child < 0) {
        if (options.capture_output) {
            ::close(stdout_pipe[0]);
            ::close(stdout_pipe[1]);
            ::close(stderr_pipe[0]);
            ::close(stderr_pipe[1]);
        }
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
        if (options.capture_output) {
            ::dup2(stdout_pipe[1], STDOUT_FILENO);
            ::dup2(stderr_pipe[1], STDERR_FILENO);
            ::close(stdout_pipe[0]);
            ::close(stdout_pipe[1]);
            ::close(stderr_pipe[0]);
            ::close(stderr_pipe[1]);
        }
        if (!cwd_copy.empty()) {
            if (::chdir(cwd_copy.c_str()) != 0) {
                ::_exit(126);
            }
        }
        ::execve(options.executable_path.c_str(), argv_ptrs.data(), env_ptrs.data());
        ::_exit(127);
    }

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        pid_ = static_cast<int64_t>(child);
        exited_ = false;
        exit_code_ = 0;
        term_signal_ = 0;
        stopping_.store(false);
    }

    if (options.capture_output) {
        ::close(stdout_pipe[1]);
        ::close(stderr_pipe[1]);
        stdout_thread_ = std::thread(
            &SubprocessManager::ReadPipeLoop, this, stdout_pipe[0], false, options.on_output);
        stderr_thread_ = std::thread(
            &SubprocessManager::ReadPipeLoop, this, stderr_pipe[0], true, options.on_output);
    }

    watcher_thread_ = std::thread(
        &SubprocessManager::WatcherLoop, this, static_cast<int64_t>(child), options.on_exit);
    return true;
#endif
}

void SubprocessManager::Stop(int64_t graceful_timeout_ms) {
    stopping_.store(true);

#if !defined(_WIN32)
    int64_t child_pid = -1;
    bool already_exited = false;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        child_pid = pid_;
        already_exited = exited_;
    }

    if (child_pid > 0 && !already_exited) {
        ::kill(static_cast<pid_t>(child_pid), SIGTERM);

        std::unique_lock<std::mutex> lock(state_mutex_);
        const auto wait_ms = std::chrono::milliseconds(std::max<int64_t>(100, graceful_timeout_ms));
        if (!exit_cv_.wait_for(lock, wait_ms, [this]() { return exited_; })) {
            // 超时后强杀，确保杜绝僵死子进程
            ::kill(static_cast<pid_t>(child_pid), SIGKILL);
        }
    }
#else
    (void)graceful_timeout_ms;
#endif

    if (watcher_thread_.joinable()) {
        watcher_thread_.join();
    }
    if (stdout_thread_.joinable()) {
        stdout_thread_.join();
    }
    if (stderr_thread_.joinable()) {
        stderr_thread_.join();
    }

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        pid_ = -1;
        exited_ = true;
    }
}

bool SubprocessManager::IsRunning() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return pid_ > 0 && !exited_;
}

int64_t SubprocessManager::Pid() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return pid_;
}

bool SubprocessManager::HasExited() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return exited_;
}

int SubprocessManager::ExitCode() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return exit_code_;
}

int SubprocessManager::TermSignal() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return term_signal_;
}

std::string SubprocessManager::RecentStderrSummary(size_t max_lines) const {
    std::lock_guard<std::mutex> lock(stderr_mutex_);
    if (recent_stderr_.empty() || max_lines == 0) {
        return {};
    }
    const size_t start =
        (recent_stderr_.size() > max_lines) ? (recent_stderr_.size() - max_lines) : 0;
    std::ostringstream oss;
    for (size_t i = start; i < recent_stderr_.size(); ++i) {
        if (i > start) {
            oss << " | ";
        }
        oss << recent_stderr_[i];
    }
    return oss.str();
}

void SubprocessManager::ReadPipeLoop(
    int fd,
    bool is_stderr,
    std::function<void(bool, const std::string&)> on_output) {
#if !defined(_WIN32)
    char buf[4096];
    std::string pending;
    auto emit_line = [&](std::string line) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
            line.pop_back();
        }
        if (line.empty()) {
            return;
        }
        if (is_stderr) {
            std::lock_guard<std::mutex> lock(stderr_mutex_);
            if (recent_stderr_.size() >= MAX_RECENT_STDERR_LINES) {
                recent_stderr_.pop_front();
            }
            recent_stderr_.push_back(line);
        }
        if (on_output) {
            on_output(is_stderr, line);
        }
    };

    while (true) {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n > 0) {
            pending.append(buf, static_cast<size_t>(n));
            size_t pos = 0;
            while (true) {
                const size_t nl = pending.find('\n', pos);
                if (nl == std::string::npos) {
                    break;
                }
                emit_line(pending.substr(pos, nl - pos));
                pos = nl + 1;
            }
            if (pos > 0) {
                pending.erase(0, pos);
            }
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }

    if (!pending.empty()) {
        emit_line(std::move(pending));
    }
    ::close(fd);
#else
    (void)fd;
    (void)is_stderr;
    (void)on_output;
#endif
}

void SubprocessManager::WatcherLoop(int64_t child_pid, std::function<void(int, int)> on_exit) {
#if !defined(_WIN32)
    int status = 0;
    pid_t res = -1;
    do {
        res = ::waitpid(static_cast<pid_t>(child_pid), &status, 0);
    } while (res < 0 && errno == EINTR);

    int exit_code = -1;
    int term_sig = 0;
    if (res == static_cast<pid_t>(child_pid)) {
        if (WIFEXITED(status)) {
            exit_code = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            term_sig = WTERMSIG(status);
        }
    }

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        exited_ = true;
        exit_code_ = exit_code;
        term_signal_ = term_sig;
    }
    exit_cv_.notify_all();

    if (on_exit && !stopping_.load()) {
        on_exit(exit_code, term_sig);
    }
#else
    (void)child_pid;
    (void)on_exit;
#endif
}

}  // namespace robot_replay::rpc
