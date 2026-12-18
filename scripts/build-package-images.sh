#!/usr/bin/env bash
# 一次性准备各发行版 SDK 镜像（需要网络，只在升级 SDK 时运行）。
# 生成的镜像仅供编译和打包，不包含应用；运行测试请用干净系统。
set -euo pipefail
runtime="${PACKAGE_TOOL:-${SUPVAN_PACKAGER:-docker}}"
kinds=("$@")
((${#kinds[@]})) || kinds=(deb rpm zst)
for kind in "${kinds[@]}"; do
    case "$kind" in
        deb)
            "$runtime" build --network host --tag supvan-deb-dev:2.0.0 - <<'EOF'
FROM debian:bookworm-slim
RUN apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -qy --no-install-recommends \
    build-essential cmake ninja-build pkg-config qt6-base-dev qt6-pdf-dev zlib1g-dev libzint-dev golang-go \
    patchelf librsvg2-bin ca-certificates curl rpm python3 tar gzip \
 && apt-get clean && rm -rf /var/lib/apt/lists/*
RUN curl -fLsS https://github.com/goreleaser/nfpm/releases/download/v2.41.0/nfpm_2.41.0_Linux_x86_64.tar.gz \
    | tar -xz --no-same-owner -C /usr/local/bin nfpm \
 && curl -fLsS https://dl.google.com/go/go1.24.4.linux-amd64.tar.gz \
    | tar -xz --no-same-owner -C /usr/local go \
 && /usr/local/go/bin/go version
EOF
            ;;
        rpm)
            "$runtime" build --network host --tag supvan-fedora-dev:2.0.0 - <<'EOF'
FROM fedora:42
RUN dnf -y --setopt=install_weak_deps=False --setopt=max_parallel_downloads=8 install gcc-c++ cmake ninja-build \
    pkgconf-pkg-config qt6-qtbase-devel qt6-qtpdf-devel qt6-qtsvg-devel zlib-devel zint-devel patchelf \
    librsvg2-tools make ca-certificates curl tar gzip \
 && dnf clean all
RUN curl -fLsS https://github.com/goreleaser/nfpm/releases/download/v2.41.0/nfpm_2.41.0_Linux_x86_64.tar.gz \
    | tar -xz --no-same-owner -C /usr/bin nfpm \
 && curl -fLsS https://dl.google.com/go/go1.24.4.linux-amd64.tar.gz \
    | tar -xz --no-same-owner -C /usr/local go \
 && /usr/local/go/bin/go version
EOF
            ;;
        zst)
            "$runtime" build --network host --tag supvan-arch-dev:2.0.0 - <<'EOF'
FROM archlinux:latest
RUN pacman -Syu --noconfirm --needed base-devel cmake ninja pkgconf go qt6-base qt6-declarative \
    zint patchelf librsvg curl tar gzip \
 && pacman -Scc --noconfirm
RUN curl -fLsS https://github.com/goreleaser/nfpm/releases/download/v2.41.0/nfpm_2.41.0_Linux_x86_64.tar.gz \
    | tar -xz --no-same-owner -C /usr/bin nfpm
EOF
            ;;
        *) echo "未知包格式 $kind（可用 deb rpm zst）" >&2; exit 2 ;;
    esac
done
