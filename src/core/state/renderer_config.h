#ifndef ROBOT_REPLAY_CORE_STATE_RENDERER_CONFIG_H_
#define ROBOT_REPLAY_CORE_STATE_RENDERER_CONFIG_H_

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/api/json_value.h"
#include "core/model/data_types.h"

namespace robot_replay {

// 左侧边栏统一图层渲染器种类枚举（2D/3D 位姿独立，支持 MultiTofPoints、MultiLaser、Path、MarkerArray、OccupancyMap3D、Details、Images）
enum class RendererKind {
    Grid,
    Axes,
    PointCloud,
    MultiTofPoints,
    MultiLaser,
    Pose2D,
    Pose3D,
    Path,
    MarkerArray,
    OccupancyMap3D,
    StaticStl,
    LogView,
    Details,
    Images
};

inline std::string RendererKindToString(RendererKind kind) {
    switch (kind) {
        case RendererKind::Grid:
            return "grid";
        case RendererKind::Axes:
            return "axes";
        case RendererKind::PointCloud:
            return "point_cloud";
        case RendererKind::MultiTofPoints:
            return "multi_tof_points";
        case RendererKind::MultiLaser:
            return "multi_laser";
        case RendererKind::Pose2D:
            return "pose_2d";
        case RendererKind::Pose3D:
            return "pose_3d";
        case RendererKind::Path:
            return "path";
        case RendererKind::MarkerArray:
            return "marker_array";
        case RendererKind::OccupancyMap3D:
            return "occupancy_map_3d";
        case RendererKind::StaticStl:
            return "static_stl";
        case RendererKind::LogView:
            return "log_view";
        case RendererKind::Details:
            return "details";
        case RendererKind::Images:
            return "images";
    }
    return "point_cloud";
}

inline bool TryParseRendererKind(const std::string& text, RendererKind& out_kind) {
    if (text == "grid") {
        out_kind = RendererKind::Grid;
        return true;
    }
    if (text == "axes") {
        out_kind = RendererKind::Axes;
        return true;
    }
    if (text == "point_cloud") {
        out_kind = RendererKind::PointCloud;
        return true;
    }
    if (text == "multi_tof_points") {
        out_kind = RendererKind::MultiTofPoints;
        return true;
    }
    if (text == "multi_laser") {
        out_kind = RendererKind::MultiLaser;
        return true;
    }
    if (text == "pose_2d") {
        out_kind = RendererKind::Pose2D;
        return true;
    }
    if (text == "pose_3d" || text == "pose") {
        // 兼容旧版 layout.json 中的 "pose" 字段，自动映射至 Pose3D
        out_kind = RendererKind::Pose3D;
        return true;
    }
    if (text == "path") {
        out_kind = RendererKind::Path;
        return true;
    }
    if (text == "marker_array") {
        out_kind = RendererKind::MarkerArray;
        return true;
    }
    if (text == "occupancy_map_3d") {
        out_kind = RendererKind::OccupancyMap3D;
        return true;
    }
    if (text == "static_stl") {
        out_kind = RendererKind::StaticStl;
        return true;
    }
    if (text == "log_view") {
        out_kind = RendererKind::LogView;
        return true;
    }
    if (text == "details") {
        out_kind = RendererKind::Details;
        return true;
    }
    if (text == "images") {
        out_kind = RendererKind::Images;
        return true;
    }
    return false;
}

inline DataType ExpectedDataTypeForRenderer(RendererKind kind) {
    switch (kind) {
        case RendererKind::PointCloud:
            return DataType::PointCloud3D;
        case RendererKind::MultiTofPoints:
            return DataType::MultiTofPoints;
        case RendererKind::MultiLaser:
            return DataType::MultiLaser;
        case RendererKind::Pose2D:
            return DataType::Pose2D;
        case RendererKind::Pose3D:
            return DataType::Pose3D;
        case RendererKind::Path:
            return DataType::Path;
        case RendererKind::MarkerArray:
            return DataType::MarkerArray;
        case RendererKind::OccupancyMap3D:
            return DataType::OccupancyMap3D;
        case RendererKind::LogView:
            return DataType::TextLog;
        case RendererKind::Details:
            return DataType::Details;
        case RendererKind::Images:
            return DataType::Images;
        case RendererKind::Grid:
        case RendererKind::Axes:
        case RendererKind::StaticStl:
            return DataType::Unknown;
    }
    return DataType::Unknown;
}

inline std::string DefaultDisplayNameForRenderer(RendererKind kind) {
    switch (kind) {
        case RendererKind::Grid:
            return "Grid";
        case RendererKind::Axes:
            return "Axes";
        case RendererKind::PointCloud:
            return "Point Cloud";
        case RendererKind::MultiTofPoints:
            return "Multi ToF Points";
        case RendererKind::MultiLaser:
            return "Multi Laser";
        case RendererKind::Pose2D:
            return "Pose 2D";
        case RendererKind::Pose3D:
            return "Pose 3D";
        case RendererKind::Path:
            return "Path";
        case RendererKind::MarkerArray:
            return "Marker Array";
        case RendererKind::OccupancyMap3D:
            return "Occupancy Map 3D";
        case RendererKind::StaticStl:
            return "Static STL";
        case RendererKind::LogView:
            return "Log View";
        case RendererKind::Details:
            return "Details";
        case RendererKind::Images:
            return "Images";
    }
    return "Renderer";
}

// 渲染器配置公共基类：仅保存所有渲染器共通的基础标识与显示开关，
// 各渲染器的专属参数均下沉至对应派生配置类中独立维护。
struct RendererConfig {
    // 单个数据渲染器的独立 Decay 窗口默认值与上限（单位毫秒；0 表示仅当前毫秒精确匹配）
    static constexpr int64_t DEFAULT_DECAY_MS = 100;
    static constexpr int64_t MAX_DECAY_MS = 86400000;

    std::string id;
    std::string name;
    bool enabled = true;
    bool expanded = false;

    virtual ~RendererConfig() = default;
    virtual RendererKind Kind() const = 0;
    virtual std::shared_ptr<RendererConfig> Clone() const = 0;
    virtual JsonValue ToJson() const = 0;
    // 序列化用于写入工作区 layout.json 与未保存变更比对的配置（子类可剔除纯运行期面板交互字段）
    virtual JsonValue ToLayoutJson() const { return ToJson(); }
    virtual bool ApplyPatch(const JsonValue& args, std::string& out_error) = 0;

protected:
    void FillBaseJson(JsonValue& root) const {
        root.SetField("id", id);
        root.SetField("kind", RendererKindToString(Kind()));
        root.SetField("name", name);
        root.SetField("enabled", enabled);
        root.SetField("expanded", expanded);
    }

