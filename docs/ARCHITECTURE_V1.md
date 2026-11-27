# Robot Replay — V1 架构设计与开发路线图

> **定位**：跨平台桌面端机器人日志回放仿真与大文本错误分析工具。  
> **核心技术栈**：C++20 + Qt 6 (QML 自建极简组件库) + 独立 OpenGL 3.3 Core 渲染视口 + CMake。  
> **最高设计准则**：可读性、结构简洁、高度内聚、可长期维护与状态确定性 > 早期堆砌复杂功能。

---

## 1. 核心架构原则（防后期越改越乱的铁律）

1. **彻底去除“发布/订阅”思维，转向“按需快照渲染”**
   * 不存在“把数据扔出去让下游各自维护缓存”的机制。
   * 渲染层和面板层永远是纯函数视图：给定游标时刻 `t`，查询仓库组装出一份轻量 `Snapshot(t)` 并显示。无论正向播放、倒退、拖动还是反复回看，同一时刻画面 **100% 一致**。
2. **数据只存一份，快照只是轻量引用**
   * 原始大块数据（点云、图像、栅格等）仅以不可变对象存一份（小体量用智能指针驻留内存；数 GB 大文件按文件偏移/分页按需读取 + LRU 缓存）。
   * 不为历史每一帧持久化拷贝全量快照表，而是由各通道有序时间戳索引在查询时瞬间组装 `Snapshot(t)`，避免内存成倍膨胀。
3. **Decay（过期隐藏）基于纯数据时间差**
   * 不使用任何墙钟定时器清空画面。通道是否显示严格取决于：
     `(t - entry.data_ts) <= channel.decay_window`
4. **UI 与业务逻辑彻底物理隔离（单向数据流）**
   * C++ 核心层完全不依赖 Qt Quick / QML。
   * QML 层仅通过极薄的 `ViewModel` 读取状态，通过明确命令（`Seek` / `Step` / `SetFilter`）发回意图；**严禁在 QML 中编写业务判断或持有业务状态**。
   * **窗口外框与顶级系统菜单栏遵循平台原生风格**（例如 macOS 使用系统顶部统一菜单栏、原生应用偏好设置入口及左侧窗口关闭/最小化/最大化按钮）；**窗口内部工作区控件**均基于 `Item / Rectangle / Text / MouseArea` 自建，遵循**传统工业软件美学**：面板贴边以 1px 硬分隔线紧密咬合（无悬浮卡片圆角与多余留白）、紧凑高信息密度、克制的中性灰阶色板（颜色仅表达明确语义）、**严禁在界面或状态栏放置无用装饰性文字**。
5. **AI-Native 双接口设计（命令控制 + 结构化探针）**
   * **UI 操作与 AI 操作走同一条路**：UI 按钮不直接侵入式修改底层状态，而是统一调用 `CommandRegistry` 中注册的自描述命令（含名称、描述、参数结构）。未来接 MCP Server 时，无需模拟鼠标点击，可直接将这些命令零成本映射为 MCP Tools。
   * **结构化数据与状态探针**：核心状态、视口相机、通道元数据、快照摘要及文本过滤结果全部通过 `ProbeRegistry` 以结构化 JSON 形式开放查询，AI 无需截图/OCR 即可精确读取系统状态与数据。
6. **代码风格、语言与模块解耦约定**
   * 遵循 Google C++ 风格，但采用 **4 空格缩进**、**宽松清爽的排版**，且**常量不加 `k` 前缀**（统一使用 `UPPER_SNAKE_CASE`），由仓库根目录 `.clang-format` 统一约束。
   * **界面与注释语言**：UI 界面文案目前统一使用**英文**（暂不做多语言适配）；代码注释尽可能全部使用**中文**，便于长期阅读与维护。
   * 模块间严格通过公开接口通信，严禁跨层或跨模块侵入式访问内部状态。
