#ifndef ROBOT_REPLAY_CORE_SELECTION_SELECTION_TYPES_H_
#define ROBOT_REPLAY_CORE_SELECTION_SELECTION_TYPES_H_

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/data_types.h"
#include "core/state/renderer_config.h"

namespace robot_replay {

// 选区粒度枚举：对象级（完整消息级别） / 元素级（细粒度图元：点、箭头、射线、机身等）
enum class SelectionGranularity { Object, Element };

// 框选包含规则：相交即选中 / 完全包含才选中
enum class SelectionContainment { Intersect, Contain };

// 框选穿透规则：穿透全选 / 仅选当前视角可见面（不穿透遮挡）
enum class SelectionOcclusion { PassThrough, VisibleOnly };

// 选中高亮渲染策略（可扩展：默认外围轮廓描边，预留半透明混合色与 3D 包围盒）
enum class SelectionHighlightStyle { Outline, TranslucentTint, BoundingBox };

// 可拾取实体/图元类别（涵盖当前全部对象与元素，并预留未来栅格/渲染模型）
enum class PickableEntityKind {
    // 当前对象级（完整消息级）
    PointCloudObject,
    MultiTofPointsObject,
    MultiLaserObject,
    Pose2DObject,
    Pose3DObject,
    GyroOdoObject,
    PathObject,
    MarkerArrayObject,
    // 当前元素级（细粒度图元级）
    Point,
    Arrow,
    Ray,
    RobotCircle,
    RobotCylinder,
    PathPoint,
    PathSegment,
    // MarkerArray 元素级（15 种 2D/3D 独立图元）
    MarkerRect2D,
    MarkerCircle2D,
    MarkerLine2D,
    MarkerArrow2D,
    MarkerText2D,
    MarkerTriangle2D,
    MarkerPolygon2D,
    MarkerSphere3D,
    MarkerCube3D,
    MarkerCone3D,
    MarkerCylinder3D,
    MarkerLine3D,
    MarkerArrow3D,
    MarkerText3D,
    MarkerPolygon3D,
    // 未来数据类型预留扩展
    LineSegment,
    TriangleMesh,
    PolygonFace,
    OccupancyGridObject,
    OccupancyCell,
    RenderModelObject
};

inline std::string SelectionGranularityToString(SelectionGranularity value) {
    switch (value) {
        case SelectionGranularity::Object:
            return "object";
        case SelectionGranularity::Element:
            return "element";
    }
    return "element";
}

inline bool TryParseSelectionGranularity(const std::string& text,
                                         SelectionGranularity& out_value) {
    if (text == "object") {
        out_value = SelectionGranularity::Object;
        return true;
    }
    if (text == "element") {
        out_value = SelectionGranularity::Element;
        return true;
    }
    return false;
}

inline std::string SelectionContainmentToString(SelectionContainment value) {
    switch (value) {
        case SelectionContainment::Intersect:
            return "intersect";
        case SelectionContainment::Contain:
            return "contain";
    }
    return "intersect";
}

inline bool TryParseSelectionContainment(const std::string& text,
                                         SelectionContainment& out_value) {
    if (text == "intersect") {
        out_value = SelectionContainment::Intersect;
        return true;
    }
    if (text == "contain") {
        out_value = SelectionContainment::Contain;
        return true;
    }
    return false;
}

inline std::string SelectionOcclusionToString(SelectionOcclusion value) {
    switch (value) {
        case SelectionOcclusion::PassThrough:
            return "pass_through";
        case SelectionOcclusion::VisibleOnly:
            return "visible_only";
    }
    return "pass_through";
}

inline bool TryParseSelectionOcclusion(const std::string& text,
                                       SelectionOcclusion& out_value) {
    if (text == "pass_through") {
        out_value = SelectionOcclusion::PassThrough;
        return true;
    }
    if (text == "visible_only") {
        out_value = SelectionOcclusion::VisibleOnly;
        return true;
    }
    return false;
}

inline std::string SelectionHighlightStyleToString(SelectionHighlightStyle value) {
    switch (value) {
        case SelectionHighlightStyle::Outline:
            return "outline";
        case SelectionHighlightStyle::TranslucentTint:
            return "translucent_tint";
        case SelectionHighlightStyle::BoundingBox:
            return "bounding_box";
    }
    return "outline";
}

inline bool TryParseSelectionHighlightStyle(const std::string& text,
                                            SelectionHighlightStyle& out_value) {
    if (text == "outline") {
        out_value = SelectionHighlightStyle::Outline;
        return true;
    }
    if (text == "translucent_tint") {
        out_value = SelectionHighlightStyle::TranslucentTint;
        return true;
    }
    if (text == "bounding_box") {
        out_value = SelectionHighlightStyle::BoundingBox;
        return true;
    }
    return false;
}

inline std::string PickableEntityKindToString(PickableEntityKind kind) {
    switch (kind) {
        case PickableEntityKind::PointCloudObject:
            return "point_cloud";
        case PickableEntityKind::MultiTofPointsObject:
            return "multi_tof_points";
        case PickableEntityKind::MultiLaserObject:
            return "multi_laser";
        case PickableEntityKind::Pose2DObject:
            return "pose_2d";
        case PickableEntityKind::Pose3DObject:
            return "pose_3d";
        case PickableEntityKind::GyroOdoObject:
            return "gyro_odo";
        case PickableEntityKind::PathObject:
            return "path";
        case PickableEntityKind::MarkerArrayObject:
            return "marker_array";
        case PickableEntityKind::Point:
            return "point";
        case PickableEntityKind::Arrow:
            return "arrow";
        case PickableEntityKind::Ray:
            return "ray";
        case PickableEntityKind::RobotCircle:
            return "robot_circle";
        case PickableEntityKind::RobotCylinder:
            return "robot_cylinder";
        case PickableEntityKind::PathPoint:
            return "path_point";
        case PickableEntityKind::PathSegment:
            return "path_segment";
        case PickableEntityKind::MarkerRect2D:
            return "rect_2d";
        case PickableEntityKind::MarkerCircle2D:
            return "circle_2d";
        case PickableEntityKind::MarkerLine2D:
            return "line_2d";
        case PickableEntityKind::MarkerArrow2D:
            return "arrow_2d";
        case PickableEntityKind::MarkerText2D:
            return "text_2d";
        case PickableEntityKind::MarkerTriangle2D:
            return "triangle_2d";
        case PickableEntityKind::MarkerPolygon2D:
            return "polygon_2d";
        case PickableEntityKind::MarkerSphere3D:
            return "sphere_3d";
        case PickableEntityKind::MarkerCube3D:
            return "cube_3d";
        case PickableEntityKind::MarkerCone3D:
            return "cone_3d";
        case PickableEntityKind::MarkerCylinder3D:
            return "cylinder_3d";
        case PickableEntityKind::MarkerLine3D:
            return "line_3d";
        case PickableEntityKind::MarkerArrow3D:
            return "arrow_3d";
        case PickableEntityKind::MarkerText3D:
            return "text_3d";
        case PickableEntityKind::MarkerPolygon3D:
            return "polygon_3d";
        case PickableEntityKind::LineSegment:
            return "line_segment";
        case PickableEntityKind::TriangleMesh:
            return "triangle_mesh";
        case PickableEntityKind::PolygonFace:
            return "polygon_face";
        case PickableEntityKind::OccupancyGridObject:
            return "occupancy_grid";
        case PickableEntityKind::OccupancyCell:
            return "occupancy_cell";
        case PickableEntityKind::RenderModelObject:
            return "render_model";
    }
    return "unknown";
}

inline std::string PickableEntityKindDisplayName(PickableEntityKind kind) {
    switch (kind) {
        case PickableEntityKind::PointCloudObject:
            return "Point Cloud";
        case PickableEntityKind::MultiTofPointsObject:
            return "Multi ToF Points";
        case PickableEntityKind::MultiLaserObject:
            return "Multi Laser";
        case PickableEntityKind::Pose2DObject:
            return "Pose 2D";
        case PickableEntityKind::Pose3DObject:
            return "Pose 3D";
        case PickableEntityKind::GyroOdoObject:
            return "GyroOdo";
        case PickableEntityKind::PathObject:
            return "Path";
        case PickableEntityKind::MarkerArrayObject:
            return "Marker Array";
        case PickableEntityKind::Point:
            return "Point";
        case PickableEntityKind::Arrow:
            return "Arrow";
        case PickableEntityKind::Ray:
            return "Ray";
        case PickableEntityKind::RobotCircle:
            return "Robot Circle";
        case PickableEntityKind::RobotCylinder:
            return "Robot Cylinder";
        case PickableEntityKind::PathPoint:
            return "Path Point";
        case PickableEntityKind::PathSegment:
            return "Path Segment";
        case PickableEntityKind::MarkerRect2D:
            return "Rect 2D";
        case PickableEntityKind::MarkerCircle2D:
            return "Circle 2D";
        case PickableEntityKind::MarkerLine2D:
            return "Line 2D";
        case PickableEntityKind::MarkerArrow2D:
            return "Arrow 2D";
        case PickableEntityKind::MarkerText2D:
            return "Text 2D";
        case PickableEntityKind::MarkerTriangle2D:
            return "Triangle 2D";
        case PickableEntityKind::MarkerPolygon2D:
            return "Polygon 2D";
        case PickableEntityKind::MarkerSphere3D:
            return "Sphere 3D";
        case PickableEntityKind::MarkerCube3D:
            return "Cube 3D";
        case PickableEntityKind::MarkerCone3D:
            return "Cone 3D";
        case PickableEntityKind::MarkerCylinder3D:
            return "Cylinder 3D";
        case PickableEntityKind::MarkerLine3D:
            return "Line 3D";
        case PickableEntityKind::MarkerArrow3D:
            return "Arrow 3D";
        case PickableEntityKind::MarkerText3D:
            return "Text 3D";
        case PickableEntityKind::MarkerPolygon3D:
            return "Polygon 3D";
        case PickableEntityKind::LineSegment:
            return "Line Segment";
        case PickableEntityKind::TriangleMesh:
            return "Triangle Mesh";
        case PickableEntityKind::PolygonFace:
            return "Polygon Face";
        case PickableEntityKind::OccupancyGridObject:
            return "Occupancy Grid";
        case PickableEntityKind::OccupancyCell:
            return "Occupancy Cell";
        case PickableEntityKind::RenderModelObject:
            return "Render Model";
    }
    return "Unknown";
}

// 轻量 3D 向量与包围盒（纯 C++，供核心拾取层与渲染高亮层共享）
struct PickVec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct PickAabb3f {
    PickVec3f min_pt{0.0f, 0.0f, 0.0f};
    PickVec3f max_pt{0.0f, 0.0f, 0.0f};
    bool valid = false;

