#!/usr/bin/env bash
# 交叉编译三平台单文件（在任意装了 Go 的机器上执行）
#
#   ./deploy/build.sh
#
# 产物在 dist/：
#   supvan-server-windows-amd64.exe   约 7MB
#   supvan-server-linux-amd64         约 7MB
#   supvan-server-linux-arm64         约 7MB（树莓派等）
#
# 静态编译，目标机不需要 Go、不需要任何依赖库。

set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

export CGO_ENABLED=0          # 纯静态
LDFLAGS="-s -w"               # 去符号，减小体积

echo "==> 检查 Go"
go version

mkdir -p dist

echo "==> Windows amd64"
GOOS=windows GOARCH=amd64 go build -trimpath -ldflags="$LDFLAGS" \
    -o dist/supvan-server-windows-amd64.exe ./cmd/t50

echo "==> Linux amd64"
GOOS=linux GOARCH=amd64 go build -trimpath -ldflags="$LDFLAGS" \
    -o dist/supvan-server-linux-amd64 ./cmd/t50

echo "==> Linux arm64"
GOOS=linux GOARCH=arm64 go build -trimpath -ldflags="$LDFLAGS" \
    -o dist/supvan-server-linux-arm64 ./cmd/t50

echo
ls -lh dist/
echo
echo "部署：把对应二进制拷到目标机，"
echo "  sudo install -Dm755 supvan-server-linux-amd64 /usr/bin/supvan-server"
echo "  或直接跑 ./deploy/install.sh"