7. **过程可视化、可调试与简洁回归测试**
   * **内建过程可观测性**：所有核心数据流转（命令执行、双 Buffer 重排与水位线推进、快照组装与 Decay 过滤、播放步进、文本过滤命中）统一写入轻量的环形 `TraceBuffer`，并通过 `ProbeRegistry`（如 `system.trace_events`）与界面内建 `Debug & Probe` 面板实时可视化展示，做到平时免打日志即可看清内部数据结构和流向。
   * **轻量核心单测护航**：每落地一个核心逻辑模块，都在 `tests/` 下配套一个简洁直观的纯 C++ 单元测试并接入 `ctest`，随时一键回归，防止后期迭代失控。
8. **留好 V2 接缝，但 V1 不过度实现**
   * 独立进程算法仿真、共享内存传输、多线路对比、自定义位姿同步模块留好清晰抽象接口，V1 先把**本地多文件回放 + 文本错误分析 + 多轨道可视化**做到稳如磐石。

---

## 2. 总体分层与数据流

```mermaid
flowchart TD
    subgraph Ingestion["1. 数据源与异步加载层 (C++ Core)"]
        Dir["目录扫描器"] --> Parsers["文件级独立解析器 (Text / Binary)"]
        Parsers --> DualBuf["双层滑动重排 Buffer (后备异步加载 + 前台小窗口排序)"]
    end

    subgraph Core["2. 核心数据与回放控制层 (C++ Core, 零 UI 依赖)"]
        Store["Timeline Store (线路 Track -> 通道 Channel -> 有序索引)"]
        TextEngine["大文本日志引擎 (行偏移索引 + 标签提取 + 链式过滤)"]
        Playback["Playback Controller (独立步进策略: 定时 / 极速 / 单步)"]
        Snap["按需快照组装器 + Decay 过滤 + TransformResolver"]
    end

    subgraph Bridge["3. 视图桥接层 (Thin ViewModel)"]
        VM["Qt ViewModel (只读状态暴露 + 命令入口)"]
    end

    subgraph UI["4. 表现层 (Qt 6 QML + OpenGL)"]
        QML["自建 QML 组件体系 (控制条 / 多轨道时间轴 / 文本分析面板)"]
        GL["独立 OpenGL 视口 (多图层 Renderer 自由组合)"]
    end

    DualBuf -->|"推进安全水位线 & 只增写入"| Store
    DualBuf -->|"文本行索引"| TextEngine
    Playback -->|"维护游标 t & 步进查询"| Store
    Store -->|"Snapshot(t)"| Snap
    Snap -->|"零拷贝 C++ 直传"| GL
    Store --> VM
    TextEngine --> VM
    Playback --> VM
    VM -->|"单向状态绑定"| QML
    QML -->|"用户意图 Command"| VM
    VM -->|"Seek / Step / Filter"| Playback
    VM -->|"过滤与定位"| TextEngine
```

---

## 3. 核心模块设计

### 3.1 统一轻量记录模型（天然支撑多轨道与跨轨道连线）
无论来自二进制传感器日志、纯文本日志，还是未来 V2 的独立算法进程，进入仓库的每一条记录都携带统一、极轻量的元数据 `RecordMeta`：

| 字段 | 含义与作用 |
| :--- | :--- |
| `channel_id` | 所属通道（如点云、位姿、图像、栅格、Marker、文本日志等） |
| `data_ts` | **数据逻辑时间戳**（数据真实产生/对应的物理时间，唯一主时间尺度） |
| `arrival_ts` | **到达/记录时间戳**（本地日志默认同 `data_ts` 或外层包头时间；未来算法输出为实际到达播放器的时间） |
| `frame_id` | 可选的帧号/关联键（用于跨轨道按帧 ID 匹配追踪） |
| `payload_ref` | 数据载荷句柄（指向内存不可变对象或磁盘文件偏移分页块，真实数据全局仅存一份） |

> 仅凭 `data_ts`、`arrival_ts`、`frame_id` 这 3 个轻量字段，数据仓库天然支持在**“按逻辑时间对齐看”**与**“按真实到达时间错开看”**之间一键切换，并支持跨轨道因果折线匹配，后期完全无需改动底层数据结构。

