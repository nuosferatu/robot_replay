#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
IMAGE_NAME="${IMAGE_NAME:-robot-replay-linux-builder}"
CONTAINER_NAME="${CONTAINER_NAME:-robot-replay-dev}"
RECREATE=0

show_usage() {
    cat <<'EOF'
Usage: ./docker_create_container.sh [options]

创建并启动常驻 Linux 开发容器（默认绑定当前工作区、宿主机用户/属组、X11 与 OpenGL /dev/dri），
创建完成后不自动进入，由用户手动 docker exec 进入操作。

Options:
  --name <name>     容器名称（默认: robot-replay-dev）
  --image <image>   使用的镜像名（默认: robot-replay-linux-builder）
  --recreate        若同名容器已存在，先删除再重新创建
  -h, --help        显示帮助信息
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --name)
            if [[ $# -lt 2 ]]; then
                echo "[docker_container] Missing value for --name" >&2
                exit 1
            fi
            CONTAINER_NAME="$2"
            shift 2
            ;;
        --image)
            if [[ $# -lt 2 ]]; then
                echo "[docker_container] Missing value for --image" >&2
                exit 1
            fi
            IMAGE_NAME="$2"
            shift 2
            ;;
        --recreate)
            RECREATE=1
            shift
            ;;
        -h|--help)
            show_usage
            exit 0
            ;;
        *)
            echo "[docker_container] Unknown option: $1" >&2
            show_usage >&2
            exit 1
            ;;
    esac
done

# 1. 检查镜像是否存在
if ! docker image inspect "${IMAGE_NAME}" >/dev/null 2>&1; then
    echo "[docker_container] Image '${IMAGE_NAME}' not found. Please build it first (e.g. ./docker_build.sh --image-only)." >&2
    exit 1
fi

# 2. 处理同名容器已存在的情况
if docker container inspect "${CONTAINER_NAME}" >/dev/null 2>&1; then
    if [[ "${RECREATE}" -eq 1 ]]; then
        echo "[docker_container] Removing existing container '${CONTAINER_NAME}'..."
        docker rm -f "${CONTAINER_NAME}" >/dev/null
    else
        status="$(docker inspect -f '{{.State.Status}}' "${CONTAINER_NAME}")"
        if [[ "${status}" == "running" ]]; then
            echo "[docker_container] Container '${CONTAINER_NAME}' is already running."
        else
            echo "[docker_container] Starting existing container '${CONTAINER_NAME}'..."
            docker start "${CONTAINER_NAME}" >/dev/null
        fi
        echo "[docker_container] Use '--recreate' to rebuild the container, or enter it via:"
        echo "  docker exec -it ${CONTAINER_NAME} bash"
        exit 0
    fi
fi

# 3. 收集宿主机用户信息与设备属组映射，并确保 COPY_LOG_HERE 共享日志目录存在
HOST_UID="$(id -u)"
HOST_GID="$(id -g)"
HOST_USER="$(id -un)"
HOST_GROUP="$(id -gn)"
if [[ "${HOST_UID}" -eq 0 ]]; then
    CONTAINER_HOME="/root"
else
    CONTAINER_HOME="/home/${HOST_USER}"
fi

SHARED_LOG_DIR="${ROOT_DIR}/COPY_LOG_HERE"
mkdir -p "${SHARED_LOG_DIR}"

DOCKER_ARGS=(
    --name "${CONTAINER_NAME}"
    --network=host
    -u "${HOST_UID}:${HOST_GID}"
    -e "HOME=${CONTAINER_HOME}"
    -e "XDG_CONFIG_HOME=${CONTAINER_HOME}/.config"
    -e "XDG_CACHE_HOME=${CONTAINER_HOME}/.cache"
    -e XDG_RUNTIME_DIR=/tmp/runtime-dir
    -e ROBOT_REPLAY_SHARED_LOG_DIR=/workspace/COPY_LOG_HERE
    -v "${ROOT_DIR}:/workspace"
    -v "${SHARED_LOG_DIR}:/workspace/COPY_LOG_HERE"
    -w /workspace
)