    void Expand(const PickVec3f& p) {
        if (!valid) {
            min_pt = p;
            max_pt = p;
            valid = true;
            return;
        }
        min_pt.x = std::min(min_pt.x, p.x);
        min_pt.y = std::min(min_pt.y, p.y);
        min_pt.z = std::min(min_pt.z, p.z);
        max_pt.x = std::max(max_pt.x, p.x);
        max_pt.y = std::max(max_pt.y, p.y);
        max_pt.z = std::max(max_pt.z, p.z);
    }

    void Expand(const PickAabb3f& other) {
        if (!other.valid) {
            return;
        }
        Expand(other.min_pt);
        Expand(other.max_pt);
    }

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("valid", valid);
        JsonValue mn = JsonValue::MakeObject();
        mn.SetField("x", static_cast<double>(min_pt.x));
        mn.SetField("y", static_cast<double>(min_pt.y));
        mn.SetField("z", static_cast<double>(min_pt.z));
        JsonValue mx = JsonValue::MakeObject();
        mx.SetField("x", static_cast<double>(max_pt.x));
        mx.SetField("y", static_cast<double>(max_pt.y));
        mx.SetField("z", static_cast<double>(max_pt.z));
        root.SetField("min", std::move(mn));
        root.SetField("max", std::move(mx));
        return root;
    }
};