### 3.2 目录加载与双层滑动重排 Buffer
* **文件级解析器抽象 (`IFileParser`)**：每个日志文件对应一个独立的解析器实例（支持文本/二进制、单文件产出一到多个通道）。后续新增日志格式只需新增一个解析器并注册，互不干扰。
* **异步双层 Buffer 水位线机制**：
  * **后台后备 Buffer**：在工作线程顺序异步读取和解析大文件（避免阻塞 UI）。
  * **前台小容量可播 Buffer**：满载后按时间戳排序，推进全局安全水位线 `ready_until`。当播放消耗到阈值（如 80%）时，将后备 Buffer 补充进来重新排序，自然消化文件尾部或跨文件的小幅乱序。
  * **大文件内存友好**：对于数 GB 的二进制或文本文件，元数据索引常驻，大块 Payload 支持按需从文件偏移加载（带固定上限的 LRU 缓存）。

### 3.3 独立播放控制器（Playback Controller）
播放控制器完全独立于 UI 和渲染器，仅维护游标 `t` 与**步进策略 (`IStepStrategy`)**：
* **定时间隔模式**：按设定倍速或固定步长（如每 tick 推进 `100ms`）向前推进。
* **极速模式**：不等待墙钟间隔，每完成一次渲染/处理立即推进到下一批或下一帧。
* **单步模式（初期必做）**：
  * **全局单步**：跳到所有启用通道中严格大于（或小于）当前 `t` 的最近一条数据时间。
  * **按类型单步**：指定某一通道（如“下一帧点云”、“下一条位姿”、“下一条 ERROR 日志”），直接从该通道有序索引定位下一条时间戳并驱动全局快照同步更新。

### 3.4 独立 OpenGL 视口与极简坐标变换
* **独立嵌入**：通过 Qt 6 的 OpenGL 渲染桥接在 QML 布局中开辟纯 C++ OpenGL 3.3 Core 视口，QML 绝不触碰点云、图像、栅格等大数据。
* **图层 Renderer 插件化**：点云、位姿、图像、栅格、Marker 各自实现极简的 `ILayerRenderer::render(const Snapshot&, const TransformResolver&)`，支持自由开关与任意组合显示。
* **极简坐标变换 (`ITransformResolver`)**：
  * `base_link` 模式：直接按数据原始坐标绘制。
  * `map` 模式：直接读取当前 `Snapshot(t)` 中保留的最近一帧 Pose 做矩阵变换（零 TF 树复杂度）。
  * *V2 接缝*：未来可插拔接入自定义的“位姿同步小模块”，通过开关切换。

### 3.5 超大纯文本日志错误分析引擎
专为几百 MB ~ 数 GB 的行式纯文本日志设计，与回放共享时间轴：
* **零膨胀行索引**：后台扫一遍大文件，仅记录每行的**字节偏移量、时间戳、日志级别（INFO/WARN/ERROR）、预设标签位（如 `dispatch` / `broadcast` / `bug`）**，正文仅在屏幕可见行范围内按需读取（虚拟滚动）。
* **多级链式过滤器（Filter Pipeline）**：
  * 支持将过滤条件像管道一样叠加：例如 `Level == ERROR` → `包含函数/模块名 X` → `排除已知噪音词 Y` → `正则匹配 Z`。
  * 每一级过滤都可独立开关、增删、保存为常用过滤预设。
* **双向时间轴联动**：点击文本日志里的任意一条错误，立即触发 `Seek(log.data_ts)`，OpenGL 视口与多轨道时间轴瞬间定格到出错那一毫秒的现场快照。

### 3.6 视频剪辑式多轨道时间轴与因果连线
* **独立轨道视图**：每个启用的通道独占一行轨道，清晰标示每条数据在时间轴上的出现位置（离散刻度/区间块），支持平滑缩放时间标尺（小时 → 秒 → 毫秒）与拖拽平移。
* **时间基准切换**：支持轨道横轴在 `data_ts`（逻辑对齐视图）与 `arrival_ts`（到达时序视图）之间切换。
* **跨轨道关联折线（Trace Linking）**：用户可选中两条或多条轨道，指定匹配规则（**按 `data_ts` 匹配** 或 **按 `frame_id` 匹配**），在轨道之间绘制连线/折线，直观还原一条数据从输入到各环节处理的完整流向与错位延迟。

