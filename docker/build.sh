#!/usr/bin/env bash

set -euo pipefail

readonly PROJECT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
readonly DOCKERFILE="${PROJECT_ROOT}/docker/Dockerfile"

IMAGE_VERSION="${ROBOT_REPLAY_DOCKER_VERSION:-v1}"
IMAGE_NAME="${ROBOT_REPLAY_DOCKER_IMAGE:-}"
ARCHIVE_PATH="${ROBOT_REPLAY_DOCKER_ARCHIVE:-}"
CONTAINER_NAME="${ROBOT_REPLAY_DOCKER_CONTAINER:-robot-replay-dev}"
BASE_IMAGE="${BASE_IMAGE:-}"
QT_VERSION="${QT_VERSION:-}"
APT_MIRROR="${APT_MIRROR:-}"
PIP_INDEX_URL="${PIP_INDEX_URL:-}"
QT_MIRROR="${QT_MIRROR:-}"
PROXY_URL="${PROXY_URL:-}"
NO_PROXY_LIST="${NO_PROXY_LIST:-localhost,127.0.0.1}"

EXPORT_ARCHIVE=1
EXPORT_ONLY=0
CLEAN_PREVIOUS=0
CONFIGURE_DAEMON_PROXY=0

show_usage() {
    cat <<'EOF'
Usage: ./docker/build.sh [options]

构建 Robot Replay Docker 开发镜像，并默认打包为带版本号的单个离线归档文件
（例如 docker/docker-v1.tar.gz），随后可通过 ./docker/run.sh 启动交互式容器管理界面。

Options:
  --version <vN>          镜像版本号（默认: v1，自动推导镜像标签与 docker-vN.tar.gz）
  --image <name>          覆盖镜像标签（默认: robot-replay:ubuntu22.04-<version>）
  --output <path>         覆盖导出的镜像归档路径（默认: docker/docker-<version>.tar.gz）
  --no-export             仅构建镜像，不导出归档文件
  --export-only           跳过构建，直接将本地已有镜像打包为归档文件
  --clean-previous        构建前尝试停止/删除默认同名旧容器并删除旧镜像
  --proxy <url>           构建时通过宿主机代理访问外网（例如 http://127.0.0.1:7892）
  --daemon-proxy          同时将 --proxy 写入 Docker daemon systemd 代理配置（需要 sudo）
  --base-image <image>    覆盖基础镜像（传给 BASE_IMAGE build-arg）
  --qt-version <ver>      覆盖 Qt 版本（传给 QT_VERSION build-arg，默认 6.8.3）
  --apt-mirror <host>     覆盖 Ubuntu apt 镜像源（例如 mirrors.tuna.tsinghua.edu.cn）
  --pip-index-url <url>   覆盖 pip 镜像源（例如 https://pypi.tuna.tsinghua.edu.cn/simple）
  --qt-mirror <url>       覆盖 Qt 镜像源（例如 https://mirrors.tuna.tsinghua.edu.cn/qt）
  -h, --help              显示帮助信息
EOF
}

echo_info() {
    echo "[Docker Build] $1"
}

echo_error() {
    echo "[Docker Build] [ERROR] $1" >&2
}

require_value() {
    if [[ "$2" -lt 2 ]]; then
        echo_error "Missing value for $1"
        exit 1
    fi
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --version)
            require_value "$1" "$#"
            IMAGE_VERSION="$2"
            shift 2
            ;;
        --image)
            require_value "$1" "$#"
            IMAGE_NAME="$2"
            shift 2
            ;;
        --output)
            require_value "$1" "$#"
            ARCHIVE_PATH="$2"
            shift 2
            ;;
        --no-export)
            EXPORT_ARCHIVE=0
            shift
            ;;
        --export-only)
            EXPORT_ONLY=1
            shift
            ;;
        --clean-previous)
            CLEAN_PREVIOUS=1
            shift
            ;;
        --proxy)
            require_value "$1" "$#"
            PROXY_URL="$2"
            shift 2
            ;;
        --daemon-proxy)
            CONFIGURE_DAEMON_PROXY=1
            shift
            ;;
        --base-image)
            require_value "$1" "$#"
            BASE_IMAGE="$2"
            shift 2
            ;;
        --qt-version)
            require_value "$1" "$#"
            QT_VERSION="$2"
            shift 2
            ;;
        --apt-mirror)
            require_value "$1" "$#"
            APT_MIRROR="$2"
            shift 2
            ;;
        --pip-index-url)
            require_value "$1" "$#"
            PIP_INDEX_URL="$2"
            shift 2
            ;;
        --qt-mirror)
            require_value "$1" "$#"
            QT_MIRROR="$2"
            shift 2
            ;;
        -h|--help)
            show_usage
            exit 0
            ;;
        *)
            echo_error "Unknown option: $1"
            show_usage >&2
            exit 1
            ;;
    esac
done

configure_docker_daemon_proxy() {
    if [[ -z "${PROXY_URL}" ]]; then
        echo_error "--daemon-proxy requires --proxy <url> (or PROXY_URL environment variable)."
        exit 1
    fi

    local current_http current_https
    current_http="$(docker info --format '{{.HTTPProxy}}' 2>/dev/null || true)"
    current_https="$(docker info --format '{{.HTTPSProxy}}' 2>/dev/null || true)"

    if [[ "${current_http}" == "${PROXY_URL}" && "${current_https}" == "${PROXY_URL}" ]]; then
        echo_info "Docker daemon proxy already configured: ${PROXY_URL}"
        return 0
    fi

    echo_info "Configuring Docker daemon proxy -> ${PROXY_URL} (requires sudo)..."
    sudo mkdir -p /etc/systemd/system/docker.service.d
    sudo tee /etc/systemd/system/docker.service.d/http-proxy.conf >/dev/null <<EOF
[Service]
Environment="HTTP_PROXY=${PROXY_URL}"
Environment="HTTPS_PROXY=${PROXY_URL}"
Environment="NO_PROXY=${NO_PROXY_LIST}"
EOF
    sudo systemctl daemon-reload
    sudo systemctl restart docker
    echo_info "Docker daemon restarted with proxy ${PROXY_URL}."
}