    void ApplyBasePatch(const JsonValue& args) {
        if (const auto* v = args.FindField("name"); v && v->AsString()) {
            name = *v->AsString();
        }
        if (const auto* v = args.FindField("enabled"); v && v->AsBool()) {
            enabled = *v->AsBool();
        }
        if (const auto* v = args.FindField("expanded"); v && v->AsBool()) {
            expanded = *v->AsBool();
        }
    }

    static double ClampDouble(double val, double low, double high) {
        return std::max(low, std::min(val, high));
    }

    static int64_t ClampDecayMs(int64_t val) {
        return std::max<int64_t>(0, std::min<int64_t>(val, MAX_DECAY_MS));
    }

    static bool ApplyDecayMsField(const JsonValue& args, int64_t& target_decay_ms) {
        if (const auto* v = args.FindField("decay_ms"); v != nullptr) {
            if (const auto iv = v->AsInt(); iv.has_value()) {
                target_decay_ms = ClampDecayMs(*iv);
                return true;
            }
            if (const auto dv = v->AsDouble(); dv.has_value() && std::isfinite(*dv)) {
                const double clamped_double =
                    ClampDouble(*dv, 0.0, static_cast<double>(MAX_DECAY_MS));
                target_decay_ms = ClampDecayMs(static_cast<int64_t>(std::llround(clamped_double)));
                return true;
            }
        }
        return false;
    }

    static bool ApplySyncPoseFields(const JsonValue& args,
                                    DataType source_type,
                                    std::string& sync_pose_type,
                                    std::string& sync_pose_topic,
                                    std::string& out_error) {
        if (const auto* v = args.FindField("sync_pose_type"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            if (raw.empty() || raw == "None") {
                sync_pose_type.clear();
                sync_pose_topic.clear();
            } else {
                DataType dt = DataType::Unknown;
                if (!TryParseDataType(raw, dt) || !IsSyncCompatible(source_type, dt)) {
                    out_error = "Unsupported sync pose type: " + raw;
                    return false;
                }
                if (sync_pose_type != raw) {
                    sync_pose_type = raw;
                    // 切换位姿类型时清空旧 Topic，避免跨类型误绑（若同次调用带了 sync_pose_topic 下面会立即覆盖）
                    sync_pose_topic.clear();
                }
            }
        }
        if (const auto* v = args.FindField("sync_pose_topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            sync_pose_topic = (raw == "None") ? "" : raw;
        }
        return true;
    }
};

using RendererConfigPtr = std::shared_ptr<RendererConfig>;

// 1. 地面参考网格渲染器专属配置
struct GridRendererConfig : public RendererConfig {
    std::string color_name = "gray";  // 主线配色预设
    double grid_resolution = 1.0;     // 最小小格子边长（米）
    int grid_subdivisions = 5;        // 每个大格内包含的小格子数
    int grid_major_cells = 8;         // 总共大格子数（沿 X/Y 轴对称分布）

    RendererKind Kind() const override { return RendererKind::Grid; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<GridRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("color_name", color_name);
        root.SetField("grid_resolution", grid_resolution);
        root.SetField("grid_subdivisions", grid_subdivisions);
        root.SetField("grid_major_cells", grid_major_cells);
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& /*out_error*/) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
            color_name = *v->AsString();
        }
        if (const auto* v = args.FindField("grid_resolution"); v && v->AsDouble()) {
            grid_resolution = ClampDouble(*v->AsDouble(), 0.05, 100.0);
        }
        if (const auto* v = args.FindField("grid_subdivisions"); v && v->AsInt()) {
            grid_subdivisions = static_cast<int>(
                ClampDouble(static_cast<double>(*v->AsInt()), 1.0, 50.0));
        }
        if (const auto* v = args.FindField("grid_major_cells"); v && v->AsInt()) {
            grid_major_cells = static_cast<int>(
                ClampDouble(static_cast<double>(*v->AsInt()), 1.0, 100.0));
        }
        return true;
    }
};

// 2. 坐标轴渲染器专属配置
struct AxesRendererConfig : public RendererConfig {
    std::string shape_style = "flat";  // 几何样式：flat（扁平柱体） / arrow（圆柱 + 圆锥箭头）
    std::string axes_style = "rgb";    // 颜色模式：rgb（红绿蓝） / solid（纯色） / custom（三轴独立配色）
    std::string color_name = "cyan";   // axes_style == "solid" 时的统一纯色
    std::string axis_x_color = "red";
    std::string axis_y_color = "green";
    std::string axis_z_color = "blue";
    float axis_length = 2.5f;          // 坐标轴总长度（米）
    float line_radius = 0.03f;         // 轴线粗细/半径（米）
    float head_ratio = 0.2f;           // 箭头（圆锥）占整条坐标轴长度的比例（0~1）
    float head_radius = 0.08f;         // 箭头圆锥底面半径（米）

    RendererKind Kind() const override { return RendererKind::Axes; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<AxesRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("shape_style", shape_style);
        root.SetField("axes_style", axes_style);
        root.SetField("color_name", color_name);
        root.SetField("axis_x_color", axis_x_color);
        root.SetField("axis_y_color", axis_y_color);
        root.SetField("axis_z_color", axis_z_color);
        root.SetField("axis_length", static_cast<double>(axis_length));
        root.SetField("line_radius", static_cast<double>(line_radius));
        root.SetField("head_ratio", static_cast<double>(head_ratio));
        root.SetField("head_radius", static_cast<double>(head_radius));
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("shape_style"); v && v->AsString()) {
            const std::string shape = *v->AsString();
            if (shape != "flat" && shape != "arrow") {
                out_error = "Invalid axes shape_style: " + shape;
                return false;
            }
            shape_style = shape;
        }
        if (const auto* v = args.FindField("axes_style"); v && v->AsString()) {
            const std::string style = *v->AsString();
            if (style != "rgb" && style != "solid" && style != "custom") {
                out_error = "Invalid axes style: " + style;
                return false;
            }
            axes_style = style;
        } else if (const auto* cm = args.FindField("color_mode"); cm && cm->AsString()) {
            const std::string style = *cm->AsString();
            if (style != "rgb" && style != "solid" && style != "custom") {
                out_error = "Invalid axes color_mode: " + style;
                return false;
            }
            axes_style = style;
        }
        if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
            color_name = *v->AsString();
        }
        if (const auto* v = args.FindField("axis_x_color"); v && v->AsString()) {
            axis_x_color = *v->AsString();
        }
        if (const auto* v = args.FindField("axis_y_color"); v && v->AsString()) {
            axis_y_color = *v->AsString();
        }
        if (const auto* v = args.FindField("axis_z_color"); v && v->AsString()) {
            axis_z_color = *v->AsString();
        }
        if (const auto* v = args.FindField("axis_length"); v && v->AsDouble()) {
            axis_length = static_cast<float>(ClampDouble(*v->AsDouble(), 0.05, 100.0));
        } else if (const auto* legacy = args.FindField("point_size"); legacy && legacy->AsDouble()) {
            axis_length = static_cast<float>(ClampDouble(*legacy->AsDouble(), 0.05, 100.0));
        }
        if (const auto* v = args.FindField("line_radius"); v && v->AsDouble()) {
            line_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 5.0));
        }
        if (const auto* v = args.FindField("head_ratio"); v && v->AsDouble()) {
            head_ratio = static_cast<float>(ClampDouble(*v->AsDouble(), 0.0, 1.0));
        }
        if (const auto* v = args.FindField("head_radius"); v && v->AsDouble()) {
            head_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 10.0));
        }
        return true;
    }
};