// 基础几何图元（用于方案 A 统一视锥裁剪、遮挡测试与冻结残影高亮渲染）
struct PickablePointPrimitive {
    PickVec3f pos;
    float intensity = 0.0f;
    float point_size = 3.0f;
    int64_t source_index = -1;
    // 软光栅 VisibleOnly 深度宽容偏置（米）：例如路径航点位于管段中心轴，需扣除管段半径避免被自身折线段误遮挡
    float depth_bias_m = 0.0f;
};

struct PickableLinePrimitive {
    PickVec3f a;
    PickVec3f b;
};

struct PickableTrianglePrimitive {
    PickVec3f a;
    PickVec3f b;
    PickVec3f c;
};

// 冻结的世界空间几何快照：即使继续播放回放，高亮描边残影仍留在原 3D 位置并随视角自由旋转
struct HighlightGeometry {
    PickAabb3f bounds;
    std::vector<PickablePointPrimitive> points;
    std::vector<PickableLinePrimitive> lines;
    std::vector<PickableTrianglePrimitive> triangles;

    bool Empty() const {
        return points.empty() && lines.empty() && triangles.empty();
    }
};

// 可追溯的拾取对象/元素唯一溯源标识
struct PickableId {
    uint64_t pick_id = 0;           // 单次拾取场景内的唯一数值 ID
    std::string key;                // 稳定可读唯一键（如 renderer_3|/lidar|point:42）
    std::string renderer_id;        // 来源渲染器 ID
    std::string renderer_name;      // 来源渲染器显示名称
    RendererKind renderer_kind = RendererKind::PointCloud;
    DataType data_type = DataType::Unknown;
    std::string topic;              // 来源数据 Topic
    int64_t data_ts_ms = 0;         // 来源消息自身时间戳（毫秒）
    int64_t snapshot_ts_ms = 0;     // 选中时刻的世界快照时间戳（毫秒）
    std::string coord_frame = "map";
    SelectionGranularity level = SelectionGranularity::Element;
    PickableEntityKind entity_kind = PickableEntityKind::Point;
    int64_t element_index = -1;     // 元素级索引（例如点云中的原始点索引；非索引图元为 -1）
    std::string part_name;          // 部件标识（如 cloud / arrow / ray / robot_circle / robot_cylinder / point）

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("pick_id", static_cast<int64_t>(pick_id));
        root.SetField("key", key);
        root.SetField("renderer_id", renderer_id);
        root.SetField("renderer_name", renderer_name);
        root.SetField("renderer_kind", RendererKindToString(renderer_kind));
        root.SetField("data_type", DataTypeToString(data_type));
        root.SetField("topic", topic);
        root.SetField("data_ts_ms", data_ts_ms);
        root.SetField("snapshot_ts_ms", snapshot_ts_ms);
        root.SetField("coord_frame", coord_frame);
        root.SetField("level", SelectionGranularityToString(level));
        root.SetField("entity_kind", PickableEntityKindToString(entity_kind));
        root.SetField("element_index", element_index);
        root.SetField("part_name", part_name);
        return root;
    }
};

