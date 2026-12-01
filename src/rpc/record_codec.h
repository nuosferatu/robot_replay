#ifndef ROBOT_REPLAY_RPC_RECORD_CODEC_H_
#define ROBOT_REPLAY_RPC_RECORD_CODEC_H_

#include <cstdint>
#include <string>

#include "algo_service.pb.h"
#include "core/model/data_types.h"

namespace robot_replay::rpc {

// 回放侧核心记录（robot_replay::DataRecord）与 Protobuf（DataEnvelope）双向编解码适配层
DataType ToProtoDataType(robot_replay::DataType type);
robot_replay::DataType FromProtoDataTypeToCore(DataType type);

// 判断该核心数据类型当前是否支持通过 gRPC 协议传输
bool IsSupportedRpcDataType(robot_replay::DataType type);

bool EncodeDataRecord(const robot_replay::DataRecord& record,
                      const std::string& session_id,
                      uint64_t seq,
                      DataEnvelope& out_envelope);

bool DecodeDataRecord(const DataEnvelope& envelope, robot_replay::DataRecord& out_record);

}  // namespace robot_replay::rpc

#endif  // ROBOT_REPLAY_RPC_RECORD_CODEC_H_