// 3. 3D 点云渲染器专属配置（含点云与位姿两级同步绑定及纯色/色彩映射模式）
struct PointCloudRendererConfig : public RendererConfig {
    std::string topic;
    int64_t decay_ms = DEFAULT_DECAY_MS;  // 独立过期时间窗口（毫秒；默认 100ms，0 表示仅当前毫秒精确匹配）
    std::string sync_pose_type;       // 为空表示不同步；否则为唯一兼容 Pose 类型（pose_2d / pose_3d）
    std::string sync_pose_topic;      // 选中 sync_pose_type 后绑定的同步位姿 Topic
    std::string color_mode = "solid"; // 着色模式：solid（纯色） / colormap（色彩映射）
    std::string color_name = "cyan";  // color_mode == "solid" 时的纯色预设
    std::string color_channel = "intensity";  // color_mode == "colormap" 时的映射通道（当前仅支持 intensity）
    std::string colormap = "jet";     // 色彩映射方案：jet / turbo / viridis / plasma / rainbow / grayscale
    float min_value = 0.0f;           // 色彩映射下界
    float max_value = 1.0f;           // 色彩映射上界
    float point_size = 3.0f;          // 点尺寸（px）

    RendererKind Kind() const override { return RendererKind::PointCloud; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<PointCloudRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        root.SetField("decay_ms", decay_ms);
        root.SetField("sync_pose_type", sync_pose_type);
        root.SetField("sync_pose_topic", sync_pose_topic);
        root.SetField("color_mode", color_mode);
        root.SetField("color_name", color_name);
        root.SetField("color_channel", color_channel);
        root.SetField("colormap", colormap);
        root.SetField("min_value", static_cast<double>(min_value));
        root.SetField("max_value", static_cast<double>(max_value));
        root.SetField("point_size", static_cast<double>(point_size));
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            topic = (raw == "None") ? "" : raw;
        }
        ApplyDecayMsField(args, decay_ms);
        if (const auto* v = args.FindField("sync_pose_type"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            if (raw.empty() || raw == "None") {
                sync_pose_type.clear();
                sync_pose_topic.clear();
            } else {
                DataType dt = DataType::Unknown;
                if (!TryParseDataType(raw, dt) || !IsSyncCompatible(DataType::PointCloud3D, dt)) {
                    out_error = "Unsupported sync pose type: " + raw;
                    return false;
                }
                if (sync_pose_type != raw) {
                    sync_pose_type = raw;
                    // 切换位姿类型时清空旧 Topic，避免跨类型误绑（若同次调用带了 sync_pose_topic 下面会立即覆盖）
                    sync_pose_topic.clear();
                }
            }
        }
        if (const auto* v = args.FindField("sync_pose_topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            sync_pose_topic = (raw == "None") ? "" : raw;
        }
        if (const auto* v = args.FindField("color_mode"); v && v->AsString()) {
            const std::string mode = *v->AsString();
            if (mode != "solid" && mode != "colormap") {
                out_error = "Invalid point cloud color_mode: " + mode;
                return false;
            }
            color_mode = mode;
        }
        if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
            color_name = *v->AsString();
        }
        if (const auto* v = args.FindField("color_channel"); v && v->AsString()) {
            const std::string ch = *v->AsString();
            if (ch != "intensity") {
                out_error = "Unsupported point cloud color_channel: " + ch;
                return false;
            }
            color_channel = ch;
        }
        if (const auto* v = args.FindField("colormap"); v && v->AsString()) {
            const std::string cm = *v->AsString();
            if (cm != "jet" && cm != "turbo" && cm != "viridis" &&
                cm != "plasma" && cm != "rainbow" && cm != "grayscale") {
                out_error = "Invalid point cloud colormap: " + cm;
                return false;
            }
            colormap = cm;
        }
        if (const auto* v = args.FindField("min_value"); v && v->AsDouble()) {
            min_value = static_cast<float>(ClampDouble(*v->AsDouble(), -1e6, 1e6));
        }
        if (const auto* v = args.FindField("max_value"); v && v->AsDouble()) {
            max_value = static_cast<float>(ClampDouble(*v->AsDouble(), -1e6, 1e6));
        }
        if (const auto* v = args.FindField("point_size"); v && v->AsDouble()) {
            point_size = static_cast<float>(ClampDouble(*v->AsDouble(), 0.2, 50.0));
        }
        return true;
    }
};

// 3b. 多路 ToF 点云（MultiTofPoints）专用渲染器配置：
// - 仅允许与 Pose3D 位姿同步；
// - 虽然订阅单条聚合消息，但三个 tof_id（0=top, 1=rear, 2=bottom）子点云各自拥有独立可选的渲染颜色。
struct MultiTofPointsRendererConfig : public RendererConfig {
    std::string topic;
    int64_t decay_ms = DEFAULT_DECAY_MS;  // 独立过期时间窗口（毫秒；默认 100ms）
    std::string sync_pose_type;           // 为空表示不同步；仅支持 pose_3d
    std::string sync_pose_topic;          // 绑定的 Pose3D 同步位姿 Topic
    std::string top_color = "cyan";       // tof_id = 0（Top）子点云独立配色预设
    std::string rear_color = "amber";     // tof_id = 1（Rear）子点云独立配色预设
    std::string bottom_color = "green";   // tof_id = 2（Bottom）子点云独立配色预设
    float point_size = 3.0f;              // 点尺寸（px）