remove_previous_environment() {
    if docker container inspect "${CONTAINER_NAME}" >/dev/null 2>&1; then
        echo_info "Stopping container: ${CONTAINER_NAME}"
        docker container stop "${CONTAINER_NAME}" >/dev/null
        echo_info "Removing container (unmounted container data will be lost): ${CONTAINER_NAME}"
        docker container rm "${CONTAINER_NAME}" >/dev/null
    fi

    if docker image inspect "${IMAGE_NAME}" >/dev/null 2>&1; then
        echo_info "Removing image: ${IMAGE_NAME}"
        # Do not force removal when other containers still reference this image.
        docker image rm "${IMAGE_NAME}"
    fi
}

export_image_archive() {
    if ! docker image inspect "${IMAGE_NAME}" >/dev/null 2>&1; then
        echo_error "Image '${IMAGE_NAME}' not found in local Docker."
        exit 1
    fi

    mkdir -p "$(dirname "${ARCHIVE_PATH}")"
    local tmp_archive="${ARCHIVE_PATH}.tmp.$$"
    trap 'rm -f "${tmp_archive}"' EXIT

    echo_info "Packaging image '${IMAGE_NAME}' -> ${ARCHIVE_PATH}..."
    docker image save "${IMAGE_NAME}" | gzip -c > "${tmp_archive}"
    mv -f "${tmp_archive}" "${ARCHIVE_PATH}"
    trap - EXIT

    local archive_size
    archive_size="$(du -h "${ARCHIVE_PATH}" | cut -f1)"
    echo_info "Image archive ready: ${ARCHIVE_PATH} (${archive_size})"
    echo_info "Reminder: record version '${IMAGE_VERSION}', date, and changes in docker/CHANGELOG.md."
    echo_info "Launch container manager via: ./docker/run.sh"
}

main() {
    if [[ ! "${IMAGE_VERSION}" =~ ^v[0-9]+$ ]]; then
        echo_error "Invalid --version '${IMAGE_VERSION}'. Expected format: v<number> (e.g. v1, v2)."
        exit 1
    fi

    if [[ -z "${IMAGE_NAME}" ]]; then
        IMAGE_NAME="robot-replay:ubuntu22.04-${IMAGE_VERSION}"
    fi
    if [[ -z "${ARCHIVE_PATH}" ]]; then
        ARCHIVE_PATH="${PROJECT_ROOT}/docker/docker-${IMAGE_VERSION}.tar.gz"
    fi

    if ! command -v docker >/dev/null 2>&1; then
        echo_error "Docker is not installed or is not in PATH."
        exit 1
    fi

    docker info >/dev/null

    if [[ "${EXPORT_ONLY}" -eq 1 ]]; then
        export_image_archive
        exit 0
    fi

    if [[ ! -f "${DOCKERFILE}" ]]; then
        echo_error "Dockerfile not found: ${DOCKERFILE}"
        exit 1
    fi

    if [[ "${CONFIGURE_DAEMON_PROXY}" -eq 1 ]]; then
        configure_docker_daemon_proxy
    fi

    if [[ "${CLEAN_PREVIOUS}" -eq 1 ]]; then
        remove_previous_environment
    fi

    local build_args=(
        --file "${DOCKERFILE}"
        --tag "${IMAGE_NAME}"
        --build-arg "IMAGE_VERSION=${IMAGE_VERSION}"
    )

    if [[ -n "${PROXY_URL}" ]]; then
        build_args+=(
            --network=host
            --build-arg "http_proxy=${PROXY_URL}"
            --build-arg "https_proxy=${PROXY_URL}"
            --build-arg "HTTP_PROXY=${PROXY_URL}"
            --build-arg "HTTPS_PROXY=${PROXY_URL}"
            --build-arg "no_proxy=${NO_PROXY_LIST}"
            --build-arg "NO_PROXY=${NO_PROXY_LIST}"
        )
    fi

    if [[ -n "${BASE_IMAGE}" ]]; then
        build_args+=(--build-arg "BASE_IMAGE=${BASE_IMAGE}")
    fi
    if [[ -n "${QT_VERSION}" ]]; then
        build_args+=(--build-arg "QT_VERSION=${QT_VERSION}")
    fi
    if [[ -n "${APT_MIRROR}" ]]; then
        build_args+=(--build-arg "APT_MIRROR=${APT_MIRROR}")
    fi
    if [[ -n "${PIP_INDEX_URL}" ]]; then
        build_args+=(--build-arg "PIP_INDEX_URL=${PIP_INDEX_URL}")
    fi
    if [[ -n "${QT_MIRROR}" ]]; then
        build_args+=(--build-arg "QT_MIRROR=${QT_MIRROR}")
    fi

    echo_info "Project directory: ${PROJECT_ROOT}"
    echo_info "Building image: ${IMAGE_NAME}"
    docker build "${build_args[@]}" "${PROJECT_ROOT}"
    echo_info "Image built successfully: ${IMAGE_NAME}"

    if [[ "${EXPORT_ARCHIVE}" -eq 1 ]]; then
        export_image_archive
    fi
}

main "$@"
