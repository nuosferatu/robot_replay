#ifndef ROBOT_REPLAY_RPC_ALGO_MESSAGE_CODEC_H_
#define ROBOT_REPLAY_RPC_ALGO_MESSAGE_CODEC_H_

#include "algo/algo_module.h"
#include "algo_service.pb.h"

namespace robot_replay::rpc {

// 算法侧纯 C++ 消息结构（algo::AlgoMessage）与 Protobuf（DataEnvelope）双向编解码适配层
DataType ToProtoDataType(algo::DataType type);
algo::DataType FromProtoDataType(DataType type);

bool EncodeAlgoMessage(const algo::AlgoMessage& message,
                       const std::string& session_id,
                       uint64_t seq,
                       DataEnvelope& out_envelope);

bool DecodeAlgoMessage(const DataEnvelope& envelope, algo::AlgoMessage& out_message);

}  // namespace robot_replay::rpc

#endif  // ROBOT_REPLAY_RPC_ALGO_MESSAGE_CODEC_H_