// Selection 窗口中只读卡片的一行键值属性
struct SelectedProperty {
    std::string label;
    std::string value;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("label", label);
        root.SetField("value", value);
        return root;
    }
};

// 选中的单个对象或元素（含完整溯源信息、只读展示字段、结构化 AI 数据与冻结高亮几何）
struct SelectedItem {
    PickableId id;
    std::string display_title;
    std::string badge_text;
    bool expanded = false;
    std::vector<SelectedProperty> properties;
    JsonValue details = JsonValue::MakeObject();
    HighlightGeometry geometry;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("id", id.ToJson());
        root.SetField("key", id.key);
        root.SetField("display_title", display_title);
        root.SetField("badge_text", badge_text);
        root.SetField("expanded", expanded);
        root.SetField("bounds", geometry.bounds.ToJson());
        root.SetField("details", details);

        JsonValue props = JsonValue::MakeArray();
        for (const auto& p : properties) {
            props.PushBack(p.ToJson());
        }
        root.SetField("properties", std::move(props));
        return root;
    }
};

// 选择工具配置项（可在 Selection 窗口或 AI 命令中修改）
struct SelectionOptions {
    SelectionGranularity granularity = SelectionGranularity::Element;
    SelectionContainment containment = SelectionContainment::Intersect;
    SelectionOcclusion occlusion = SelectionOcclusion::PassThrough;
    SelectionHighlightStyle highlight_style = SelectionHighlightStyle::Outline;