### 3.7 自建 QML 基础组件体系（Design System）
从第一天起建立极简、自洽的 UI 积木，避免后期样式混乱：
* **`Theme.qml`（单一设计变量源）**：统一管理色板（深色工程风为主）、字号、圆角、间距、边框、层级。
* **V1 核心基础原子件（全部由基础图元自建，不依赖 Qt Controls 默认样式）**：
  * `AppButton`（普通/图标/高亮态按钮）
  * `AppToggle`（自定义图标开关，替代传统 Checkbox）
  * `AppDropdown`（按钮 + 自定义弹出矩形面板，替代系统 ComboBox）
  * `AppStatusStrip`（自定义轻量状态信息发布条，替代原生 StatusBar）
  * `AppPanel / AppSplitView`（可折叠、可调整比例的自洽面板容器）
  * `AppFilterChip`（链式过滤条件标签胶囊）
  * `AppTimelineView`（自定义多轨道标尺、缩略分布与游标滑块）

---

## 4. 推荐工程目录结构

目录层级严格对应架构分层，保证任何人打开仓库 3 分钟内就能看懂全貌：

```text
robot_replay/
├── CMakeLists.txt
├── docs/
│   └── ARCHITECTURE_V1.md
├── src/
│   ├── core/                     # 纯 C++，零 Qt Quick / OpenGL 依赖（可独立写单元测试）
│   │   ├── model/                # RecordMeta, PayloadRef, Snapshot, ChannelDesc
│   │   ├── storage/              # TimelineStore, DualBufferSorter, PagedFileCache
│   │   ├── parsers/              # IFileParser 及各独立文件解析器实现
│   │   ├── playback/             # PlaybackController & StepStrategies (定时/极速/单步)
│   │   ├── transform/            # ITransformResolver (极简最新 Pose / 预留同步扩展)
│   │   └── textlog/              # LineIndex, TagExtractor, FilterPipeline
│   ├── render/                   # 独立 OpenGL 渲染层（只读 Snapshot）
│   │   ├── GlViewportItem.*      # 嵌入 QML 的 OpenGL 视口桥接
│   │   ├── CameraController.*    # 2D/3D 相机交互（旋转/平移/缩放）
│   │   └── layers/               # PointCloud, Pose, Image, Grid, Marker 独立 Renderer
│   ├── app/                      # 极薄的 Qt ViewModel 桥接层
│   │   ├── PlaybackViewModel.*
│   │   ├── TimelineViewModel.*
│   │   ├── TextLogViewModel.*
│   │   └── main.cpp
│   └── ui/                       # 纯 QML 界面层（严禁写业务逻辑）
│       ├── theme/                # Theme.qml (全局颜色/字号/间距)
│       ├── components/           # 自建基础原子控件 (AppButton/AppToggle/AppDropdown...)
│       └── views/                # 主窗口、播放控制栏、多轨道时间轴、文本分析面板、图层配置
└── tests/                        # 核心层单元测试（重点覆盖排序 Buffer、Snapshot、Decay、单步与过滤）
```

---

## 5. V1 分阶段开发路线图（Milestones）

每个阶段都是一个**可编译、可运行、可直观验证**的闭环，先打牢地基再往上叠功能：

### M0：工程骨架与 UI/渲染双通道跑通
- [x] 搭建跨平台 CMake + Qt 6 (QML) 工程框架与上述目录结构（含 `.clang-format` 4 空格 Google 风格配置）。
- [x] 落地 AI-Native 双接口骨架（`CommandRegistry` 自描述命令注册表 + `ProbeRegistry` 结构化只读探针 + `AppController` 统一入口）。
- [x] 落地 `Theme.qml` 与首批核心自建基础件（`AppButton`、`AppToggle`、`AppDropdown`、`AppStatusStrip`、`AppPanel`）。
- [x] 跑通“QML 布局中嵌入独立 OpenGL 3.3 Core 视口（可控轨道相机 + 参考网格 + RGB 坐标轴）”，并通过 C++ 单元测试验证核心命令/探针闭环。