    RendererKind Kind() const override { return RendererKind::MultiTofPoints; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<MultiTofPointsRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        root.SetField("decay_ms", decay_ms);
        root.SetField("sync_pose_type", sync_pose_type);
        root.SetField("sync_pose_topic", sync_pose_topic);
        root.SetField("top_color", top_color);
        root.SetField("rear_color", rear_color);
        root.SetField("bottom_color", bottom_color);
        root.SetField("point_size", static_cast<double>(point_size));
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            topic = (raw == "None") ? "" : raw;
        }
        ApplyDecayMsField(args, decay_ms);
        if (!ApplySyncPoseFields(
                args, DataType::MultiTofPoints, sync_pose_type, sync_pose_topic, out_error)) {
            return false;
        }
        if (const auto* v = args.FindField("top_color"); v && v->AsString()) {
            top_color = *v->AsString();
        }
        if (const auto* v = args.FindField("rear_color"); v && v->AsString()) {
            rear_color = *v->AsString();
        }
        if (const auto* v = args.FindField("bottom_color"); v && v->AsString()) {
            bottom_color = *v->AsString();
        }
        if (const auto* v = args.FindField("point_size"); v && v->AsDouble()) {
            point_size = static_cast<float>(ClampDouble(*v->AsDouble(), 0.2, 50.0));
        }
        return true;
    }
};

// 3c. 多层激光扫描（MultiLaser）专用渲染器配置：
// - 支持与 Pose2D / Pose3D / GyroOdo 位姿同步；
// - 支持两种着色模式：per_layer（每层不同内置配色）或 uniform（所有层统一纯色）；
// - 支持配置每层可视化间隔高度（layer_height_step，米，默认 0.1m，0 表示压平到 z=0）。
struct MultiLaserRendererConfig : public RendererConfig {
    std::string topic;
    int64_t decay_ms = DEFAULT_DECAY_MS;
    std::string sync_pose_type;              // 为空表示不同步；支持 pose_2d / pose_3d / gyro_odo
    std::string sync_pose_topic;             // 绑定的同步位姿 Topic
    std::string color_mode = "per_layer";    // per_layer（每层不同颜色） / uniform（每层相同颜色）
    std::string color_name = "cyan";         // color_mode == "uniform" 时的统一纯色
    float layer_height_step = 0.1f;          // 每层间隔高度（米，0 ~ 5.0）
    float point_size = 3.0f;                 // 点尺寸（px）

    RendererKind Kind() const override { return RendererKind::MultiLaser; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<MultiLaserRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        root.SetField("decay_ms", decay_ms);
        root.SetField("sync_pose_type", sync_pose_type);
        root.SetField("sync_pose_topic", sync_pose_topic);
        root.SetField("color_mode", color_mode);
        root.SetField("color_name", color_name);
        root.SetField("layer_height_step", static_cast<double>(layer_height_step));
        root.SetField("point_size", static_cast<double>(point_size));
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            topic = (raw == "None") ? "" : raw;
        }
        ApplyDecayMsField(args, decay_ms);
        if (!ApplySyncPoseFields(
                args, DataType::MultiLaser, sync_pose_type, sync_pose_topic, out_error)) {
            return false;
        }
        if (const auto* v = args.FindField("color_mode"); v && v->AsString()) {
            const std::string mode = *v->AsString();
            if (mode != "per_layer" && mode != "uniform") {
                out_error = "Invalid multi_laser color_mode: " + mode;
                return false;
            }
            color_mode = mode;
        }
        if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
            color_name = *v->AsString();
        }
        if (const auto* v = args.FindField("layer_height_step"); v && v->AsDouble()) {
            layer_height_step = static_cast<float>(ClampDouble(*v->AsDouble(), 0.0, 5.0));
        }
        if (const auto* v = args.FindField("point_size"); v && v->AsDouble()) {
            point_size = static_cast<float>(ClampDouble(*v->AsDouble(), 0.2, 50.0));
        }
        return true;
    }
};

// 4. 2D 平面位姿（Pose2D）渲染器专属配置
struct Pose2DRendererConfig : public RendererConfig {
    std::string topic;
    int64_t decay_ms = DEFAULT_DECAY_MS;  // 独立过期时间窗口（毫秒；默认 100ms，0 表示仅当前毫秒精确匹配）
    std::string pose_style = "arrow";  // 样式：arrow（2D 线条+三角箭头） / ray（圆+线） / robot（2D 圆形机器人+箭头）
    std::string color_name = "green";  // arrow/ray 颜色，或 robot 模式下的方向箭头颜色
    float length = 1.2f;               // 长度（米）
    float line_radius = 0.04f;         // 线半径/半宽（米）
    float head_ratio = 0.25f;          // 箭头占比（0~1）
    float head_radius = 0.12f;         // 箭头半宽/半径（米）
    float origin_radius = 0.12f;       // 射线模式原点圆半径（米）
    std::string robot_color = "blue";  // 机器人模式圆形主体颜色预设
    float robot_radius = 0.35f;        // 机器人模式圆形半径（米）

    RendererKind Kind() const override { return RendererKind::Pose2D; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<Pose2DRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        root.SetField("decay_ms", decay_ms);
        root.SetField("pose_style", pose_style);
        root.SetField("color_name", color_name);
        root.SetField("length", static_cast<double>(length));
        root.SetField("line_radius", static_cast<double>(line_radius));
        root.SetField("head_ratio", static_cast<double>(head_ratio));
        root.SetField("head_radius", static_cast<double>(head_radius));
        root.SetField("origin_radius", static_cast<double>(origin_radius));
        root.SetField("robot_color", robot_color);
        root.SetField("robot_radius", static_cast<double>(robot_radius));
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            topic = (raw == "None") ? "" : raw;
        }
        ApplyDecayMsField(args, decay_ms);
        if (const auto* v = args.FindField("pose_style"); v && v->AsString()) {
            const std::string st = *v->AsString();
            if (st != "arrow" && st != "ray" && st != "robot") {
                out_error = "Invalid pose_2d pose_style: " + st;
                return false;
            }
            pose_style = st;
        }
        if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
            color_name = *v->AsString();
        }
        if (const auto* v = args.FindField("length"); v && v->AsDouble()) {
            length = static_cast<float>(ClampDouble(*v->AsDouble(), 0.05, 100.0));
        } else if (const auto* legacy_scale = args.FindField("arrow_scale");
                   legacy_scale && legacy_scale->AsDouble()) {
            length = static_cast<float>(ClampDouble(*legacy_scale->AsDouble(), 0.05, 100.0));
        } else if (const auto* legacy = args.FindField("point_size"); legacy && legacy->AsDouble()) {
            length = static_cast<float>(ClampDouble(*legacy->AsDouble(), 0.05, 100.0));
        }
        if (const auto* v = args.FindField("line_radius"); v && v->AsDouble()) {
            line_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 5.0));
        }
        if (const auto* v = args.FindField("head_ratio"); v && v->AsDouble()) {
            head_ratio = static_cast<float>(ClampDouble(*v->AsDouble(), 0.0, 1.0));
        }
        if (const auto* v = args.FindField("head_radius"); v && v->AsDouble()) {
            head_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 10.0));
        }
        if (const auto* v = args.FindField("origin_radius"); v && v->AsDouble()) {
            origin_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 10.0));
        }
        if (const auto* v = args.FindField("robot_color"); v && v->AsString()) {
            robot_color = *v->AsString();
        }
        if (const auto* v = args.FindField("robot_radius"); v && v->AsDouble()) {
            robot_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.01, 100.0));
        }
        return true;
    }
};

