#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FORCE_BUILD=0
APP_ARGS=()

for arg in "$@"; do
    case "${arg}" in
        --build|-b)
            FORCE_BUILD=1
            ;;
        -h|--help)
            echo "Usage: ./run.sh [--build|-b] [app_args...]"
            exit 0
            ;;
        *)
            APP_ARGS+=("${arg}")
            ;;
    esac
done

# macOS 使用标准 .app Bundle 内的可执行文件，确保系统顶栏应用名与 Dock 图标正确生效
if [[ "$(uname -s)" == "Darwin" ]]; then
    APP_BIN="${ROOT_DIR}/build/src/app/RobotReplay.app/Contents/MacOS/RobotReplay"
else
    APP_BIN="${ROOT_DIR}/build/src/app/RobotReplay"
fi

if [[ "${FORCE_BUILD}" -eq 1 || ! -x "${APP_BIN}" ]]; then
    "${ROOT_DIR}/build.sh" --no-test
fi

echo "[run] Launching ${APP_BIN}..."
if [[ ${#APP_ARGS[@]} -gt 0 ]]; then
    exec "${APP_BIN}" "${APP_ARGS[@]}"
else
    exec "${APP_BIN}"
fi
