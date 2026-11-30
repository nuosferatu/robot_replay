#ifndef ROBOT_REPLAY_CORE_SELECTION_SCENE_PICKER_H_
#define ROBOT_REPLAY_CORE_SELECTION_SCENE_PICKER_H_

#include <array>
#include <cstdint>
#include <vector>

#include "core/model/snapshot.h"
#include "core/selection/selection_types.h"
#include "core/state/app_state.h"

namespace robot_replay {

// 视口屏幕框选矩形（支持像素坐标或归一化 NDC 坐标输入）
struct ScreenSelectionBox {
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
    double viewport_width = 1.0;
    double viewport_height = 1.0;
    bool use_ndc = false;  // 若为 true，则 (x0, y0)-(x1, y1) 直接解释为 OpenGL NDC [-1, 1]
};

// 框选结果（包含冻结高亮快照、卡片列表及总命中数量）
struct BoxSelectionResult {
    std::vector<SelectedItem> items;
    size_t total_matched_count = 0;
    int64_t snapshot_ts_ms = 0;
    SelectionHighlightSnapshot highlight_snapshot;
};

// 单次框选在 UI 卡片列表中的默认最大展开条目数（避免选中数万点时阻塞 UI；3D 高亮仍覆盖全部命中点）
constexpr size_t DEFAULT_MAX_SELECTED_ITEM_CARDS = 500;

// 纯 C++ 4x4 列主序矩阵（与 Qt QMatrix4x4 / OpenGL 列主序内存布局完全一致）
struct CoreMat4f {
    std::array<float, 16> m = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    float At(int row, int col) const { return m[static_cast<size_t>(col * 4 + row)]; }
    float& At(int row, int col) { return m[static_cast<size_t>(col * 4 + row)]; }
};

// 与 render/camera_math.h 数学严格等价的纯 C++ View-Projection 矩阵计算（支持透视/俯视正交/侧视正交）
CoreMat4f ComputeCoreViewProjectionMatrix(const CameraState& camera,
                                          float viewport_width,
                                          float viewport_height);

// 方案 A 统一 3D 视口框选核心入口：
// - 根据当前 WorldSnapshot、启用的渲染器列表、坐标系与相机参数构建轻量可拾取描述层；
// - 支持对象级（完整消息）与元素级（点、箭头、射线、2D 圆形机身、3D 圆柱机身、路径航点/折线段、MarkerArray 15 种 2D/3D 图元）；
// - 支持相交即选（Intersect）与完全包含（Contain）；
// - 支持穿透全选（PassThrough）与基于 CPU 线性深度缓冲的仅可见面选中（VisibleOnly）。
BoxSelectionResult ExecuteBoxSelection(
    const WorldSnapshot& snapshot,
    const std::vector<RendererConfigPtr>& renderers,
    CoordFrame coord_frame,
    const CameraState& camera,
    const ScreenSelectionBox& box,
    const SelectionOptions& options,
    size_t max_item_cards = DEFAULT_MAX_SELECTED_ITEM_CARDS);

}  // namespace robot_replay

#endif  // ROBOT_REPLAY_CORE_SELECTION_SCENE_PICKER_H_
