#!/usr/bin/env bash
# 打 Linux 安装包：deb / rpm（amd64 + arm64）
#
#   ./deploy/package.sh                全部
#   ./deploy/package.sh deb            只要 deb
#   ./deploy/package.sh rpm            只要 rpm
#
# 产物在 dist/：
#   t50_2.0.0_amd64.deb / t50-2.0.0.x86_64.rpm / ...arm64 版本
#
# 依赖：Go（编译 + 安装 nfpm）。也可以从 GitHub 下 nfpm 的预编译包。

set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

VERSION="2.0.0"
TYPES="${1:-deb rpm}"
PY="${PYTHON:-python3}"

export PATH="$PATH:$HOME/go/bin"
command -v go >/dev/null || { echo "找不到 go"; exit 1; }

# nfpm
if ! command -v nfpm >/dev/null 2>&1; then
    echo "==> 安装 nfpm"
    go install github.com/goreleaser/nfpm/v2/cmd/nfpm@v2.41.0
fi

# 编译 Linux 二进制
echo "==> 编译 Linux 二进制"
export CGO_ENABLED=0
for arch in amd64 arm64; do
    GOOS=linux GOARCH=$arch go build -trimpath -ldflags="-s -w" \
        -o "dist/t50-linux-$arch" ./cmd/t50
done

# 打包
for arch in amd64 arm64; do
    for ptype in $TYPES; do
        echo "==> 打包 $ptype ($arch)"
        BIN="dist/t50-linux-$arch"
        case $arch in
            amd64) debarch="amd64";   rpmarch="x86_64" ;;
            arm64) debarch="arm64";   rpmarch="aarch64" ;;
        esac
        out="dist/t50_${VERSION}_${debarch}.$ptype"
        [ "$ptype" = rpm ] && out="dist/t50-${VERSION}.${rpmarch}.$ptype"

        # 生成当次使用的 nfpm 配置（环境变量展开）
        sed -e "s|\${ARCH}|$debarch|g" -e "s|\${VERSION}|$VERSION|g" \
            -e "s|\${BIN}|$BIN|g" deploy/nfpm.yaml > dist/.nfpm-$arch.yaml
        [ "$ptype" = rpm ] && sed -i "s|arch: $debarch|arch: $rpmarch|" dist/.nfpm-$arch.yaml

        nfpm package -f dist/.nfpm-$arch.yaml -p $ptype -t "$out"
    done
done

echo
ls -lh dist/*.deb dist/*.rpm 2>/dev/null || true
echo
echo "安装："
echo "  deb : sudo apt install ./dist/t50_${VERSION}_amd64.deb"
echo "  rpm : sudo dnf install ./dist/t50-${VERSION}.x86_64.rpm"
echo "  arch: cd deploy && makepkg -sfic （先跑 build.sh 准备二进制）"
