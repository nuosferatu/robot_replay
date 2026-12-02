pragma Singleton
import QtQuick

// 界面国际化（i18n）全局单例：
// - 支持英文（en）与简体中文（zh_CN）实时切换，无需重启应用；
// - 专有名词（渲染器名称、消息/数据类型、解析器类型、坐标系、Topic、色图名称等）与 Debug 面板保持英文不翻译。
QtObject {
    id: i18n

    property string language: "en"
    readonly property bool isZhCn: language === "zh_CN"

    readonly property var enCatalog: ({
        // 通用操作与窗口控制
        "common.close": "Close",
        "common.cancel": "Cancel",
        "common.apply": "Apply",
        "common.save": "Save",
        "common.discard": "Discard",
        "common.select": "Select",
        "common.reset": "Reset",
        "common.dock_window": "Dock Window",
        "common.float_window": "Float Window",
        "common.copied": "Copied",
        "common.on": "On",
        "common.off": "Off",
        "common.none": "None",
        "common.custom_ellipsis": "Custom...",
        "common.n_selected": "{0} selected",

        // 顶部菜单栏
        "menu.about": "About",
        "menu.preferences": "Preferences...",
        "menu.quit": "Quit",
        "menu.file": "File",
        "menu.open_log_dir": "Open Log Directory...",
        "menu.save_layout": "Save Layout",
        "menu.revert_layout": "Revert Layout Changes",
        "menu.view": "View",
        "menu.view_layout": "Layout",
        "menu.view_options": "Options",
        "menu.window": "Window",

        // 面板与窗口标题
        "panel.displays": "Displays Panel",
        "panel.selection": "Selection Panel",
        "panel.details": "Details Panel",
        "panel.images": "Images Panel",
        "panel.logs": "Logs Panel",
        "panel.logs_prefix": "Logs Panel - ",
        "panel.debug": "Debug Panel",
        "panel.tracks_window": "Tracks Window",

        // 顶栏（日志目录与工作区）
        "topbar.log_directory": "Log Directory",
        "topbar.no_log_dir": "No log directory selected",
        "topbar.workspace": "Workspace",

        // 偏好设置窗口
        "pref.title": "Preferences",
        "pref.language": "Language",
        "pref.theme": "Theme",
        "pref.theme_dark": "Dark",
        "pref.theme_light": "Light",
        "pref.layout_density": "Layout Density",
        "pref.layout_compact": "Compact",
        "pref.layout_comfortable": "Comfortable",
        "pref.ui_scale": "UI Scale",
        "pref.app_icon": "App Icon",
        "pref.icon_rounded": "Rounded",
        "pref.icon_borderless": "Borderless",
        "pref.unsaved_prompt": "Unsaved Prompt",
        "pref.async_loading": "Async Loading",
        "pref.async_full_speed": "Full Speed",
        "pref.async_adaptive": "Adaptive",
        "pref.ui_font": "UI Font",
        "pref.mono_font": "Monospace Font",

        // 关于窗口
        "about.title": "About Robot Replay",
        "about.description": "A desktop replay simulation and log analysis tool for robotics development, providing synchronized 3D visualization, timeline inspection, and customizable workspaces.",

        // 未保存更改弹窗
        "unsaved.title": "Unsaved Changes",
        "unsaved.message": "Workspace '{0}' has unsaved layout or configuration changes.",

        // 参数配置窗口
        "config.title_prefix": "Configuration - ",
        "config.empty": "No configurable parameters for this workspace",

        // 目录选择器窗口
        "dir_picker.title": "Select Log Directory",
        "dir_picker.failed_open": "Failed to open directory",
        "dir_picker.col_name": "Name",
        "dir_picker.col_type": "Type",
        "dir_picker.col_modified": "Modified",
        "dir_picker.show_files": "Show Files",
        "dir_picker.show_hidden": "Show Hidden",

        // 显示面板与渲染器属性
        "displays.frame": "Frame",
        "displays.camera": "Camera",
        "displays.camera_mode": "Mode  ",
        "displays.camera_mode_persp": "Perspective",
        "displays.camera_mode_top": "Top (Ortho)",
        "displays.camera_mode_side": "Side (Ortho)",
        "displays.camera_yaw": "Yaw   ",
        "displays.camera_pitch": "Pitch ",
        "displays.camera_dist": "Dist  ",
        "displays.camera_focus": "Focus ",
        "displays.renderers": "RENDERERS",
        "displays.ctx_collapse": "Collapse",
        "displays.ctx_expand": "Expand",
        "displays.ctx_move_up": "Move Up",
        "displays.ctx_move_down": "Move Down",
        "displays.ctx_duplicate": "Duplicate",
        "displays.ctx_remove": "Remove",
        "displays.prop_renderer": "Renderer",
        "displays.prop_name": "Name",
        "displays.prop_resolution": "Resolution (m)",
        "displays.prop_subdivisions": "Subdivisions",
        "displays.prop_major_cells": "Major Cells",
        "displays.prop_style": "Style",
        "displays.prop_color": "Color",
        "displays.prop_solid_color": "Solid Color",
        "displays.prop_arrow_color": "Arrow Color",
        "displays.prop_x_color": "X Color",
        "displays.prop_y_color": "Y Color",
        "displays.prop_z_color": "Z Color",
        "displays.prop_topic": "Topic",
        "displays.custom_topic_title": "Custom Topic",
        "displays.add_custom_topic": "Add Custom Topic",
        "displays.prop_decay_ms": "Decay (ms)",
        "displays.prop_pose_topic": "Pose Topic",
        "displays.prop_mode": "Mode",
        "displays.prop_channel": "Channel",
        "displays.prop_colormap": "Colormap",
        "displays.prop_min": "Min",
        "displays.prop_max": "Max",
        "displays.prop_robot_color": "Robot Color",
        "displays.prop_robot_radius": "Robot Radius",
        "displays.prop_robot_height": "Robot Height",
        "displays.prop_color_mode": "Color Mode",
        "displays.prop_layer_step": "Layer Step",
        "displays.prop_top_color": "Top Color",
        "displays.prop_rear_color": "Rear Color",
        "displays.prop_bottom_color": "Bottom Color",
        "displays.prop_point_size": "Point Size",
        "displays.prop_length": "Length",
        "displays.prop_line_radius": "Line Radius",
        "displays.prop_head_ratio": "Head Ratio",
        "displays.prop_head_radius": "Head Radius",
        "displays.prop_circle_radius": "Circle Radius",
        "displays.prop_sphere_radius": "Sphere Radius",
        "displays.prop_render_mode": "Render Mode",
        "displays.prop_alpha": "Alpha",
        "displays.prop_voxel_scale": "Voxel Scale",
        "displays.prop_line_width": "Line Width",
        "displays.prop_orientation": "Orientation",
        "displays.prop_arrow_length": "Arrow Length",
        "displays.opt_flat": "flat",
        "displays.opt_arrow": "arrow",
        "displays.opt_rgb": "rgb",
        "displays.opt_solid": "solid",
        "displays.opt_custom": "custom",
        "displays.opt_colormap": "colormap",
        "displays.opt_ray": "ray",
        "displays.opt_robot": "robot",
        "displays.opt_per_layer": "per_layer",
        "displays.opt_per_path": "per_path",
        "displays.opt_auto": "auto",
        "displays.opt_height": "height",
        "displays.opt_value": "value",
        "displays.opt_uniform": "uniform",
        "displays.opt_fill": "fill",
        "displays.opt_wireframe": "wireframe",

        // 3D 视口按钮
        "viewport.persp": "Persp",
        "viewport.top": "Top",
        "viewport.side": "Side",
        "viewport.play": "Play",
        "viewport.select": "Select",

        // 选择面板
        "selection.default_hint": "Hover over any selection control or card for details.",
        "selection.options": "Selection Options",
        "selection.level": "Level",
        "selection.object": "Object",
        "selection.element": "Element",
        "selection.match": "Match",
        "selection.intersect": "Intersect",
        "selection.contain": "Contain",
        "selection.depth": "Depth",
        "selection.through": "Through",
        "selection.visible": "Visible",
        "selection.selected_count": "SELECTED ({0})",
        "selection.selected_partial": "SELECTED ({0} / {1})",

        // 详情面板
        "details.default_hint": "Hover over details controls or cards for information.",
        "details.empty_active": "No active details within the current decay window.",
        "details.empty_idle": "Start playback and bind a Details topic in Displays to inspect key-value entries.",

        // 图像面板
        "images.default_hint": "Hover over images controls or cards for information.",
        "images.unavailable": "Image unavailable",
        "images.empty_active": "No active images within the current decay window.",
        "images.empty_idle": "Start playback and bind an Images topic in Displays to inspect camera frames.",

        // 日志面板
        "logs.default_hint": "Hover over log controls or rows for details.",
        "logs.empty_no_renderer": "No enabled LogView renderer. Enable a LogView in Displays to inspect logs.",
        "logs.follow": "Follow",
        "logs.show_tag": "Show Tag",
        "logs.rainbow": "Rainbow",

        // 速度控制器
        "speed.playback_prefix": "Playback: ",
        "speed.simulation_prefix": "Simulation: ",

        // Tracks 轨道窗口
        "tracks.title": "Tracks",
        "tracks.topics_count": "Topics ({0})",
        "tracks.group_by": "Group by",
        "tracks.group_renderer": "Renderer",
        "tracks.group_data_type": "Data Type",
        "tracks.group_none": "None",
        "tracks.current_prefix": "Current: ",
        "tracks.buffered_suffix": "  (Buffered)",
        "tracks.loading_suffix": "  (Loading...)",
        "tracks.ruler": "Ruler",
        "tracks.unit_min_cell": "min/cell",
        "tracks.unit_s_cell": "s/cell",
        "tracks.unit_ms_cell": "ms/cell",
        "tracks.minimap": "Minimap",
        "tracks.minimap_hint": "Wheel: zoom  |  Drag: pan",
        "tracks.data_preview": "Data Preview",
        "tracks.copy_json": "Copy JSON",
        "tracks.preview_empty": "Click a data block on any track to inspect its details",
        "tracks.rec_suffix": " rec  |  ",
        "tracks.record_prefix": "Record #",
        "tracks.arrival_prefix": "arrival: ",
        "tracks.samples": "Samples",
        "tracks.raw_summary": "Raw Summary (JSON)"
    })

    readonly property var zhCnCatalog: ({
        // 通用操作与窗口控制
        "common.close": "关闭",
        "common.cancel": "取消",
        "common.apply": "应用",
        "common.save": "保存",
        "common.discard": "放弃",
        "common.select": "选择",
        "common.reset": "重置",
        "common.dock_window": "停靠窗口",
        "common.float_window": "浮动窗口",
        "common.copied": "已复制",
        "common.on": "开启",
        "common.off": "关闭",
        "common.none": "无",
        "common.custom_ellipsis": "自定义...",
        "common.n_selected": "已选 {0} 项",

        // 顶部菜单栏
        "menu.about": "关于",
        "menu.preferences": "偏好设置...",
        "menu.quit": "退出",
        "menu.file": "文件",
        "menu.open_log_dir": "打开日志目录...",
        "menu.save_layout": "保存布局",
        "menu.revert_layout": "撤销布局更改",
        "menu.view": "视图",
        "menu.view_layout": "布局",
        "menu.view_options": "选项",
        "menu.window": "窗口",

        // 面板与窗口标题
        "panel.displays": "显示面板",
        "panel.selection": "选择面板",
        "panel.details": "详情面板",
        "panel.images": "图像面板",
        "panel.logs": "日志面板",
        "panel.logs_prefix": "日志面板 - ",
        "panel.debug": "调试面板",
        "panel.tracks_window": "轨道窗口",

        // 顶栏（日志目录与工作区）
        "topbar.log_directory": "日志目录",
        "topbar.no_log_dir": "未选择日志目录",
        "topbar.workspace": "工作区",

        // 偏好设置窗口
        "pref.title": "偏好设置",
        "pref.language": "语言",
        "pref.theme": "主题",
        "pref.theme_dark": "深色",
        "pref.theme_light": "浅色",
        "pref.layout_density": "布局密度",
        "pref.layout_compact": "紧凑",
        "pref.layout_comfortable": "舒适",
        "pref.ui_scale": "界面缩放",
        "pref.app_icon": "应用图标",
        "pref.icon_rounded": "圆角底板",
        "pref.icon_borderless": "无边框",
        "pref.unsaved_prompt": "未保存提示",
        "pref.async_loading": "异步加载",
        "pref.async_full_speed": "全速",
        "pref.async_adaptive": "自适应",
        "pref.ui_font": "非等宽字体",
        "pref.mono_font": "等宽字体",

        // 关于窗口
        "about.title": "关于 Robot Replay",
        "about.description": "面向机器人研发的桌面端回放仿真与日志分析工具，提供同步 3D 可视化、时间轴轨道检视与可定制工作区。",

        // 未保存更改弹窗
        "unsaved.title": "未保存的更改",
        "unsaved.message": "工作区“{0}”存在未保存的布局或配置更改。",

        // 参数配置窗口
        "config.title_prefix": "配置 - ",
        "config.empty": "当前工作区没有可配置的参数",

        // 目录选择器窗口
        "dir_picker.title": "选择日志目录",
        "dir_picker.failed_open": "无法打开目录",
        "dir_picker.col_name": "名称",
        "dir_picker.col_type": "类型",
        "dir_picker.col_modified": "修改时间",
        "dir_picker.show_files": "显示文件",
        "dir_picker.show_hidden": "显示隐藏项",

        // 显示面板与渲染器属性
        "displays.frame": "坐标系",
        "displays.camera": "相机",
        "displays.camera_mode": "模式  ",
        "displays.camera_mode_persp": "透视",
        "displays.camera_mode_top": "俯视 (正交)",
        "displays.camera_mode_side": "侧视 (正交)",
        "displays.camera_yaw": "偏航  ",
        "displays.camera_pitch": "俯仰  ",
        "displays.camera_dist": "距离  ",
        "displays.camera_focus": "焦点  ",
        "displays.renderers": "渲染器",
        "displays.ctx_collapse": "折叠",
        "displays.ctx_expand": "展开",
        "displays.ctx_move_up": "上移",
        "displays.ctx_move_down": "下移",
        "displays.ctx_duplicate": "复制",
        "displays.ctx_remove": "移除",
        "displays.prop_renderer": "渲染器",
        "displays.prop_name": "名称",
        "displays.prop_resolution": "分辨率 (m)",
        "displays.prop_subdivisions": "细分数",
        "displays.prop_major_cells": "主网格数",
        "displays.prop_style": "样式",
        "displays.prop_color": "颜色",
        "displays.prop_solid_color": "纯色",
        "displays.prop_arrow_color": "箭头颜色",
        "displays.prop_x_color": "X 轴颜色",
        "displays.prop_y_color": "Y 轴颜色",
        "displays.prop_z_color": "Z 轴颜色",
        "displays.prop_topic": "话题",
        "displays.custom_topic_title": "自定义话题",
        "displays.add_custom_topic": "自定义话题",
        "displays.prop_decay_ms": "衰减 (ms)",
        "displays.prop_pose_topic": "位姿话题",
        "displays.prop_mode": "模式",
        "displays.prop_channel": "通道",
        "displays.prop_colormap": "色图",
        "displays.prop_min": "最小值",
        "displays.prop_max": "最大值",
        "displays.prop_robot_color": "机身颜色",
        "displays.prop_robot_radius": "机身半径",
        "displays.prop_robot_height": "机身高度",
        "displays.prop_color_mode": "配色模式",
        "displays.prop_layer_step": "层间距",
        "displays.prop_top_color": "顶部颜色",
        "displays.prop_rear_color": "后部颜色",
        "displays.prop_bottom_color": "底部颜色",
        "displays.prop_point_size": "点大小",
        "displays.prop_length": "长度",
        "displays.prop_line_radius": "线半径",
        "displays.prop_head_ratio": "箭头占比",
        "displays.prop_head_radius": "箭头半径",
        "displays.prop_circle_radius": "圆半径",
        "displays.prop_sphere_radius": "球半径",
        "displays.prop_render_mode": "渲染模式",
        "displays.prop_alpha": "透明度",
        "displays.prop_voxel_scale": "体素缩放",
        "displays.prop_line_width": "线宽",
        "displays.prop_orientation": "朝向箭头",
        "displays.prop_arrow_length": "箭头长度",
        "displays.opt_flat": "扁平",
        "displays.opt_arrow": "箭头",
        "displays.opt_rgb": "RGB",
        "displays.opt_solid": "纯色",
        "displays.opt_custom": "自定义",
        "displays.opt_colormap": "色图",
        "displays.opt_ray": "射线",
        "displays.opt_robot": "机器人",
        "displays.opt_per_layer": "分层",
        "displays.opt_per_path": "逐轨迹",
        "displays.opt_auto": "自动",
        "displays.opt_height": "高度",
        "displays.opt_value": "数值",
        "displays.opt_uniform": "统一",
        "displays.opt_fill": "填充",
        "displays.opt_wireframe": "线框",

        // 3D 视口按钮
        "viewport.persp": "透视",
        "viewport.top": "俯视",
        "viewport.side": "侧视",
        "viewport.play": "播放",
        "viewport.select": "选择",

        // 选择面板
        "selection.default_hint": "悬停在任意选择控件或卡片上以查看详情。",
        "selection.options": "选择选项",
        "selection.level": "粒度",
        "selection.object": "对象",
        "selection.element": "元素",
        "selection.match": "匹配",
        "selection.intersect": "相交",
        "selection.contain": "包含",
        "selection.depth": "深度",
        "selection.through": "穿透",
        "selection.visible": "仅可见",
        "selection.selected_count": "已选中 ({0})",
        "selection.selected_partial": "已选中 ({0} / {1})",

        // 详情面板
        "details.default_hint": "悬停在详情控件或卡片上以查看说明。",
        "details.empty_active": "当前衰减窗口内暂无活动的详情数据。",
        "details.empty_idle": "开始回放并在显示面板中绑定 Details 话题以查看键值详情。",

        // 图像面板
        "images.default_hint": "悬停在图像控件或卡片上以查看说明。",
        "images.unavailable": "图像不可用",
        "images.empty_active": "当前衰减窗口内暂无活动的图像数据。",
        "images.empty_idle": "开始回放并在显示面板中绑定 Images 话题以查看相机画面。",

        // 日志面板
        "logs.default_hint": "悬停在日志控件或日志行上以查看说明。",
        "logs.empty_no_renderer": "暂无已勾选的 LogView 渲染器，请在显示面板中勾选 LogView 以查看日志。",
        "logs.follow": "跟随",
        "logs.show_tag": "显示标签",
        "logs.rainbow": "彩色标签",

        // 速度控制器
        "speed.playback_prefix": "回放速度: ",
        "speed.simulation_prefix": "仿真速度: ",

        // Tracks 轨道窗口
        "tracks.title": "轨道",
        "tracks.topics_count": "话题列表 ({0})",
        "tracks.group_by": "分组",
        "tracks.group_renderer": "渲染器",
        "tracks.group_data_type": "数据类型",
        "tracks.group_none": "不分组",
        "tracks.current_prefix": "当前: ",
        "tracks.buffered_suffix": "  (已缓冲)",
        "tracks.loading_suffix": "  (加载中...)",
        "tracks.ruler": "标尺",
        "tracks.unit_min_cell": "min/格",
        "tracks.unit_s_cell": "s/格",
        "tracks.unit_ms_cell": "ms/格",
        "tracks.minimap": "缩略图",
        "tracks.minimap_hint": "滚轮: 缩放  |  拖拽: 平移",
        "tracks.data_preview": "数据预览",
        "tracks.copy_json": "复制 JSON",
        "tracks.preview_empty": "点击任意轨道上的数据块以查看详情",
        "tracks.rec_suffix": " 条记录  |  ",
        "tracks.record_prefix": "记录 #",
        "tracks.arrival_prefix": "到达: ",
        "tracks.samples": "采样",
        "tracks.raw_summary": "原始摘要 (JSON)"
    })

    readonly property var zhCnColors: ({
        "gray": "灰色",
        "cyan": "青色",
        "green": "绿色",
        "amber": "琥珀色",
        "red": "红色",
        "blue": "蓝色",
        "white": "白色"
    })

    readonly property var zhCnConfigGroups: ({
        "parser": "解析器",
        "simulation": "仿真",
        "algorithm": "算法 (gRPC)"
    })

    readonly property var zhCnConfigFields: ({
        "simulation.feed_mode": "投喂模式",
        "simulation.sim_speed": "仿真倍速",
        "algorithm.mode": "运行模式",
        "algorithm.server_binary": "服务可执行文件",
        "algorithm.endpoint": "服务地址",
        "algorithm.output_prefix": "输出话题前缀"
    })

    readonly property var zhCnConfigOptions: ({
        "Follow Playback": "跟随回放",
        "Fixed Speed": "固定倍速",
        "Managed": "托管",
        "Attach": "附加",
        "managed": "托管",
        "attach": "附加"
    })

    readonly property var zhCnSelectionProps: ({
        "Style": "样式",
        "Position (X, Y)": "位置 (X, Y)",
        "Position (X, Y, Z)": "位置 (X, Y, Z)",
        "Yaw": "偏航角",
        "Euler (R, P, Y)": "欧拉角 (R, P, Y)",
        "Quaternion": "四元数",
        "Circle Radius": "圆半径",
        "Cylinder Radius": "圆柱半径",
        "Cylinder Height": "圆柱高度",
        "Sphere Radius": "球半径",
        "Length": "长度",
        "Line Radius": "线半径",
        "Head Radius": "箭头半径",
        "Robot Radius": "机身半径",
        "Robot Height": "机身高度",
        "Layer": "激光层",
        "Point Index": "点索引",
        "World (X, Y, Z)": "世界坐标 (X, Y, Z)",
        "Local (X, Y, Z)": "局部坐标 (X, Y, Z)",
        "Sync Pose": "同步位姿",
        "Intensity": "强度",
        "Path Count": "路径数量",
        "Total Waypoints": "总航点数",
        "Total Segments": "总线段数",
        "Line Width": "线宽",
        "Show Orientation": "朝向箭头",
        "Path Index": "路径索引",
        "Start (X, Y, Z)": "起点 (X, Y, Z)",
        "End (X, Y, Z)": "终点 (X, Y, Z)",
        "Marker Index": "图元索引",
        "Marker Count": "图元数量",
        "Render Mode": "渲染模式",
        "Alpha": "透明度",
        "Sensor": "传感器",
        "Amplitude": "幅值",
        "Confidence": "置信度",
        "Point Count": "点数",
        "Total Points": "总点数",
        "Bounds Min": "最小边界",
        "Bounds Max": "最大边界",
        "Center": "中心",
        "Radius": "半径",
        "Size": "尺寸",
        "Text": "文本",
        "Vertex Count": "顶点数",
        "Type": "类型"
    })

    function tr(key) {
        if (isZhCn && zhCnCatalog[key] !== undefined) {
            return zhCnCatalog[key]
        }
        if (enCatalog[key] !== undefined) {
            return enCatalog[key]
        }
        return key
    }

    function trFmt(key, args) {
        let result = tr(key)
        const list = args || []
        for (let i = 0; i < list.length; ++i) {
            result = result.replace("{" + i + "}", String(list[i]))
        }
        return result
    }

    function colorLabel(colorName) {
        if (isZhCn && zhCnColors[colorName] !== undefined) {
            return zhCnColors[colorName]
        }
        return colorName || ""
    }

    function topicLabel(topic) {
        if (isZhCn && topic === "None") {
            return "无"
        }
        return topic || ""
    }

    function logTagFilterLabel(tag) {
        if (isZhCn) {
            if (tag === "All") {
                return "全部"
            }
            if (tag === "Tagged") {
                return "已标记"
            }
        }
        return tag || ""
    }

    function configGroupTitle(groupName, fallbackTitle) {
        if (isZhCn && zhCnConfigGroups[groupName] !== undefined) {
            return zhCnConfigGroups[groupName]
        }
        if (groupName === "algorithm" && (!fallbackTitle || fallbackTitle === "algorithm")) {
            return "Algorithm (gRPC)"
        }
        const raw = fallbackTitle || groupName || ""
        if (raw.length > 0 && raw === groupName) {
            return raw.charAt(0).toUpperCase() + raw.slice(1)
        }
        return raw
    }

    readonly property var parserDisplayLabels: ({
        "MultiTofPointsParser": "NAV_binId10",
        "StereoPointsParser": "NAV_binId19",
        "SlamPose3DParser": "PERCEPTOR_slamPose3D",
        "PerceptorLogParser": "PERCEPTOR_normal",
        "RrldrFprintfParser": "RRLDR_fprintf",
        "PointCloudBinParser": "pointcloud.bin",
        "PoseTextParser": "pose.txt",
        "RuntimeLogParser": "runtime.log",
        "DetailsTextParser": "details.txt",
        "MonoImageDirParser": "cam_front/",
        "StereoImageDirParser": "cam_stereo/",
        "MarkerArrayTextParser": "markers.txt"
    })

    function configFieldLabel(groupName, key, fallbackLabel) {
        // 解析器显示其实际匹配的文件/目录名，便于用户直观判断用途
        if (groupName === "parser") {
            if (parserDisplayLabels[key] !== undefined) {
                return parserDisplayLabels[key]
            }
            return fallbackLabel || key || ""
        }
        const fullKey = groupName + "." + key
        if (isZhCn && zhCnConfigFields[fullKey] !== undefined) {
            return zhCnConfigFields[fullKey]
        }
        return fallbackLabel || key || ""
    }

    function configOptionLabel(optVal) {
        if (isZhCn && zhCnConfigOptions[optVal] !== undefined) {
            return zhCnConfigOptions[optVal]
        }
        return optVal || ""
    }

    function selectionPropLabel(label) {
        if (isZhCn && zhCnSelectionProps[label] !== undefined) {
            return zhCnSelectionProps[label]
        }
        return label || ""
    }

    function selectionPropValue(value) {
        if (isZhCn) {
            if (value === "Yes") {
                return "是"
            }
            if (value === "No") {
                return "否"
            }
        }
        return value || ""
    }
}
