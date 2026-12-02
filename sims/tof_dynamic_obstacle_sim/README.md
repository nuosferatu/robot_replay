# `tof_dynamic_obstacle_sim` 独立算法进程

参考 `/home/roborock/code/base_tools_2` 中的 `NezhaDynamicObstacleTofSim`，通过 `robot_replay::algo_sdk` 独立 CMake 子工程将 `libperceptor.a`（Nezha ToF 动态障碍物与楼梯检测算法库）封装为独立 gRPC 算法进程。

## 构建方式

```bash
cmake -S sims/tof_dynamic_obstacle_sim -B build_tof_sim \
  -DBASE_TOOLS_2_DIR=/home/roborock/code/base_tools_2
cmake --build build_tof_sim -j
```

构建产物位于 `build_tof_sim/tof_dynamic_obstacle_sim`（已自动配置 `-no-pie`、OpenCV 3.4.15 与 `3rdparty/runtime` 的 `BUILD_RPATH`）。
