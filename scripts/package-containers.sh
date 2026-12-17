#!/usr/bin/env bash
# 在目标发行版 SDK 中构建对应格式的 Qt 客户端，不携带宿主机 Qt 或编译工具。
# 由根目录 package.sh 调用。先准备 SDK：./scripts/build-package-images.sh。
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"
runtime="${SUPVAN_PACKAGER:-${PACKAGE_TOOL:-docker}}"
types=("$@")
((${#types[@]})) || types=(deb rpm zst)
portable="$repo/.packaging/workspace"
[[ -d "$portable/release-export/supvan-linux/client" ]] || {
    echo "缺少打包工作目录，请直接执行根目录 ./package.sh" >&2; exit 1
}
mkdir -p "$repo/dist"
for t in "${types[@]}"; do
    case "$t" in
        deb) image=supvan-deb-dev:2.0.0 ;;
        rpm) image=supvan-fedora-dev:2.0.0 ;;
        zst) image=supvan-arch-dev:2.0.0 ;;
        *) echo "未知包格式: $t" >&2; exit 2 ;;
    esac
    echo "==> 客户端：$t"
    # 系统编译器通过临时目录和 overlay；不写宿主，网络隔离。
    "$runtime" run --rm --privileged --pull=never --network none --entrypoint /bin/bash \
        --tmpfs /tmp -e NFPM=/usr/local/bin/nfpm -e GO_BIN=/opt/supvan-go/bin/go \
        -e GOPATH=/opt/supvan-go-mod -e GOMODCACHE=/opt/supvan-go-mod/pkg/mod -e GOCACHE=/tmp/go-build \
        -v "$portable/release-export:/workspace:ro" -v "$repo/dist:/out" \
        -v "$portable/go124:/opt/supvan-go:ro" -v "$portable/gocache:/opt/supvan-go-mod:ro" \
        -e VERSION="${VERSION:-}" -w /workspace/supvan-linux "$image" -euc '
            export HOME=/tmp/supvan-home
            mkdir -p "$HOME" /tmp/supvan-client /out
            cp -a /workspace/supvan-linux/client/. /tmp/supvan-client/
            bash /tmp/supvan-client/deploy/package.sh '"$t"' amd64
            cp /tmp/supvan-client/dist/supvan-client* /out/
        '
done
