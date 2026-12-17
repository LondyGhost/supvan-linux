#!/usr/bin/env bash
# 一键为 Debian/Ubuntu (DEB)、Fedora/RHEL (RPM) 和 Arch Linux (ZST) 生成服务端、客户端包。
#   ./package.sh                        六类产物（每个系统两种包）
#   ./package.sh server                 只打服务端（静态 Go 二进制，本机交叉编译）
#   ./package.sh client                 只打客户端（各系统使用自己的 Qt SDK）
#   PACKAGE_TOOL=docker ./package.sh    默认选择 Docker，可改为 podman。
# 构建机需有 Go 1.23+、bash、awk、Docker/Podman（用于客户端 SDK）；服务端还需能下载 nfpm。
# SDK 一次性准备：./scripts/build-package-images.sh；之后断网也可重新打包。
# 构建机需要 nfpm v2.41.0（DEB/RPM/ZST 都通过它）。用工具链变量 NFPM 可指定路径。
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
scope="${1:-all}"
case "$scope" in all|client|server) ;; *) echo "用法: ./package.sh [all|client|server]" >&2; exit 2 ;; esac
export SUPVAN_VERSION="${SUPVAN_VERSION:-$(sed -nE 's/^project\(SupvanLabelPrototype *VERSION ([0-9.]+).*/\1/p' "$ROOT/client/CMakeLists.txt")}.0"
[[ "$SUPVAN_VERSION" != ".0" ]] || { echo "找不到客户端版本" >&2; exit 1; }
export VERSION="${VERSION:-$SUPVAN_VERSION}"
mkdir -p "$ROOT/dist" "$ROOT/.packaging"
portable_root="$ROOT/.packaging/workspace"
mkdir -p "$portable_root"
cp "$ROOT/LICENSE" "$portable_root/LICENSE"
# Pin nfpm 2.41.0. Use native binary if present, otherwise obtain the release (no nfpm compilation).
nfpm=""
if [[ "${NFPM:-}" != "" ]]; then nfpm="$NFPM"
elif command -v nfpm >/dev/null 2>&1; then nfpm="$(command -v nfpm)"
elif [[ -x "$ROOT/.packaging/nfpm" ]]; then nfpm="$ROOT/.packaging/nfpm"
else
    nfpm="$ROOT/.packaging/nfpm"
    uname_os="$(uname -s | tr 'A-Z' 'a-z')"
    case "$(uname -m)" in x86_64) cpu=x86_64 ;; aarch64|arm64) cpu=arm64 ;; *) echo "nfpm 暂不支持此构建架构" >&2; exit 1 ;; esac
    asset="nfpm_2.41.0_${uname_os}_${cpu}"
    curl -fLsS "https://github.com/goreleaser/nfpm/releases/download/v2.41.0/${asset}.tar.gz" \
        | tar -xz --no-same-owner -O nfpm > "$nfpm.tmp"
    chmod 755 "$nfpm.tmp"
    mv "$nfpm.tmp" "$nfpm"
fi
[[ -x "$nfpm" ]] || { echo "nfpm 不可用：$nfpm" >&2; exit 1; }
export NFPM="$nfpm"

if [[ "$scope" != client ]]; then
    echo "==> 服务端：DEB / RPM / ZST"
    bash "$ROOT/server/deploy/package.sh" deb rpm zst amd64
    for ext in deb rpm zst; do cp "$ROOT/server/dist/supvan-server"*."$ext" "$ROOT/dist/"; done
fi
if [[ "$scope" != server ]]; then
    echo "==> 客户端：DEB / RPM / ZST"
    tool="${PACKAGE_TOOL:-docker}"
    if [[ "$tool" != docker && "$tool" != podman ]]; then echo "PACKAGE_TOOL 只支持 docker 或 podman" >&2; exit 1; fi
    command -v "$tool" >/dev/null 2>&1 || { echo "需要 Docker 或 Podman 准备三个发行版 SDK；仅打服务端可用 ./package.sh server" >&2; exit 1; }
    mkdir -p "$portable_root/release-export"
    rm -rf "$portable_root/release-export"
    mkdir -p "$portable_root/release-export/supvan-linux"
    mkdir -p "$portable_root/release-export/supvan-linux/client"
    (cd "$ROOT/client" && tar --exclude=./build --exclude=./build-package \
        --exclude=./supvan-hid/supvan-hid --exclude=./supvan-hid/t50png \
        --exclude=./t50png/supvan-hid --exclude=./t50png/t50png -cf - .) | tar -xf - -C "$portable_root/release-export/supvan-linux/client"
    SUPVAN_VERSION="$SUPVAN_VERSION" VERSION="$VERSION" SUPVAN_PACKAGER="$tool" bash "$ROOT/scripts/package-containers.sh" deb rpm zst
fi
cd "$ROOT"
printf '\n安装包：%s/dist\n' "$ROOT"
sha256sum dist/supvan-* | tee dist/SHA256SUMS
