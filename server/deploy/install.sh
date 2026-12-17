#!/usr/bin/env bash
# 兼容旧版的一键安装入口。新分发用同一产品包里的 DEB/RPM/ZST。
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
VERSION="$(sed -nE 's/^const version = "([^"]+)".*/\1/p' cmd/t50/main.go)"
case "$(uname -m)" in x86_64) ARCH=amd64 ;; aarch64) ARCH=arm64 ;; *) echo "支持的架构: x86_64 / aarch64" >&2; exit 1 ;; esac
if command -v apt-get >/dev/null 2>&1; then
    bash deploy/package.sh deb "$ARCH"
    sudo apt-get install -y "./dist/supvan-server_${VERSION}_${ARCH}.deb"
elif command -v dnf >/dev/null 2>&1; then
    bash deploy/package.sh rpm "$ARCH"
    [[ "$ARCH" == amd64 ]] && RA=x86_64 || RA=aarch64
    sudo dnf install -y "./dist/supvan-server-${VERSION}.${RA}.rpm"
elif command -v pacman >/dev/null 2>&1; then
    bash deploy/package.sh zst "$ARCH"
    [[ "$ARCH" == amd64 ]] && RA=x86_64 || RA=aarch64
    sudo pacman -U --needed "./dist/supvan-server-${VERSION}-1-${RA}.pkg.tar.zst"
else
    echo "本系统请按 README 安装二进制，或使用支持的目标发行版；兼容其他发行版的手动安装如下。" >&2
    bash deploy/build.sh
    echo "将 dist/supvan-server-linux-$ARCH 装到 /usr/bin/supvan-server，并使用 deploy/t50.service。" >&2
    exit 1
fi
echo "首次安装配置: 编辑 /etc/t50/env 中的 T50_AUTH 和 T50_DATA，然后 sudo systemctl enable --now t50"
echo "详细说明见 server/README.md。"
