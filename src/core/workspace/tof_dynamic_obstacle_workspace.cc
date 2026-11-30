#include "core/workspace/tof_dynamic_obstacle_workspace.h"

#include <array>

namespace robot_replay {

void TofDynamicObstacleWorkspace::OnStart(SimulationContext& ctx) {
    static constexpr std::array<const char*, MULTI_TOF_SENSOR_COUNT> SENSOR_TOPICS = {
        TOPIC_TOP,
        TOPIC_REAR,
        TOPIC_BOTTOM
    };

    // 订阅所有 MultiTofPoints 输入，按 tof_id (0=top, 1=rear, 2=bottom) 拆分发布为三个标准 PointCloud3D Topic
    ctx.SubscribeByType(DataType::MultiTofPoints, [&ctx](const DataRecord& rec) {
        const auto* multi_tof = dynamic_cast<const MultiTofPointsPayload*>(rec.payload.get());
        if (multi_tof == nullptr) {
            return;
        }

        for (size_t sensor_idx = 0; sensor_idx < MULTI_TOF_SENSOR_COUNT; ++sensor_idx) {
            const auto& sub_cloud = multi_tof->sub_clouds[sensor_idx];
            if (!sub_cloud.has_value()) {
                continue;
            }
            ctx.Publish(
                DataType::PointCloud3D,
                SENSOR_TOPICS[sensor_idx],
                rec.data_ts_ms,
                sub_cloud->ToPointCloudPayload(),
                rec.arrival_ts_ms
            );
        }
    });
}

}  // namespace robot_replay
