# Robot Replay Docker 开发环境

参考 `base_tools_2` 的目录结构与工作流，所有 Docker 相关文件统一收口在 `docker/` 目录：

| 路径 | 用途 |
| --- | --- |
| `docker/run.sh`、`docker/docker_run.py` | 交互式容器管理入口（基于 `curses`，支持新建、启动进入与删除容器） |
| `docker/build.sh`、`docker/Dockerfile` | Docker 镜像构建脚本与定义（Ubuntu 22.04 + Qt 6.8.3 + OpenGL/XCB/Mesa） |
| `docker/docker-v<N>.tar.gz` | 带版本号的单文件离线镜像归档（随仓库提交，当前为 `docker-v1.tar.gz`，`./docker/run.sh` 默认自动选择最新版本） |
| `docker/CHANGELOG.md` | 镜像版本变更记录（每次改动镜像须记录版本号、变更日期与变更内容） |

## 1. 创建、进入与维护容器（宿主机执行）

在项目根目录直接执行（默认自动加载 `docker/` 下版本号最高的 `docker-v<N>.tar.gz`）：

```bash
./docker/run.sh

# 指定特定版本号
./docker/run.sh --version v1

# 若镜像归档位于其他路径
./docker/run.sh --image /path/to/docker-v1.tar.gz
```

界面操作说明：
- **New Container**：输入后缀创建新容器（前缀默认 `robot-replay-dev-`，可通过 `ROBOT_REPLAY_DOCKER_CONTAINER` 覆盖），自动完成宿主机 UID/GID 映射、`/workspace/robot_replay` 与 `/workspace/COPY_LOG_HERE` 挂载、X11 转发与 GPU/OpenGL 适配。
- **Start Container**：选择当前镜像对应的容器，自动启动并进入交互式 `bash`。
- **Remove Container**：停止并删除不再需要的容器（按 `Shift+Tab` 可在「当前镜像」与「全部镜像」容器间切换）。

## 2. 构建并打包新版本镜像归档

修改镜像内容时，请递增版本号 `v<N>` 构建并打包，随后在 `docker/CHANGELOG.md` 中补充变更记录：

```bash
# 构建并打包为 docker/docker-v1.tar.gz（新版本请传入 --version v2 等）
./docker/build.sh --version v1

# 如需通过本机代理从官方源构建
./docker/build.sh --version v2 --proxy http://127.0.0.1:7892

# 若本地已有构建好的镜像，仅重新打包为对应版本归档
./docker/build.sh --version v1 --export-only
```

## 3. 容器内编译与运行

进入容器后默认位于 `/workspace/robot_replay`：

```bash
./build.sh
./run.sh
```

## 4. 共享日志目录与渲染/静音适配

- **共享日志目录**：宿主机项目根目录下的 `COPY_LOG_HERE/` 读写挂载到容器内 `/workspace/COPY_LOG_HERE`，并自动设置 `ROBOT_REPLAY_SHARED_LOG_DIR=/workspace/COPY_LOG_HERE` 及 GTK 收藏书签；日志保存在宿主机，删除容器不会丢失。
- **OpenGL / GPU 适配**：
  - 宿主机为 NVIDIA 闭源驱动且已安装 `nvidia-container-toolkit`：自动透传 `--gpus all` 与 `NVIDIA_DRIVER_CAPABILITIES=all`。
  - 宿主机为 NVIDIA 闭源驱动但未安装 `nvidia-container-toolkit`：避免挂载 `/dev/dri` 触发 Mesa nouveau 报错，自动回退 Mesa 软件 OpenGL（`LIBGL_ALWAYS_SOFTWARE=1`）。
  - 宿主机为 Intel/AMD 核显或开源驱动：自动挂载 `/dev/dri` 并同步设备属组 GID。
  - 无 `/dev/dri` 设备时自动回退 `LIBGL_ALWAYS_SOFTWARE=1`。
- **X11 与控制台静音适配**：自动探测 `DISPLAY`（兼容抽象套接字 `@/tmp/.X11-unix/X*`）并放行 `xhost +local:docker`，内置 `QT_X11_NO_MITSHM=1`、`GSETTINGS_BACKEND=memory`、`NO_AT_BRIDGE=1`、`GTK_MODULES=`、`QT_LOGGING_RULES=qt.qpa.theme.dbus.warning=false` 及独立 `XDG_RUNTIME_DIR`。
