# Robot Replay 独立算法进程 CMake SDK (`algo_sdk`)

用于将任意外部第三方算法库（包括含 `-no-pie` 非 PIC 静态库、特定版本 OpenCV 3.4.15、MNN、`3rdparty/runtime` 等复杂依赖的工程）在**独立 CMake 子工程**中编译为符合 Robot Replay 统一 gRPC 协议与接口规范的独立算法进程。

## 核心特点

- **彻底物理隔离**：仅包含纯 C++17 接口头文件（`algo/algo_module.h`）、公共 Protobuf/gRPC 协议（`proto/algo_service.proto`）与通用进程宿主（`AlgoRunner`），**零 Qt6 / 零主程序核心库依赖**。
- **独立编译链接环境**：外部子工程可自由配置 `-no-pie`、`--sysroot`、`RPATH`、OpenCV 3.4.15 或自有工具链，互不干扰主程序构建。
- **统一完整接口**：
  - `IAlgoModule`：覆盖全部 13 种平台数据类型（含 `OccupancyMap3D`、逐图元 RGBA/透明度/四元数、Path 逐轨迹颜色、`frame_id`）。
  - `IAlgoLogger` 注入：第三方 SDK 的 logger（如 `rock_perceptor_set_logger`）直接通过 `EmitLog()` / `Logger()->Log()` 完整回传原始文本，无需在算法侧过滤，交由主工具专用文本解析器动态解析、发布并过滤。
  - `AlgoVirtualClock` 虚拟时钟：由 `AlgoRunner` 随上游 `data_ts_ms` 自动单调推进，可直接喂给 `rock_perceptor_set_chrono`。
  - 完整生命周期保障：`Init()` 早期输出自动缓冲不丢失、`OnStreamReady()` 建流就绪通知、`Flush()` 在流关闭前排空异步多线程 DAG 尾部结果。

## 接入方式

在第三方算法工程的 `CMakeLists.txt` 中直接引入：

```cmake
add_subdirectory(/path/to/robot_replay/algo_sdk ${CMAKE_BINARY_DIR}/robot_replay_algo_sdk)

add_executable(my_algo_server
    my_algo_adapter.cc
    main.cc
)

target_link_libraries(my_algo_server
    PRIVATE
        robot_replay::algo_sdk
        # 链接你的第三方静态库/动态库（如 perceptor, motcpp, scheduler, OpenCV 3.4.15, MNN）
)

# 按需在独立子工程中追加第三方库所需的链接选项（如 -no-pie）
# target_link_options(my_algo_server PRIVATE -no-pie -Wl,--no-as-needed)
```

参考完整可编译示例：`algo_sdk/examples/external_algo_example/`。