// 5. 3D 空间位姿（Pose3D）渲染器专属配置
struct Pose3DRendererConfig : public RendererConfig {
    std::string topic;
    int64_t decay_ms = DEFAULT_DECAY_MS;  // 独立过期时间窗口（毫秒；默认 100ms，0 表示仅当前毫秒精确匹配）
    std::string pose_style = "arrow";  // 样式：arrow（圆柱+圆锥） / ray（球+圆柱线） / robot（3D 圆柱机器人+箭头）
    std::string color_name = "amber";  // arrow/ray 颜色，或 robot 模式下的方向箭头颜色
    float length = 1.2f;               // 长度（米）
    float line_radius = 0.04f;         // 线/圆柱半径（米）
    float head_ratio = 0.25f;          // 箭头占比（0~1）
    float head_radius = 0.12f;         // 箭头圆锥底面半径（米）
    float origin_radius = 0.12f;       // 射线模式原点球半径（米）
    std::string robot_color = "blue";  // 机器人模式圆柱体颜色预设
    float robot_radius = 0.35f;        // 机器人模式圆柱体半径（米）
    float robot_height = 0.5f;         // 机器人模式圆柱体高度（米）

    RendererKind Kind() const override { return RendererKind::Pose3D; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<Pose3DRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        root.SetField("decay_ms", decay_ms);
        root.SetField("pose_style", pose_style);
        root.SetField("color_name", color_name);
        root.SetField("length", static_cast<double>(length));
        root.SetField("line_radius", static_cast<double>(line_radius));
        root.SetField("head_ratio", static_cast<double>(head_ratio));
        root.SetField("head_radius", static_cast<double>(head_radius));
        root.SetField("origin_radius", static_cast<double>(origin_radius));
        root.SetField("robot_color", robot_color);
        root.SetField("robot_radius", static_cast<double>(robot_radius));
        root.SetField("robot_height", static_cast<double>(robot_height));
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            topic = (raw == "None") ? "" : raw;
        }
        ApplyDecayMsField(args, decay_ms);
        if (const auto* v = args.FindField("pose_style"); v && v->AsString()) {
            const std::string st = *v->AsString();
            if (st != "arrow" && st != "ray" && st != "robot") {
                out_error = "Invalid pose_3d pose_style: " + st;
                return false;
            }
            pose_style = st;
        }
        if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
            color_name = *v->AsString();
        }
        if (const auto* v = args.FindField("length"); v && v->AsDouble()) {
            length = static_cast<float>(ClampDouble(*v->AsDouble(), 0.05, 100.0));
        } else if (const auto* legacy_scale = args.FindField("arrow_scale");
                   legacy_scale && legacy_scale->AsDouble()) {
            length = static_cast<float>(ClampDouble(*legacy_scale->AsDouble(), 0.05, 100.0));
        } else if (const auto* legacy = args.FindField("point_size"); legacy && legacy->AsDouble()) {
            length = static_cast<float>(ClampDouble(*legacy->AsDouble(), 0.05, 100.0));
        }
        if (const auto* v = args.FindField("line_radius"); v && v->AsDouble()) {
            line_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 5.0));
        }
        if (const auto* v = args.FindField("head_ratio"); v && v->AsDouble()) {
            head_ratio = static_cast<float>(ClampDouble(*v->AsDouble(), 0.0, 1.0));
        }
        if (const auto* v = args.FindField("head_radius"); v && v->AsDouble()) {
            head_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 10.0));
        }
        if (const auto* v = args.FindField("origin_radius"); v && v->AsDouble()) {
            origin_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 10.0));
        }
        if (const auto* v = args.FindField("robot_color"); v && v->AsString()) {
            robot_color = *v->AsString();
        }
        if (const auto* v = args.FindField("robot_radius"); v && v->AsDouble()) {
            robot_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.01, 100.0));
        }
        if (const auto* v = args.FindField("robot_height"); v && v->AsDouble()) {
            robot_height = static_cast<float>(ClampDouble(*v->AsDouble(), 0.01, 100.0));
        }
        return true;
    }
};

// 6. 文本日志视图渲染器专属配置（含独立 Logs 面板的过滤/显示选项、停靠/浮动模式与独立窗口状态栏开关）
struct LogViewRendererConfig : public RendererConfig {
    std::string topic;
    std::string tag_filter = "All";   // 日志标签过滤（"All" / "Tagged" / 具体原始大小写 tag）
    bool rainbow_colors = true;       // 彩虹色模式（在 All 或 Tagged 模式下按不同 tag 着色）
    bool show_tag = true;             // 是否在日志首行开头显示胶囊形状 tag 徽章
    bool follow = true;               // 是否锁定并按最小滚动规则持续跟踪当前回放日志行
    std::string panel_mode = "dock";  // Logs 面板模式："dock"（停靠边栏） / "float"（独立浮动窗口）

    RendererKind Kind() const override { return RendererKind::LogView; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<LogViewRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        root.SetField("tag_filter", tag_filter);
        root.SetField("rainbow_colors", rainbow_colors);
        root.SetField("show_tag", show_tag);
        root.SetField("follow", follow);
        root.SetField("panel_mode", panel_mode);
        return root;
    }