    JsonValue ToJson() const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("granularity", SelectionGranularityToString(granularity));
        root.SetField("containment", SelectionContainmentToString(containment));
        root.SetField("occlusion", SelectionOcclusionToString(occlusion));
        root.SetField("highlight_style", SelectionHighlightStyleToString(highlight_style));
        return root;
    }
};

// 渲染线程消费的冻结高亮快照（与当前回放帧解耦，保证播放继续时残影固定在 3D 世界空间）
struct SelectionHighlightSnapshot {
    uint64_t revision = 0;
    SelectionHighlightStyle highlight_style = SelectionHighlightStyle::Outline;
    std::vector<PickablePointPrimitive> points;
    std::vector<PickableLinePrimitive> lines;
    std::vector<PickableTrianglePrimitive> triangles;
    std::vector<PickAabb3f> item_bounds;

    bool Empty() const {
        return points.empty() && lines.empty() && triangles.empty() && item_bounds.empty();
    }
};

// 全局选择状态：保存工具开关、选择规则、已选条目的冻结信息与高亮几何
struct SelectionState {
    bool tool_active = false;
    SelectionOptions options;
    std::vector<SelectedItem> items;
    // 若元素级一次框选命中海量点，UI 卡片列表按上限截断但 3D 高亮仍保留全部命中点
    size_t total_matched_count = 0;
    int64_t captured_snapshot_ts_ms = 0;
    uint64_t revision = 0;
    SelectionHighlightSnapshot highlight_snapshot;

    bool HasSelection() const {
        return total_matched_count > 0 || !items.empty() || !highlight_snapshot.Empty();
    }

    void ClearSelection() {
        items.clear();
        total_matched_count = 0;
        captured_snapshot_ts_ms = 0;
        highlight_snapshot = SelectionHighlightSnapshot{};
        ++revision;
        highlight_snapshot.revision = revision;
        highlight_snapshot.highlight_style = options.highlight_style;
    }

    JsonValue ToJson(bool include_items = true) const {
        JsonValue root = JsonValue::MakeObject();
        root.SetField("tool_active", tool_active);
        root.SetField("options", options.ToJson());
        root.SetField("has_selection", HasSelection());
        root.SetField("item_count", static_cast<int64_t>(items.size()));
        root.SetField("total_matched_count", static_cast<int64_t>(total_matched_count));
        root.SetField("captured_snapshot_ts_ms", captured_snapshot_ts_ms);
        root.SetField("revision", static_cast<int64_t>(revision));
        if (include_items) {
            JsonValue arr = JsonValue::MakeArray();
            for (const auto& item : items) {
                arr.PushBack(item.ToJson());
            }
            root.SetField("items", std::move(arr));
        }
        return root;
    }
};

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_SELECTION_SELECTION_TYPES_H_