# 绑定 X11（用于容器内直接运行 ./run.sh 图形界面；--network=host 同时支持抽象套接字 @/tmp/.X11-unix/X*）
TARGET_DISPLAY="${DISPLAY:-}"
if [[ -z "${TARGET_DISPLAY}" ]]; then
    abstract_x="$(grep -oE '@/tmp/\.X11-unix/X[0-9]+' /proc/net/unix 2>/dev/null | head -n1 || true)"
    if [[ -n "${abstract_x}" ]]; then
        TARGET_DISPLAY=":${abstract_x##*X}"
    elif [[ -S /tmp/.X11-unix/X0 ]]; then
        TARGET_DISPLAY=":0"
    fi
fi

if [[ -n "${TARGET_DISPLAY}" ]]; then
    if command -v xhost >/dev/null 2>&1; then
        DISPLAY="${TARGET_DISPLAY}" xhost +local:docker >/dev/null 2>&1 || true
    fi
    DOCKER_ARGS+=(
        -e "DISPLAY=${TARGET_DISPLAY}"
        -e QT_X11_NO_MITSHM=1
        -e GSETTINGS_BACKEND=memory
        -e NO_AT_BRIDGE=1
        -e GTK_MODULES=
        -e QT_LOGGING_RULES=qt.qpa.theme.dbus.warning=false
        -v /tmp/.X11-unix:/tmp/.X11-unix:rw
    )
    HOST_XAUTH="${XAUTHORITY:-}"
    if [[ -n "${HOST_XAUTH}" && -r "${HOST_XAUTH}" ]]; then
        DOCKER_ARGS+=(
            -e "XAUTHORITY=${HOST_XAUTH}"
            -v "${HOST_XAUTH}:${HOST_XAUTH}:ro"
        )
    fi
    echo "[docker_container] X11 forwarding enabled (DISPLAY=${TARGET_DISPLAY})."
else
    echo "[docker_container] Warning: DISPLAY not set and no X11 socket found; X11 forwarding skipped."
fi

# 绑定 OpenGL / GPU：
# - 宿主机是 NVIDIA 闭源驱动且 Docker 已装 nvidia-container-toolkit：透传 --gpus all 启用硬件加速；
# - 宿主机是 NVIDIA 闭源驱动但未装 nvidia-container-toolkit：避免挂载 /dev/dri 触发 Mesa nouveau 报错，自动回退 Mesa llvmpipe 软件 OpenGL；
# - 宿主机是 Intel/AMD 核显或开源驱动：挂载 /dev/dri 并附加设备属组 GID。
EXTRA_GROUP_SPECS=()
HAS_NVIDIA_HOST=0
if command -v nvidia-smi >/dev/null 2>&1 && nvidia-smi >/dev/null 2>&1; then
    HAS_NVIDIA_HOST=1
fi

HAS_NVIDIA_DOCKER=0
if [[ "${HAS_NVIDIA_HOST}" -eq 1 ]] && docker info --format '{{.Runtimes}}' 2>/dev/null | grep -q "nvidia"; then
    HAS_NVIDIA_DOCKER=1
fi

if [[ "${HAS_NVIDIA_DOCKER}" -eq 1 ]]; then
    DOCKER_ARGS+=(
        --gpus all
        -e NVIDIA_DRIVER_CAPABILITIES=all
    )
    echo "[docker_container] NVIDIA GPU passthrough enabled (--gpus all)."
elif [[ "${HAS_NVIDIA_HOST}" -eq 1 ]]; then
    DOCKER_ARGS+=(
        -e LIBGL_ALWAYS_SOFTWARE=1
    )
    echo "[docker_container] Host uses NVIDIA driver without nvidia-container-toolkit; using Mesa software OpenGL (LIBGL_ALWAYS_SOFTWARE=1)."
    echo "[docker_container] Tip: install nvidia-container-toolkit to enable hardware RTX OpenGL inside Docker."
