#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
IMAGE_NAME="${IMAGE_NAME:-robot-replay-linux-builder}"
PROXY_URL="${PROXY_URL:-http://127.0.0.1:7892}"
NO_PROXY_LIST="localhost,127.0.0.1"

IMAGE_ONLY=0
OPEN_SHELL=0
SKIP_DAEMON_PROXY=0
BUILD_SH_ARGS=()

show_usage() {
    cat <<'EOF'
Usage: ./docker_build.sh [options]

Options:
  --proxy <url>        代理地址（默认: http://127.0.0.1:7892）
  --image-only         仅配置代理并构建 Docker 镜像，不编译项目
  --shell              构建镜像后进入容器交互式终端
  --no-daemon-proxy    跳过自动检查/配置 Docker daemon 系统代理
  --clean              透传给容器内 ./build.sh（清理旧 build 目录）
  --debug              透传给容器内 ./build.sh
  --release            透传给容器内 ./build.sh
  --no-test            透传给容器内 ./build.sh（跳过 ctest）
  -h, --help           显示帮助信息
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --proxy)
            if [[ $# -lt 2 ]]; then
                echo "[docker_build] Missing value for --proxy" >&2
                exit 1
            fi
            PROXY_URL="$2"
            shift 2
            ;;
        --image-only)
            IMAGE_ONLY=1
            shift
            ;;
        --shell)
            OPEN_SHELL=1
            shift
            ;;
        --no-daemon-proxy)
            SKIP_DAEMON_PROXY=1
            shift
            ;;
        --clean|--debug|--release|--no-test)
            BUILD_SH_ARGS+=("$1")
            shift
            ;;
        -h|--help)
            show_usage
            exit 0
            ;;
        *)
            echo "[docker_build] Unknown option: $1" >&2
            show_usage >&2
            exit 1
            ;;
    esac
done

# 1. 确保 Docker daemon 已配置代理（拉取 FROM ubuntu:22.04 走的是 daemon 网络）
configure_docker_daemon_proxy() {
    local current_http current_https
    current_http="$(docker info --format '{{.HTTPProxy}}' 2>/dev/null || true)"
    current_https="$(docker info --format '{{.HTTPSProxy}}' 2>/dev/null || true)"

    if [[ "${current_http}" == "${PROXY_URL}" && "${current_https}" == "${PROXY_URL}" ]]; then
        echo "[docker_build] Docker daemon proxy already configured: ${PROXY_URL}"
        return 0
    fi

    echo "[docker_build] Configuring Docker daemon proxy -> ${PROXY_URL} (requires sudo)..."
    sudo mkdir -p /etc/systemd/system/docker.service.d
    sudo tee /etc/systemd/system/docker.service.d/http-proxy.conf >/dev/null <<EOF
[Service]
Environment="HTTP_PROXY=${PROXY_URL}"
Environment="HTTPS_PROXY=${PROXY_URL}"
Environment="NO_PROXY=${NO_PROXY_LIST}"
EOF
    sudo systemctl daemon-reload
    sudo systemctl restart docker
    echo "[docker_build] Docker daemon restarted with proxy ${PROXY_URL}."
}

if [[ "${SKIP_DAEMON_PROXY}" -eq 0 ]]; then
    configure_docker_daemon_proxy
fi

# 2. 通过本机代理直接从官方源构建镜像（不使用国内镜像源）
#    使用 --network=host 让容器内构建步骤可以访问宿主机的 127.0.0.1 代理端口
echo "[docker_build] Building Docker image '${IMAGE_NAME}' via proxy ${PROXY_URL}..."
docker build \
    --network=host \
    --build-arg "http_proxy=${PROXY_URL}" \
    --build-arg "https_proxy=${PROXY_URL}" \
    --build-arg "HTTP_PROXY=${PROXY_URL}" \
    --build-arg "HTTPS_PROXY=${PROXY_URL}" \
    --build-arg "no_proxy=${NO_PROXY_LIST}" \
    --build-arg "NO_PROXY=${NO_PROXY_LIST}" \
    -t "${IMAGE_NAME}" \
    "${ROOT_DIR}"

if [[ "${IMAGE_ONLY}" -eq 1 ]]; then
    echo "[docker_build] Image '${IMAGE_NAME}' ready."
    exit 0
fi

DOCKER_RUN_COMMON=(
    docker run --rm
    -u "$(id -u):$(id -g)"
    -e HOME=/tmp
    -e XDG_CONFIG_HOME=/tmp/.config
    -e XDG_CACHE_HOME=/tmp/.cache
    -v "${ROOT_DIR}:/workspace"
    -w /workspace
)

if [[ "${OPEN_SHELL}" -eq 1 ]]; then
    echo "[docker_build] Starting interactive shell in '${IMAGE_NAME}'..."
    exec "${DOCKER_RUN_COMMON[@]}" -it "${IMAGE_NAME}" /bin/bash
fi

# 若检测到宿主机遗留的非容器 CMake 缓存，自动触发 --clean 避免旧 Qt 路径冲突
if [[ -f "${ROOT_DIR}/build/CMakeCache.txt" ]] && ! grep -q "/opt/Qt/" "${ROOT_DIR}/build/CMakeCache.txt"; then
    has_clean=0
    for arg in "${BUILD_SH_ARGS[@]}"; do
        if [[ "${arg}" == "--clean" ]]; then
            has_clean=1
            break
        fi
    done
    if [[ "${has_clean}" -eq 0 ]]; then
        echo "[docker_build] Detected non-container CMake cache in build/, enabling --clean."
        BUILD_SH_ARGS=("--clean" "${BUILD_SH_ARGS[@]}")
    fi
fi

# 3. 在容器内编译 Linux 版本并运行单元测试
echo "[docker_build] Running ./build.sh ${BUILD_SH_ARGS[*]:-} inside '${IMAGE_NAME}'..."
"${DOCKER_RUN_COMMON[@]}" "${IMAGE_NAME}" ./build.sh "${BUILD_SH_ARGS[@]}"

echo "[docker_build] Done. Binary: ${ROOT_DIR}/build/src/app/RobotReplay"