### M1：核心数据仓库、双 Buffer 加载与基础播放闭环
- [x] 实现统一轻量数据模型（`DataRecord` 毫秒级逻辑/到达双时间戳、`TopicSlice` 同毫秒多条保留、按需 `WorldSnapshot` 与纯时间差 Decay 过滤）。
- [x] 实现 `IFileParser` 文件级解析器接口、二进制点云/位姿文本/分发运行日志三类解析器、模拟数据生成器与双层滑动重排 Buffer（80% 补排纠正局部乱序，选目录不预加载、Stop 彻底清缓存）。
- [x] 实现独立 `PlaybackController`（定时倍速、极速 `MAX`、全局与按类型单步、低频实际速度统计）及 OpenGL 点云/位姿箭头渲染与显式 Pose 同步变换。
- [x] 落地工业风顶部目录栏、底部交互时间轴（`AppTimelineSlider`）、独立自洽速度控制器（`AppSpeedController`）、左侧可折叠渲染器配置列表与右侧多停靠窗口（`LOGS` + `DEBUG & PROBE`），并通过 `m1_engine_test` 等全量回归测试。

### M2：核心 2D/3D 数据类型 OpenGL 可视化
- [ ] 实现 `TransformResolver`（`base_link` / `map` 一键切换）。
- [ ] 依次落地基础图层 Renderer：**位姿（Pose）→ 点云（PointCloud）→ Marker / 栅格（Grid）→ 图像（Image）**。
- [ ] 实现侧边图层面板：支持任意开关图层、配置各通道 Decay 窗口、自由组合回放。

### M3：超大纯文本日志错误分析与回放联动
- [ ] 实现大文件行偏移异步索引 + 虚拟滚动视图（验证 GB 级日志文件秒开、滚动流畅）。
- [ ] 实现关键信息提取（`ERROR / WARN / BUG / dispatch / broadcast` 等可配置标签）与**链式叠加过滤器**。
- [ ] 打通双向联动：点日志行 → 全局 `Seek(t)` 定位现场快照；拖动回放游标 → 文本面板可选择跟随滚动到当前时刻附近日志。

### M4：视频剪辑式多轨道时间轴与跨轨道连线
- [ ] 实现自定义多轨道时间轴组件：每通道独立一行、显示数据分布刻度、支持平滑时间尺缩放与水位线加载进度指示。
- [ ] 支持时间轴横轴在 `data_ts` / `arrival_ts` 之间切换。
- [ ] 实现“选中两条轨道 → 按时间戳或帧 ID 自动匹配 → 绘制跨轨道追踪折线”。

### M5：稳定性打磨与大文件内存治理
- [ ] 引入磁盘分页/按需加载 + LRU 缓存上限，压测多 GB 日志长时间拖动、快速单步、反复回看的内存占用与帧率。
- [ ] 完善跨平台编译验证（macOS / Linux / Windows）、快捷键与布局持久化。

---

## 6. V2 后续演进方向（架构已预留接缝，V1 暂不开发）
* **自定义调色盘组件**：目前各类渲染器（Grid / Axes / PointCloud / Pose）的颜色均通过预设工业色下拉列表选择，后续补充自建自定义调色盘（Color Picker）组件支持任意 RGB 选色。
* **独立进程算法适配器**：基于统一写入接口新增“算法输出线路”，引入“推演前沿 vs 观看游标”隔离重入，大数据通道演进为控制面 IPC + 共享内存数据面。
* **算法仿真速率/限频模拟**：在播放策略层扩展限频与处理耗时模拟。
* **自定义位姿同步小模块**：在 `ITransformResolver` 后挂载可选同步策略。