elif [[ -d /dev/dri ]]; then
    DOCKER_ARGS+=(--device /dev/dri:/dev/dri)
    while IFS= read -r gid; do
        if [[ -n "${gid}" ]]; then
            DOCKER_ARGS+=(--group-add "${gid}")
            gname="$(getent group "${gid}" | cut -d: -f1 || true)"
            if [[ -z "${gname}" ]]; then
                gname="dri_${gid}"
            fi
            EXTRA_GROUP_SPECS+=("${gid}:${gname}")
        fi
    done < <(stat -c '%g' /dev/dri/* 2>/dev/null | sort -u)
    echo "[docker_container] OpenGL DRI device /dev/dri attached."
else
    DOCKER_ARGS+=(
        -e LIBGL_ALWAYS_SOFTWARE=1
    )
    echo "[docker_container] Warning: /dev/dri not found; using Mesa software OpenGL (llvmpipe)."
fi

# 4. 创建并启动常驻后台容器
echo "[docker_container] Creating container '${CONTAINER_NAME}' from '${IMAGE_NAME}'..."
docker run -d \
    "${DOCKER_ARGS[@]}" \
    "${IMAGE_NAME}" \
    sh -c 'mkdir -p /tmp/runtime-dir && chmod 700 /tmp/runtime-dir && exec sleep infinity' >/dev/null

# 5. 在容器内同步创建与宿主机一致的 UID/GID 与属组名，消除 "I have no name!" 与 groups 报错
if [[ "${HOST_UID}" -ne 0 ]]; then
    echo "[docker_container] Syncing user '${HOST_USER}' (${HOST_UID}:${HOST_GID}) and groups inside container..."
    docker exec -i -u 0 "${CONTAINER_NAME}" bash -s -- \
        "${HOST_USER}" "${HOST_UID}" "${HOST_GID}" "${HOST_GROUP}" "${CONTAINER_HOME}" "${EXTRA_GROUP_SPECS[@]}" <<'EOF'
set -euo pipefail

host_user="$1"
host_uid="$2"
host_gid="$3"
host_group="$4"
container_home="$5"
shift 5

ensure_group() {
    local gid="$1"
    local name="$2"
    if getent group "${gid}" >/dev/null 2>&1; then
        return 0
    fi
    if getent group "${name}" >/dev/null 2>&1; then
        name="${name}_host_${gid}"
    fi
    groupadd -g "${gid}" "${name}"
}

ensure_group "${host_gid}" "${host_group}"

extra_group_names=()
for spec in "$@"; do
    gid="${spec%%:*}"
    gname="${spec#*:}"
    ensure_group "${gid}" "${gname}"
    resolved_name="$(getent group "${gid}" | cut -d: -f1)"
    if [[ -n "${resolved_name}" && "${gid}" != "${host_gid}" ]]; then
        extra_group_names+=("${resolved_name}")
    fi
done

if ! getent passwd "${host_uid}" >/dev/null 2>&1; then
    target_user="${host_user}"
    if getent passwd "${target_user}" >/dev/null 2>&1; then
        target_user="user_${host_uid}"
    fi
    useradd -M -u "${host_uid}" -g "${host_gid}" -d "${container_home}" -s /bin/bash "${target_user}"
fi

actual_user="$(getent passwd "${host_uid}" | cut -d: -f1)"
if [[ ${#extra_group_names[@]} -gt 0 ]]; then
    for gname in "${extra_group_names[@]}"; do
        usermod -aG "${gname}" "${actual_user}"
    done
fi

mkdir -p "${container_home}/.config" "${container_home}/.cache"
if [[ -d /etc/skel ]]; then
    cp -rn /etc/skel/. "${container_home}/" 2>/dev/null || true
fi
chown -R "${host_uid}:${host_gid}" "${container_home}"
if [[ -d /opt/Qt ]]; then
    chmod -R a+rX /opt/Qt
fi
EOF
fi

VERIFIED_ID="$(docker exec "${CONTAINER_NAME}" id)"
echo "[docker_container] Container '${CONTAINER_NAME}' is ready."
echo "  Workspace : ${ROOT_DIR} -> /workspace"
echo "  SharedLog : ${SHARED_LOG_DIR} -> /workspace/COPY_LOG_HERE"
echo "  Identity  : ${VERIFIED_ID}"
echo "  Home      : ${CONTAINER_HOME}"
echo "  Enter via : docker exec -it ${CONTAINER_NAME} bash"