    // Logs 面板属于该 LogView 渲染器的专属属性，全量随渲染器一起写入工作区 layout.json。
    JsonValue ToLayoutJson() const override { return ToJson(); }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            const std::string next_topic = (raw == "None") ? "" : raw;
            if (next_topic != topic) {
                topic = next_topic;
                // 切换日志 Topic 时自动将标签过滤器重置为 All
                tag_filter = "All";
            }
        }
        if (const auto* v = args.FindField("tag_filter"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            tag_filter = raw.empty() ? "All" : raw;
        }
        if (const auto* v = args.FindField("rainbow_colors"); v && v->AsBool()) {
            rainbow_colors = *v->AsBool();
        } else if (const auto* legacy = args.FindField("highlight_tag");
                   legacy && legacy->AsBool()) {
            // 兼容旧版 layout.json 中的 highlight_tag 字段
            rainbow_colors = *legacy->AsBool();
        }
        if (const auto* v = args.FindField("show_tag"); v && v->AsBool()) {
            show_tag = *v->AsBool();
        }
        if (const auto* v = args.FindField("follow"); v && v->AsBool()) {
            follow = *v->AsBool();
        }
        if (const auto* v = args.FindField("panel_mode"); v && v->AsString()) {
            const std::string mode = *v->AsString();
            if (mode != "dock" && mode != "float") {
                out_error = "Invalid log_view panel_mode: " + mode;
                return false;
            }
            panel_mode = mode;
        }
        return true;
    }
};

// 7. Details 键值文本渲染器专属配置（仅包含通用名称与订阅 Topic；Decay 由 Details 窗口统一控制）
struct DetailsRendererConfig : public RendererConfig {
    std::string topic;

    RendererKind Kind() const override { return RendererKind::Details; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<DetailsRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& /*out_error*/) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            topic = (raw == "None") ? "" : raw;
        }
        return true;
    }
};

// 8. Images 键值图片渲染器专属配置（仅包含通用名称与订阅 Topic；Decay 由 Images 窗口统一控制）
struct ImagesRendererConfig : public RendererConfig {
    std::string topic;

    RendererKind Kind() const override { return RendererKind::Images; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<ImagesRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& /*out_error*/) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            topic = (raw == "None") ? "" : raw;
        }
        return true;
    }
};

// 9. 多路径（Path）渲染器专属配置（支持逐轨迹独立配色/统一配色、可选朝向箭头可视化、Decay 与位姿同步）
struct PathRendererConfig : public RendererConfig {
    std::string topic;
    int64_t decay_ms = DEFAULT_DECAY_MS;  // 独立过期时间窗口（毫秒；默认 100ms）
    std::string sync_pose_type;           // 为空表示不同步（世界坐标）
    std::string sync_pose_topic;          // 选中 sync_pose_type 后绑定的同步位姿 Topic
    std::string color_mode = "per_path";  // 着色模式：per_path（优先轨迹自带色，多轨迹自动分色） / uniform（统一配色）
    std::string color_name = "green";     // uniform 模式或单条无自带色路径的配色预设
    float line_width = 0.04f;             // 路径线宽/直径（米）
    bool show_orientation = false;        // 是否在航点处用箭头渲染 XYZ 朝向
    float arrow_length = 0.45f;           // 朝向箭头总长度（米）
    float arrow_line_radius = 0.015f;     // 朝向箭头箭杆半径（米）
    float arrow_head_ratio = 0.30f;       // 朝向箭头头部占比（0~1）
    float arrow_head_radius = 0.045f;     // 朝向箭头圆锥底面半径（米）

    RendererKind Kind() const override { return RendererKind::Path; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<PathRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        root.SetField("decay_ms", decay_ms);
        root.SetField("sync_pose_type", sync_pose_type);
        root.SetField("sync_pose_topic", sync_pose_topic);
        root.SetField("color_mode", color_mode);
        root.SetField("color_name", color_name);
        root.SetField("line_width", static_cast<double>(line_width));
        root.SetField("show_orientation", show_orientation);
        root.SetField("arrow_length", static_cast<double>(arrow_length));
        root.SetField("arrow_line_radius", static_cast<double>(arrow_line_radius));
        root.SetField("arrow_head_ratio", static_cast<double>(arrow_head_ratio));
        root.SetField("arrow_head_radius", static_cast<double>(arrow_head_radius));
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            topic = (raw == "None") ? "" : raw;
        }
        ApplyDecayMsField(args, decay_ms);
        if (!ApplySyncPoseFields(args, DataType::Path, sync_pose_type, sync_pose_topic, out_error)) {
            return false;
        }
        if (const auto* v = args.FindField("color_mode"); v && v->AsString()) {
            const std::string mode = *v->AsString();
            if (mode != "per_path" && mode != "uniform") {
                out_error = "Invalid path color_mode: " + mode;
                return false;
            }
            color_mode = mode;
        }
        if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
            color_name = *v->AsString();
        }
        if (const auto* v = args.FindField("line_width"); v && v->AsDouble()) {
            line_width = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 5.0));
        }
        if (const auto* v = args.FindField("show_orientation"); v && v->AsBool()) {
            show_orientation = *v->AsBool();
        }
        if (const auto* v = args.FindField("arrow_length"); v && v->AsDouble()) {
            arrow_length = static_cast<float>(ClampDouble(*v->AsDouble(), 0.02, 50.0));
        } else if (const auto* v = args.FindField("length"); v && v->AsDouble()) {
            arrow_length = static_cast<float>(ClampDouble(*v->AsDouble(), 0.02, 50.0));
        }
        if (const auto* v = args.FindField("arrow_line_radius"); v && v->AsDouble()) {
            arrow_line_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.001, 5.0));
        } else if (const auto* v = args.FindField("line_radius"); v && v->AsDouble()) {
            arrow_line_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.001, 5.0));
        }
        if (const auto* v = args.FindField("arrow_head_ratio"); v && v->AsDouble()) {
            arrow_head_ratio = static_cast<float>(ClampDouble(*v->AsDouble(), 0.0, 1.0));
        } else if (const auto* v = args.FindField("head_ratio"); v && v->AsDouble()) {
            arrow_head_ratio = static_cast<float>(ClampDouble(*v->AsDouble(), 0.0, 1.0));
        }
        if (const auto* v = args.FindField("arrow_head_radius"); v && v->AsDouble()) {
            arrow_head_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 10.0));
        } else if (const auto* v = args.FindField("head_radius"); v && v->AsDouble()) {
            arrow_head_radius = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 10.0));
        }
        return true;
    }
};

