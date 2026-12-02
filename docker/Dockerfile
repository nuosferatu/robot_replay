# Robot Replay — Linux (x86_64) 编译与运行开发镜像
# 基于 Ubuntu 22.04 LTS（glibc 2.35），兼容 Ubuntu 22.04 及更高版本 Linux；
# 通过 aqtinstall 安装官方 Qt 6.8 LTS，满足项目 C++20 + Qt >= 6.5 + OpenGL 3.3 Core 要求。

ARG BASE_IMAGE=ubuntu:22.04
FROM ${BASE_IMAGE}

ARG DEBIAN_FRONTEND=noninteractive
ARG QT_VERSION=6.8.3
ARG QT_ARCH=linux_gcc_64
# 国内构建可按需通过 --build-arg 加速 apt / pip / Qt 下载，例如：
# --build-arg BASE_IMAGE=docker.m.daocloud.io/library/ubuntu:22.04
# --build-arg APT_MIRROR=mirrors.tuna.tsinghua.edu.cn
# --build-arg PIP_INDEX_URL=https://pypi.tuna.tsinghua.edu.cn/simple
# --build-arg QT_MIRROR=https://mirrors.tuna.tsinghua.edu.cn/qt
ARG APT_MIRROR=""
ARG PIP_INDEX_URL=""
ARG QT_MIRROR=""

ENV LANG=C.UTF-8 \
    LC_ALL=C.UTF-8

# 1. C++20 工具链、CMake/Ninja 构建工具、OpenGL/XCB/Wayland 编译与运行依赖
RUN set -eux; \
    if [ -n "${APT_MIRROR}" ]; then \
        sed -i "s|http://archive.ubuntu.com|http://${APT_MIRROR}|g; s|http://security.ubuntu.com|http://${APT_MIRROR}|g" /etc/apt/sources.list; \
    fi; \
    apt-get update && apt-get install -y --no-install-recommends \
    # C++20 编译器与基础构建工具
    build-essential \
    cmake \
    ninja-build \
    pkg-config \
    git \
    ca-certificates \
    # 独立进程算法桥接所需的 Protobuf / gRPC 工具与开发库
    libgrpc++-dev \
    libprotobuf-dev \
    protobuf-compiler \
    protobuf-compiler-grpc \
    # 安装 Qt6 官方二进制所需工具（同时支持运行 scripts/generate_sample_data.py）
    python3 \
    python3-pip \
    p7zip-full \
    # OpenGL 3.3 Core 与 Qt6Gui 编译/链接开发库
    libgl1-mesa-dev \
    libegl1-mesa-dev \
    libglu1-mesa-dev \
    libopengl-dev \
    libvulkan-dev \
    libxkbcommon-dev \
    libxkbcommon-x11-dev \
    # GNOME 原生标题栏与可折叠菜单（GTK3 + X11 + 主题/图标/SVG 渲染）
    libgtk-3-dev \
    libx11-dev \
    yaru-theme-gtk \
    yaru-theme-icon \
    adwaita-icon-theme \
    librsvg2-common \
    # Qt6 Linux X11/XCB 与 Wayland 运行时依赖（Qt 6.5+ 必需 libxcb-cursor0）
    libxcb-cursor0 \
    libxcb-glx0 \
    libxcb-icccm4 \
    libxcb-image0 \
    libxcb-keysyms1 \
    libxcb-randr0 \
    libxcb-render0 \
    libxcb-render-util0 \
    libxcb-shape0 \
    libxcb-shm0 \
    libxcb-sync1 \
    libxcb-util1 \
    libxcb-xfixes0 \
    libxcb-xinerama0 \
    libxcb-xkb1 \
    libx11-xcb1 \
    libxi6 \
    libxrender1 \
    libwayland-client0 \
    libwayland-cursor0 \
    libwayland-egl1 \
    # 字体、软件 OpenGL 渲染及 Qt6 核心运行时库（支持 ctest / ui_menu_test 无头测试）
    libfontconfig1 \
    libfreetype6 \
    fonts-dejavu-core \
    libdbus-1-3 \
    libglib2.0-0 \
    libgl1-mesa-dri \
    libicu70 \
    libnss3 \
    libdouble-conversion3 \
    libpcre2-16-0 \
    libzstd1 \
    && rm -rf /var/lib/apt/lists/*

# 2. 通过 aqtinstall 安装官方 Qt 6.5+（默认 6.8.3 LTS）及 qtshadertools
#    默认 desktop 包已包含 QtCore / QtGui / QtQml / QtQuick / QtOpenGL / QtTest
RUN set -eux; \
    if [ -n "${PIP_INDEX_URL}" ]; then \
        pip3 install --no-cache-dir -i "${PIP_INDEX_URL}" aqtinstall; \
    else \
        pip3 install --no-cache-dir aqtinstall; \
    fi; \
    if [ -n "${QT_MIRROR}" ]; then \
        aqt install-qt linux desktop "${QT_VERSION}" "${QT_ARCH}" \
            -m qtshadertools \
            --outputdir /opt/Qt \
            --external 7z \
            --base "${QT_MIRROR}"; \
    else \
        aqt install-qt linux desktop "${QT_VERSION}" "${QT_ARCH}" \
            -m qtshadertools \
            --outputdir /opt/Qt \
            --external 7z; \
    fi; \
    pip3 uninstall -y aqtinstall; \
    rm -rf /root/.cache/pip /tmp/*

# 3. 修复 Qt 安装目录非 root 读取权限（使挂载宿主机 UID 的非 root 容器用户可正常读取 Qt6）
RUN chmod -R a+rX /opt/Qt

# 4. 配置 Qt6 环境变量与动态库搜索路径（使项目 ./build.sh 与 ctest 开箱即用）
ENV QT_ROOT="/opt/Qt/${QT_VERSION}/gcc_64"
ENV CMAKE_PREFIX_PATH="${QT_ROOT}" \
    QT_PLUGIN_PATH="${QT_ROOT}/plugins" \
    QML_IMPORT_PATH="${QT_ROOT}/qml" \
    PATH="${QT_ROOT}/bin:${PATH}"

RUN echo "${QT_ROOT}/lib" > /etc/ld.so.conf.d/qt6.conf && ldconfig

# 5. 信任容器内挂载的项目目录，避免 Git dubious-ownership 提示
RUN git config --system --add safe.directory /workspace \
    && git config --system --add safe.directory /workspace/robot_replay

ARG IMAGE_VERSION=v1
LABEL org.opencontainers.image.title="robot-replay" \
    org.opencontainers.image.description="Ubuntu 22.04 development environment for Robot Replay with Qt 6.8" \
    org.opencontainers.image.version="ubuntu22.04-${IMAGE_VERSION}"

WORKDIR /workspace/robot_replay

CMD ["/bin/bash"]
