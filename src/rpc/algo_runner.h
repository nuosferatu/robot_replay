#ifndef ROBOT_REPLAY_RPC_ALGO_RUNNER_H_
#define ROBOT_REPLAY_RPC_ALGO_RUNNER_H_

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

#include <grpcpp/grpcpp.h>

#include "algo/algo_module.h"
#include "algo_service.grpc.pb.h"

namespace robot_replay::rpc {

inline constexpr int MAX_GRPC_MESSAGE_BYTES = 64 * 1024 * 1024;

// 通用算法独立进程宿主框架：
// 将任意纯 C++ 静态库（algo::IAlgoModule）包装为标准 gRPC AlgoService 服务端，
// 负责控制面会话管理、双向流读写串行化以及 UDS / TCP 监听与优雅退出。
class AlgoRunner {
public:
    explicit AlgoRunner(std::unique_ptr<algo::IAlgoModule> module);
    ~AlgoRunner();

    AlgoRunner(const AlgoRunner&) = delete;
    AlgoRunner& operator=(const AlgoRunner&) = delete;

    // 启动监听（支持 "unix:///tmp/xxx.sock" 与 "127.0.0.1:50051" 或 "127.0.0.1:0"）
    bool Start(const std::string& listen_address, std::string& out_error);

    // 阻塞等待服务退出
    void Wait();

    // 触发优雅关闭（可在信号处理线程或外部测试线程调用）
    void Shutdown();

    int BoundPort() const { return bound_port_; }
    const std::string& ListenAddress() const { return listen_address_; }

private:
    class ServiceImpl;

    void CleanupUnixSocketIfNeeded();

    std::unique_ptr<algo::IAlgoModule> module_;
    std::unique_ptr<ServiceImpl> service_;
    std::unique_ptr<grpc::Server> server_;
    std::string listen_address_;
    std::string unix_socket_path_;
    int bound_port_ = 0;
    std::atomic<bool> shutting_down_{false};
};

}  // namespace robot_replay::rpc

#endif  // ROBOT_REPLAY_RPC_ALGO_RUNNER_H_
