#include "core/workspace/default_workspace.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace robot_replay {

namespace {

// 演示工作区将 Pose 打包成完整 Path 时的单条路径滑动点数上限，
// 既保证每一帧 Path 都是独立完整的路径，也避免 20 分钟长日志（24000 帧）出现 O(N^2) 内存膨胀。
constexpr size_t MAX_DEMO_PATH_POINTS = 200;

}  // namespace

void DefaultWorkspace::OnStart(SimulationContext& ctx) {
    trajectory_points_.clear();

    // 1. 订阅原始 3D 位姿，打包为完整的单条 Path（含 3D 位置与 XYZ 朝向向量）发布到快照中心
    ctx.Subscribe(DataType::Pose3D, "/input/localization/pose", [this, &ctx](const DataRecord& rec) {
        const auto* pose3d = dynamic_cast<const Pose3DPayload*>(rec.payload.get());
        if (pose3d == nullptr) {
            return;
        }

        double dir_x = 1.0;
        double dir_y = 0.0;
        double dir_z = 0.0;
        pose3d->RotateVector(1.0, 0.0, 0.0, dir_x, dir_y, dir_z);

        PathPoint pt;
        pt.x = pose3d->x;
        pt.y = pose3d->y;
        pt.z = pose3d->z;
        pt.dir_x = dir_x;
        pt.dir_y = dir_y;
        pt.dir_z = dir_z;
        trajectory_points_.push_back(pt);
        if (trajectory_points_.size() > MAX_DEMO_PATH_POINTS) {
            trajectory_points_.erase(
                trajectory_points_.begin(),
                trajectory_points_.begin() +
                    static_cast<std::ptrdiff_t>(trajectory_points_.size() - MAX_DEMO_PATH_POINTS)
            );
        }

        auto payload = std::make_shared<PathPayload>();
        SinglePath single_path;
        single_path.points = trajectory_points_;
        payload->paths.push_back(std::move(single_path));
        ctx.Publish(DataType::Path, "/sim/path/trajectory", rec.data_ts_ms, std::move(payload));
    });

    // 2. 订阅解析器聚合的 MarkerArray，将同时间戳的混合图元按类型拆分发布到各自的 Topic
    ctx.Subscribe(DataType::MarkerArray, "/input/markers/all", [&ctx](const DataRecord& rec) {
        const auto* marker_array = dynamic_cast<const MarkerArrayPayload*>(rec.payload.get());
        if (marker_array == nullptr || marker_array->markers.empty()) {
            return;
        }

        std::map<std::string, std::vector<MarkerPrimitive>> grouped_by_type;
        for (const auto& primitive : marker_array->markers) {
            grouped_by_type[MarkerPrimitiveTypeName(primitive)].push_back(primitive);
        }

        for (auto& [type_name, items] : grouped_by_type) {
            auto payload = std::make_shared<MarkerArrayPayload>();
            payload->markers = std::move(items);
            ctx.Publish(
                DataType::MarkerArray,
                "/sim/markers/" + type_name,
                rec.data_ts_ms,
                std::move(payload)
            );
        }
    });
}

void DefaultWorkspace::OnStop() {
    trajectory_points_.clear();
}

}  // namespace robot_replay
