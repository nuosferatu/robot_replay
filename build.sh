#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
BUILD_TYPE="RelWithDebInfo"
RUN_TESTS=1
CLEAN_BUILD=0

for arg in "$@"; do
    case "${arg}" in
        --clean)
            CLEAN_BUILD=1
            ;;
        --debug)
            BUILD_TYPE="Debug"
            ;;
        --release)
            BUILD_TYPE="Release"
            ;;
        --no-test)
            RUN_TESTS=0
            ;;
        -h|--help)
            echo "Usage: ./build.sh [--clean] [--debug|--release] [--no-test]"
            exit 0
            ;;
        *)
            echo "Unknown option: ${arg}"
            echo "Usage: ./build.sh [--clean] [--debug|--release] [--no-test]"
            exit 1
            ;;
    esac
done

if [[ "${CLEAN_BUILD}" -eq 1 ]]; then
    echo "[build] Cleaning ${BUILD_DIR}..."
    rm -rf "${BUILD_DIR}"
fi

echo "[build] Configuring (${BUILD_TYPE})..."
cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"

echo "[build] Compiling..."
cmake --build "${BUILD_DIR}" --parallel

if [[ "${RUN_TESTS}" -eq 1 ]]; then
    echo "[build] Running unit tests..."
    ctest --test-dir "${BUILD_DIR}" --output-on-failure
fi

echo "[build] Done."
