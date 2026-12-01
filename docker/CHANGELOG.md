# Docker 镜像变更记录

每次修改 Docker 镜像（`docker/Dockerfile` 或镜像内预装环境）后，必须递增版本号 `v<N>`，重新打包为 `docker/docker-v<N>.tar.gz`，并在此文档顶部追加记录版本号、变更日期与变更内容。

## v1 (2026-12-01)

- **归档文件**：`docker/docker-v1.tar.gz`
- **镜像标签**：`robot-replay:ubuntu22.04-v1`
- **变更内容**：
  - 初始版本，基于 `ubuntu:22.04` 构建 Linux (x86_64) 编译与运行开发镜像。
  - 安装 C++20 编译工具链（`build-essential`、`cmake`、`ninja-build`、`pkg-config`、`git`、`python3`）。
  - 安装 OpenGL 3.3 Core、X11/XCB（含 `libxcb-cursor0`）、Wayland、Fontconfig 及 Mesa DRI 软件/硬件渲染运行时依赖。
  - 通过 `aqtinstall` 安装官方 Qt `6.8.3` LTS（`linux_gcc_64` + `qtshadertools`），配置 `/opt/Qt` 非 root 读取权限、环境变量与 `ldconfig`。
  - 配置 Git `safe.directory`（`/workspace`、`/workspace/robot_replay`）并设置默认工作目录为 `/workspace/robot_replay`。