// 10. 通用几何图元数组（MarkerArray）渲染器专属配置（支持逐图元独立着色/统一覆盖、透明度、填充/线框切换、Decay 与位姿同步）
struct MarkerArrayRendererConfig : public RendererConfig {
    std::string topic;
    int64_t decay_ms = DEFAULT_DECAY_MS;  // 独立过期时间窗口（毫秒；默认 100ms）
    std::string sync_pose_type;           // 为空表示不同步（世界坐标）
    std::string sync_pose_topic;          // 选中 sync_pose_type 后绑定的同步位姿 Topic
    std::string color_mode = "auto";      // 着色模式：auto（优先采用图元自带 color/alpha，缺省回退全局） / uniform（强制全局配色）
    std::string color_name = "cyan";      // 默认或 uniform 模式下的着色预设
    float alpha = 0.85f;                  // 默认或 uniform 模式下的透明度（0.05 ~ 1.0）
    std::string render_mode = "fill";     // 渲染方式：fill（填充） / wireframe（线框）
    float line_width = 0.03f;             // 线段与箭头粗细（米）

    RendererKind Kind() const override { return RendererKind::MarkerArray; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<MarkerArrayRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        root.SetField("decay_ms", decay_ms);
        root.SetField("sync_pose_type", sync_pose_type);
        root.SetField("sync_pose_topic", sync_pose_topic);
        root.SetField("color_mode", color_mode);
        root.SetField("color_name", color_name);
        root.SetField("alpha", static_cast<double>(alpha));
        root.SetField("render_mode", render_mode);
        root.SetField("line_width", static_cast<double>(line_width));
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            topic = (raw == "None") ? "" : raw;
        }
        ApplyDecayMsField(args, decay_ms);
        if (!ApplySyncPoseFields(
                args, DataType::MarkerArray, sync_pose_type, sync_pose_topic, out_error)) {
            return false;
        }
        if (const auto* v = args.FindField("color_mode"); v && v->AsString()) {
            const std::string mode = *v->AsString();
            if (mode != "auto" && mode != "uniform") {
                out_error = "Invalid marker_array color_mode: " + mode;
                return false;
            }
            color_mode = mode;
        }
        if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
            color_name = *v->AsString();
        }
        if (const auto* v = args.FindField("alpha"); v && v->AsDouble()) {
            alpha = static_cast<float>(ClampDouble(*v->AsDouble(), 0.05, 1.0));
        }
        if (const auto* v = args.FindField("render_mode"); v && v->AsString()) {
            const std::string mode = *v->AsString();
            if (mode != "fill" && mode != "wireframe") {
                out_error = "Invalid marker_array render_mode: " + mode;
                return false;
            }
            render_mode = mode;
        }
        if (const auto* v = args.FindField("line_width"); v && v->AsDouble()) {
            line_width = static_cast<float>(ClampDouble(*v->AsDouble(), 0.002, 5.0));
        }
        return true;
    }
};

// 11. 稀疏 3D 占据地图（OccupancyMap3D）专用渲染器配置（支持批量体素渲染、多种着色模式、填充/线框、透明度与位姿同步）
struct OccupancyMap3DRendererConfig : public RendererConfig {
    std::string topic;
    int64_t decay_ms = DEFAULT_DECAY_MS;  // 独立过期时间窗口（毫秒；默认 100ms）
    std::string sync_pose_type;           // 为空表示不同步（世界坐标）
    std::string sync_pose_topic;          // 选中 sync_pose_type 后绑定的同步位姿 Topic
    std::string color_mode = "height";    // 着色模式：auto（逐体素自带色优先） / solid（纯色） / height（按 Z 高度映射） / value（按占据值映射）
    std::string color_name = "amber";     // solid 或 auto 缺省纯色
    std::string colormap = "turbo";       // height / value 色彩映射方案：jet / turbo / viridis / plasma / rainbow / grayscale
    float min_value = 0.0f;               // height/value 色彩映射下界
    float max_value = 1.5f;               // height/value 色彩映射上界
    float alpha = 0.85f;                  // 透明度（0.05 ~ 1.0）
    std::string render_mode = "fill";     // 渲染方式：fill（填充体素块） / wireframe（线框体素）
    float voxel_scale = 0.95f;            // 体素缩放系数（0.1 ~ 1.0，略小于 1.0 可呈现清晰体素间隙）

    RendererKind Kind() const override { return RendererKind::OccupancyMap3D; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<OccupancyMap3DRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("topic", topic);
        root.SetField("decay_ms", decay_ms);
        root.SetField("sync_pose_type", sync_pose_type);
        root.SetField("sync_pose_topic", sync_pose_topic);
        root.SetField("color_mode", color_mode);
        root.SetField("color_name", color_name);
        root.SetField("colormap", colormap);
        root.SetField("min_value", static_cast<double>(min_value));
        root.SetField("max_value", static_cast<double>(max_value));
        root.SetField("alpha", static_cast<double>(alpha));
        root.SetField("render_mode", render_mode);
        root.SetField("voxel_scale", static_cast<double>(voxel_scale));
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("topic"); v && v->AsString()) {
            const std::string raw = *v->AsString();
            topic = (raw == "None") ? "" : raw;
        }
        ApplyDecayMsField(args, decay_ms);
        if (!ApplySyncPoseFields(
                args, DataType::OccupancyMap3D, sync_pose_type, sync_pose_topic, out_error)) {
            return false;
        }
        if (const auto* v = args.FindField("color_mode"); v && v->AsString()) {
            const std::string mode = *v->AsString();
            if (mode != "auto" && mode != "solid" && mode != "height" && mode != "value") {
                out_error = "Invalid occupancy_map_3d color_mode: " + mode;
                return false;
            }
            color_mode = mode;
        }
        if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
            color_name = *v->AsString();
        }
        if (const auto* v = args.FindField("colormap"); v && v->AsString()) {
            const std::string cm = *v->AsString();
            if (cm != "jet" && cm != "turbo" && cm != "viridis" &&
                cm != "plasma" && cm != "rainbow" && cm != "grayscale") {
                out_error = "Invalid occupancy_map_3d colormap: " + cm;
                return false;
            }
            colormap = cm;
        }
        if (const auto* v = args.FindField("min_value"); v && v->AsDouble()) {
            min_value = static_cast<float>(ClampDouble(*v->AsDouble(), -1e6, 1e6));
        }
        if (const auto* v = args.FindField("max_value"); v && v->AsDouble()) {
            max_value = static_cast<float>(ClampDouble(*v->AsDouble(), -1e6, 1e6));
        }
        if (const auto* v = args.FindField("alpha"); v && v->AsDouble()) {
            alpha = static_cast<float>(ClampDouble(*v->AsDouble(), 0.05, 1.0));
        }
        if (const auto* v = args.FindField("render_mode"); v && v->AsString()) {
            const std::string mode = *v->AsString();
            if (mode != "fill" && mode != "wireframe") {
                out_error = "Invalid occupancy_map_3d render_mode: " + mode;
                return false;
            }
            render_mode = mode;
        }
        if (const auto* v = args.FindField("voxel_scale"); v && v->AsDouble()) {
            voxel_scale = static_cast<float>(ClampDouble(*v->AsDouble(), 0.1, 1.0));
        }
        return true;
    }
};

