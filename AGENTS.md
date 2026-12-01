# Robot Replay 项目开发规则

## Docker 镜像版本与维护规则

1. **镜像归档命名与版本管理**
   - 离线镜像归档统一存放在 `docker/` 目录，并带有明确版本号：`docker/docker-v<N>.tar.gz`（如 `docker/docker-v1.tar.gz`），对应镜像标签为 `robot-replay:ubuntu22.04-v<N>`。
   - **禁止**在 `.gitignore` 中忽略 `docker/docker-v*.tar.gz`，镜像归档需随仓库提交上传；但须保持在 `.dockerignore` 中排除 `docker/*.tar.gz` 与 `docker/*.tar`，避免 `docker build` 传输超大构建上下文。
2. **镜像变更必记变更日志**
   - **每次改动 Docker 镜像**（修改 `docker/Dockerfile` 或更新镜像内预装软件/环境）时，必须：
     1. 递增镜像版本号 `v<N>`（如 `v1` -> `v2`），并执行 `./docker/build.sh --version v<N>` 重新构建并打包为 `docker/docker-v<N>.tar.gz`（按需清理旧版归档并同步更新 `docker/build.sh` 中的默认版本号）。
     2. 在 `docker/CHANGELOG.md` 顶部补充新版本条目，明确记录：**版本号**、**变更日期（`YYYY-MM-DD`）**、**归档文件与镜像标签**、**具体变更内容**。
3. **保留容器渲染、静音与共享日志目录适配**
   - 修改 `docker/docker_run.py` 时，必须保留以下运行时修复：
     - X11 `DISPLAY` 自动探测（兼容抽象套接字 `@/tmp/.X11-unix/X*`）、`xhost +local:docker` 与只读 `XAUTHORITY` 挂载；
     - OpenGL / GPU 四分支适配（NVIDIA + `nvidia-container-toolkit` 启用 `--gpus all`；NVIDIA 无 toolkit 不挂载 `/dev/dri` 并回退 `LIBGL_ALWAYS_SOFTWARE=1`；Intel/AMD 挂载 `/dev/dri` 并同步设备属组 GID；无 DRI 回退 `LIBGL_ALWAYS_SOFTWARE=1`）；
     - 控制台静音与渲染稳定环境变量：`QT_X11_NO_MITSHM=1`、`GSETTINGS_BACKEND=memory`、`NO_AT_BRIDGE=1`、`GTK_MODULES=`、`QT_LOGGING_RULES=qt.qpa.theme.dbus.warning=false` 与 `0700` 权限的 `XDG_RUNTIME_DIR`；
     - 宿主机 `COPY_LOG_HERE/` 读写挂载到 `/workspace/COPY_LOG_HERE`，同步设置 `ROBOT_REPLAY_SHARED_LOG_DIR=/workspace/COPY_LOG_HERE` 与 GTK 收藏书签。
