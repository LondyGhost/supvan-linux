#!/usr/bin/env bash
# 服务端 DEB / RPM / ZST，支持 linux/amd64 和 linux/arm64。
#   ./deploy/package.sh [deb rpm zst] [amd64 arm64]
# 版本来自 cmd/t50/main.go；可通过环境变量 VERSION、NFPM 覆盖。
# 一键打包客户端和服务端：见仓库根目录 package.sh。
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

TYPES=(deb rpm zst)
ARCHES=(amd64 arm64)
custom=false
for arg in "$@"; do
    case "$arg" in
        deb|rpm|zst) $custom || TYPES=(); custom=true; TYPES+=("$arg") ;;
        amd64|arm64) ARCHES=(); ARCHES+=("$arg") ;;
        *) echo "未知参数: $arg；可用 deb rpm zst amd64 arm64" >&2; exit 2 ;;
    esac
done

version="${VERSION:-$(sed -nE 's/^const version = "([^"]+)".*/\1/p' cmd/t50/main.go)}"
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+([.-][0-9A-Za-z.-]+)?$ ]] || {
    echo "无效版本号: $version" >&2; exit 2
}
export PATH="$HOME/.local/bin:$PATH"
NFPM="${NFPM:-$(command -v nfpm || true)}"
[[ -x "$NFPM" ]] || {
    echo "需要 nfpm v2.41.0：https://nfpm.goreleaser.com/install/" >&2; exit 1
}
command -v go >/dev/null || { echo "找不到 go" >&2; exit 1; }

mkdir -p dist
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

for arch in "${ARCHES[@]}"; do
    echo "==> 编译 supvan-server (linux/$arch)"
    GOOS=linux GOARCH="$arch" CGO_ENABLED=0 go build -trimpath \
        -ldflags="-s -w" \
        -o "$work/supvan-server-linux-$arch" ./cmd/t50
done

for arch in "${ARCHES[@]}"; do
    case "$arch" in
        amd64) debarch=amd64; rpmarch=x86_64 ;;
        arm64) debarch=arm64; rpmarch=aarch64 ;;
    esac
    config="$work/.nfpm-$arch.yaml"
    awk -v bin="$work/supvan-server-linux-$arch" -v arch="$debarch" -v ver="$version" '
        { gsub(/\$\{BIN\}/, bin); gsub(/\$\{ARCH\}/, arch); gsub(/\$\{VERSION\}/, ver) }
        { print }
    ' deploy/nfpm.yaml > "$config"
    for ptype in "${TYPES[@]}"; do
        echo "==> 打包 supvan-server $ptype ($arch)"
        if [[ "$ptype" == zst ]]; then
            # Arch 包保留可查询的 .PKGINFO、.MTREE 和安装/卸载钩子。
            out="dist/supvan-server-${version}-1-${rpmarch}.pkg.tar.zst"
            "$NFPM" package --config "$config" --packager archlinux --target "$out"
        else
            out="dist/supvan-server_${version}_${debarch}.$ptype"
            [[ "$ptype" == rpm ]] && out="dist/supvan-server-${version}.${rpmarch}.rpm"
            "$NFPM" package --config "$config" --packager "$ptype" --target "$out"
        fi
    done
done
echo "服务端包：$PWD/dist"
printf '  %s\n' dist/supvan-server*.{deb,rpm,zst}
