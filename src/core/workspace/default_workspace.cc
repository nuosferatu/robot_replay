#include "core/workspace/default_workspace.h"

namespace robot_replay {

void DefaultWorkspace::OnStart(SimulationContext& ctx) {
    // 默认工作区当前保持空实现，不执行额外的二次发布。
    // 后续接入算法、缓存同步或数据改写时，可在此按需订阅解析器原始输入并向快照中心二次发布，例如：
    //
    // ctx.Subscribe(DataType::Pose3D, "/input/localization/pose", [&ctx](const DataRecord& rec) {
    //     // 方式一：零拷贝直接复用原始不可变载荷，发布到自定义 Topic
    //     ctx.Publish(rec.data_type, "/sim/pose_passthrough", rec.data_ts_ms, rec.payload);
    //
    //     // 方式二：构造新载荷并发布（如将 3D 位姿投影为 2D 位姿，或接入外部算法输出）
    //     // if (const auto* pose3d = dynamic_cast<const Pose3DPayload*>(rec.payload.get())) { ... }
    // });
    (void)ctx;
}

void DefaultWorkspace::OnStop() {
    // 若在 OnStart 中初始化了算法实例或内部缓存，在此统一释放复位。
}

}  // namespace robot_replay