// 13. 静态 STL 三维参考模型渲染器专属配置
struct StaticStlRendererConfig : public RendererConfig {
    std::string model_path = "assets/models/world_stairs.stl";
    std::string color_name = "cyan";
    float alpha = 0.75f;
    std::string render_mode = "fill";  // "fill" | "wireframe"
    float scale = 1.0f;
    float offset_x = 0.0f;
    float offset_y = 0.0f;
    float offset_z = 0.0f;
    float yaw_deg = 0.0f;

    RendererKind Kind() const override { return RendererKind::StaticStl; }

    RendererConfigPtr Clone() const override {
        return std::make_shared<StaticStlRendererConfig>(*this);
    }

    JsonValue ToJson() const override {
        JsonValue root = JsonValue::MakeObject();
        FillBaseJson(root);
        root.SetField("model_path", model_path);
        root.SetField("color_name", color_name);
        root.SetField("alpha", static_cast<double>(alpha));
        root.SetField("render_mode", render_mode);
        root.SetField("scale", static_cast<double>(scale));
        root.SetField("offset_x", static_cast<double>(offset_x));
        root.SetField("offset_y", static_cast<double>(offset_y));
        root.SetField("offset_z", static_cast<double>(offset_z));
        root.SetField("yaw_deg", static_cast<double>(yaw_deg));
        return root;
    }

    bool ApplyPatch(const JsonValue& args, std::string& out_error) override {
        ApplyBasePatch(args);
        if (const auto* v = args.FindField("model_path"); v && v->AsString()) {
            model_path = *v->AsString();
        }
        if (const auto* v = args.FindField("color_name"); v && v->AsString()) {
            color_name = *v->AsString();
        }
        if (const auto* v = args.FindField("alpha"); v && v->AsDouble()) {
            alpha = static_cast<float>(ClampDouble(*v->AsDouble(), 0.05, 1.0));
        }
        if (const auto* v = args.FindField("render_mode"); v && v->AsString()) {
            const std::string mode = *v->AsString();
            if (mode != "fill" && mode != "wireframe") {
                out_error = "Invalid static_stl render_mode: " + mode;
                return false;
            }
            render_mode = mode;
        }
        if (const auto* v = args.FindField("scale"); v && v->AsDouble()) {
            scale = static_cast<float>(ClampDouble(*v->AsDouble(), 0.001, 1000.0));
        }
        if (const auto* v = args.FindField("offset_x"); v && v->AsDouble()) {
            offset_x = static_cast<float>(ClampDouble(*v->AsDouble(), -1e4, 1e4));
        }
        if (const auto* v = args.FindField("offset_y"); v && v->AsDouble()) {
            offset_y = static_cast<float>(ClampDouble(*v->AsDouble(), -1e4, 1e4));
        }
        if (const auto* v = args.FindField("offset_z"); v && v->AsDouble()) {
            offset_z = static_cast<float>(ClampDouble(*v->AsDouble(), -1e4, 1e4));
        }
        if (const auto* v = args.FindField("yaw_deg"); v && v->AsDouble()) {
            yaw_deg = static_cast<float>(ClampDouble(*v->AsDouble(), -360.0, 360.0));
        }
        return true;
    }
};

// 工厂函数：按渲染器种类创建对应类型的默认配置实例
inline RendererConfigPtr CreateDefaultRendererConfig(RendererKind kind) {
    switch (kind) {
        case RendererKind::Grid:
            return std::make_shared<GridRendererConfig>();
        case RendererKind::Axes:
            return std::make_shared<AxesRendererConfig>();
        case RendererKind::PointCloud:
            return std::make_shared<PointCloudRendererConfig>();
        case RendererKind::MultiTofPoints:
            return std::make_shared<MultiTofPointsRendererConfig>();
        case RendererKind::MultiLaser:
            return std::make_shared<MultiLaserRendererConfig>();
        case RendererKind::Pose2D:
            return std::make_shared<Pose2DRendererConfig>();
        case RendererKind::Pose3D:
            return std::make_shared<Pose3DRendererConfig>();
        case RendererKind::Path:
            return std::make_shared<PathRendererConfig>();
        case RendererKind::MarkerArray:
            return std::make_shared<MarkerArrayRendererConfig>();
        case RendererKind::OccupancyMap3D:
            return std::make_shared<OccupancyMap3DRendererConfig>();
        case RendererKind::StaticStl:
            return std::make_shared<StaticStlRendererConfig>();
        case RendererKind::LogView:
            return std::make_shared<LogViewRendererConfig>();
        case RendererKind::Details:
            return std::make_shared<DetailsRendererConfig>();
        case RendererKind::Images:
            return std::make_shared<ImagesRendererConfig>();
    }
    return std::make_shared<PointCloudRendererConfig>();
}

// 从 JSON 对象反序列化对应具体类型的渲染器配置（兼容旧版字段名）
inline RendererConfigPtr DeserializeRendererConfig(const JsonValue& item) {
    if (!item.IsObject()) {
        return nullptr;
    }

    RendererKind kind = RendererKind::PointCloud;
    if (const auto* v = item.FindField("kind"); v && v->AsString()) {
        if (!TryParseRendererKind(*v->AsString(), kind)) {
            return nullptr;
        }
    }

    RendererConfigPtr cfg = CreateDefaultRendererConfig(kind);
    if (const auto* v = item.FindField("id"); v && v->AsString()) {
        cfg->id = *v->AsString();
    }
    std::string ignored_err;
    cfg->ApplyPatch(item, ignored_err);
    return cfg;
}

// 深拷贝渲染器配置列表，保证基线快照、当前状态与 OpenGL 渲染线程之间严格值隔离
inline std::vector<RendererConfigPtr> CloneRendererList(
    const std::vector<RendererConfigPtr>& source) {
    std::vector<RendererConfigPtr> copy;
    copy.reserve(source.size());
    for (const auto& item : source) {
        if (item) {
            copy.push_back(item->Clone());
        }
    }
    return copy;
}

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_STATE_RENDERER_CONFIG_H_
