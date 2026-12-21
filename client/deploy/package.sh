#!/usr/bin/env bash
# Qt 客户端安装包。在目标发行版 SDK 中构建（ONE command ./package.sh 会调用）。
# 独立使用：本机安装所需 Qt / cmake / go / patchelf / nfpm，再执行 deb/rpm/zst。
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
ROOT="$PWD"
version="${VERSION:-$(sed -nE 's/^project\(SupvanLabelPrototype *VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)}"
[[ "$version" =~ ^[0-9]+\.[0-9]+(\.[0-9]+)?$ ]] || { echo "无效版本: $version" >&2; exit 2; }
[[ "$version" == *.*.* ]] || version="$version.0"

ptype="${1:?format deb|rpm|zst}"
arch="${2:?amd64|arm64}"
case "$ptype" in deb|rpm|zst) ;; *) echo "未知包格式 $ptype" >&2; exit 2 ;; esac
case "$arch" in amd64) rpmarch=x86_64; debarch=amd64 ;; arm64) rpmarch=aarch64; debarch=arm64 ;; *) echo "未知架构 $arch" >&2; exit 2 ;; esac
[[ "$(uname -m)" == x86_64 && "$arch" == amd64 || "$(uname -m)" == aarch64 && "$arch" == arm64 ]] || {
    echo "在 $arch 对应的原生构建机执行" >&2; exit 1
}
export HOME="${HOME:-/tmp/supvan-home}"
export PATH="$HOME/.local/bin:$PATH"
NFPM="${NFPM:-$(command -v nfpm || true)}"
if [[ -z "$NFPM" ]]; then
    for bundled in /usr/local/bin/nfpm /usr/bin/nfpm; do
        if [[ -x "$bundled" && -f "$bundled" ]]; then NFPM="$bundled"; break; fi
    done
fi
finder="$(command -v patchelf || true)"
if [[ ! -x "$NFPM" ]]; then echo "需要 nfpm v2.41.0：https://nfpm.goreleaser.com/install/" >&2; exit 1; fi
if [[ -z "$finder" ]]; then echo "缺少 patchelf" >&2; exit 1; fi
for tool in cmake ninja readelf ldd; do
    command -v "$tool" >/dev/null || { echo "缺少 $tool" >&2; exit 1; }
done
# Go 工具链不一定在 PATH（容器里常以 GO_BIN 指向挂载的独立工具链）。
GO_BIN="${GO_BIN:-go}"
case "$GO_BIN" in
    */*) [[ -x "$GO_BIN" ]] || { echo "缺少 go：$GO_BIN" >&2; exit 1; } ;;
    *) command -v "$GO_BIN" >/dev/null || { echo "缺少 $GO_BIN" >&2; exit 1; } ;;
esac
build="$ROOT/build-package/$version"
pkg="$build/stage-$arch"
cm="$build/cmake-$arch"
mkdir -p "$build" "$ROOT/dist"
rm -rf "$pkg" "$cm" "$build/deps-$arch.used" "$build/runtime-$arch.used" "$build/deps-$arch.packages"
cmake -S "$ROOT" -B "$cm" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_INSTALL_LIBEXECDIR=libexec -DCMAKE_INSTALL_SYSCONFDIR=/etc -G Ninja
cmake --build "$cm" -j"$(nproc)"
DESTDIR="$pkg" cmake --install "$cm" --strip
mkdir -p "$pkg/usr/libexec/supvan"
# HID 助手是静态 Go 程序；使用 Go 1.24+ 工具链，模块本地缓存可在构建前预热。
(cd "$ROOT/supvan-hid" && "$GO_BIN" version && "$GO_BIN" mod download && CGO_ENABLED=0 GOOS=linux GOARCH="$arch" GOTOOLCHAIN=local "$GO_BIN" build -trimpath -ldflags="-s -w" -o "$pkg/usr/libexec/supvan/supvan-hid" ./cmd/supvan-hid)
bin="$pkg/usr/bin/supvan" libdir="$pkg/usr/lib/supvan" icon_dir="$pkg/usr/share/icons/hicolor"
mkdir -p "$libdir" "$pkg/usr/share/applications" "$pkg/usr/share/doc/supvan-client"
for dir in platforminputcontexts platforms xcbglintegrations imageformats iconengines networkinformation generic styles egldeviceintegrations tls; do
    dest="$libdir/plugins/$dir"
    source=""
    for base in /usr/lib64/qt6/plugins /usr/lib/qt6/plugins "/usr/lib/$(uname -m)-linux-gnu/qt6/plugins"; do
        if [[ -d "$base/$dir" ]]; then source="$base/$dir"; break; fi
    done
    [[ -n "$source" ]] || continue
    mkdir -p "$dest"
    # 发行版常以符号链接打包插件。保留链接指向的真实 .so 文件，确保可加载。
    for plugin in "$source"/*.so; do
        [[ -f "$plugin" ]] || continue
        # 只收集真实 Qt 插件；空占位文件不可作为套件提供。
        if [[ "$(stat -c %s "$plugin")" -lt 4096 ]] || ! readelf -h "$plugin" >/dev/null 2>&1; then continue; fi
        cp -L "$plugin" "$dest/"
    done
done
"$finder" --set-rpath '$ORIGIN/../lib/supvan' "$bin"
# Qt 的插件定位使用目标发行版 SDK 路径（Linux multiarch 目录从 uname 取）。
# 构建平台和安装平台一致，由顶层 package.sh 在对应 SDK 镜像中构建。
# libzint 保留为目标系统的包依赖，不在私有目录复制，减少 ABI 冲突。
collect() {
    local elf="$1"
    # PATTERN describes resolving locally; other absolute dependencies use $1.
    { ldd "$elf" 2>/dev/null || true; } | awk '/ => \//{print $3} /^\t\/[^ ]+ \(0x/{print $1}'
}
used="$build/deps-$arch.used"
{
    collect "$bin"
    for kind in platforms platforminputcontexts xcbglintegrations imageformats iconengines networkinformation; do
        for elf in "$libdir/plugins/$kind"/*.so; do
            if [[ -f "$elf" ]]; then collect "$elf"; fi
        done
    done
} | awk 'NF && !seen[$0]++' > "$used"
# 留用系统图形栈以兼容显卡驱动、Wayland/X11 会话和 Mesa 升级。
graphics='/(libGLX|libOpenGL|libGLdispatch|libEGL|libGL|libdrm|libgbm|libxcb-dri[23]|libxcb-present|libxcb-sync|libxshmfence|libpciaccess|libLLVM|libvulkan|libwayland-(client|egl|cursor)|libglapi)[^/]*\.so'
grep -vE "$graphics" "$used" > "$build/runtime-$arch.used" || true
while IFS= read -r file; do
    [[ -f "$file" ]] || continue
    cp -L "$file" "$libdir/" || exit 1
done < "$build/runtime-$arch.used"
top="$(awk '/\/libQt6Core\.so/{print;exit}' "$used")"
if [[ -n "$top" && -f "$top" ]]; then
    soname="$(readelf -d "$top" | sed -nE 's/.*\[(libQt6Core\.so[^]]*)\].*/\1/p' | head -1)"
    if [[ -n "$soname" && "$soname" != "$(basename "$top")" ]]; then ln -sf "$(basename "$top")" "$libdir/$soname"; fi
fi
for elf in "$bin" "$libdir/plugins"/*/*.so "$libdir"/*.so*; do
    [[ -f "$elf" && ! -L "$elf" ]] || continue
    if [[ "$elf" == "$bin" ]]; then "$finder" --set-rpath '$ORIGIN/../lib/supvan' "$elf"
    elif [[ "$elf" == */plugins/* ]]; then "$finder" --set-rpath "\$ORIGIN/../.." "$elf"
    else "$finder" --set-rpath '$ORIGIN' "$elf" || true; fi
done
command -v rsvg-convert >/dev/null || { echo "缺少 rsvg-convert" >&2; exit 1; }
for size in 16 24 32 48 64 128 256 512; do
    mkdir -p "$icon_dir/${size}x${size}/apps"
    rsvg-convert -w "$size" -h "$size" -o "$icon_dir/${size}x${size}/apps/supvan.png" deploy/supvan.svg
done
# 矢量图标给按需栅格化的桌面；pixmaps 里的 PNG 给只认固定路径的开始菜单。
mkdir -p "$icon_dir/scalable/apps" "$pkg/usr/share/pixmaps"
cp deploy/supvan.svg "$icon_dir/scalable/apps/supvan.svg"
cp "$icon_dir/256x256/apps/supvan.png" "$pkg/usr/share/pixmaps/supvan.png"
# Icon 用绝对路径：不依赖图标主题查找和缓存，任何开始菜单都能直接读到。
sed -e 's|@EXEC@|/usr/bin/supvan|' \
    -e 's|@ICON@|/usr/share/pixmaps/supvan.png|' \
    deploy/supvan.desktop.in > "$pkg/usr/share/applications/supvan.desktop"
if [[ -f "$ROOT/../LICENSE" ]]; then cp "$ROOT/../LICENSE" "$pkg/usr/share/doc/supvan-client/copyright"
else cp "$ROOT/deploy/COPYING" "$pkg/usr/share/doc/supvan-client/copyright"; fi
chmod 755 "$bin" "$pkg/usr/libexec/supvan/supvan-hid"
find "$libdir" -type f -name '*.so*' -exec chmod 755 {} +

deps=()
case "$ptype" in
    deb)
        # 从 libzint-dev 的依赖识别实际运行库，兼容 Debian 12 / Ubuntu 24.04。
        zlibpkg="$(apt-cache depends libzint-dev 2>/dev/null | awk '/Depends:.*libzint/{print $2; exit}')"
        : "${zlibpkg:=libzint2.16}"
        # Qt 子库的包名来自各开发包依赖；PDF 在 Qt 源码中是 libqt6pdf6。
        deps+=("$zlibpkg")
        # QImage/QPainter 和 QPdf 运行时必须显式声明，不能依赖开发包附带。
        deps+=("libqt6core6" "libqt6gui6" "libqt6widgets6" "libqt6network6" "libqt6printsupport6" "libqt6pdf6") ;;
    rpm)
        deps=("qt6-qtbase" "qt6-qtpdf" "qt6-qtsvg" "zint") ;;
    zst)
        # Arch 的 .PKGINFO：用发行版已声明的依赖名称。
        mapfile -t deps < <(pacman -Qi qt6-base qt6-declarative zint | sed -n 's/^Depends On *: //p' | tr -s ' ' '\n' | grep -v '^$' || true)
        deps+=("qt6-base" "qt6-declarative" "zint") ;;
esac
# 每个包写入它自己的依赖列表。
if [[ "$ptype" == deb ]]; then
    printf '%s\n' "${deps[@]}" | grep -v '^$' | sort -u > "$build/deps-$arch.packages"
    awk '{ printf "  - \"%s\"\n", $0 }' "$build/deps-$arch.packages" > "$build/deps-$arch.yaml"
    dep_yaml="$(cat "$build/deps-$arch.yaml")"
elif [[ "$ptype" == rpm ]]; then
    mapfile -t deps < <(printf '%s\n' "${deps[@]}" | sort -u)
    dep_yaml="  - qt6-qtbase"$'\n'"  - qt6-qtpdf"$'\n'"  - qt6-qtsvg"$'\n'"  - zint"$'\n'
else
    mapfile -t deps < <(printf '%s\n' "${deps[@]}" | sort -u)
    dep_yaml=""
    for d in "${deps[@]}"; do dep_yaml+="  - $d"$'\n'; done
fi
awk -v arch="$arch" -v ver="$version" -v stage="$pkg" -v deps="$dep_yaml" -v deploy="$ROOT/deploy" '
    { gsub(/\$\{ARCH\}/, arch); gsub(/\$\{VERSION\}/, ver); gsub(/\$\{STAGE\}/, stage); gsub(/\$\{DEPLOY\}/, deploy) }
    /^depends:/ { print; printf "%s", deps; skipping=1; next }
    skipping && /^[[:space:]]*- / { next }
    { skipping=0; print }
' deploy/nfpm.yaml > "$build/.nfpm-$ptype-$arch.yaml"
case "$ptype" in
    deb) out="$ROOT/dist/supvan-client_${version}_${debarch}.deb" ;;
    rpm) out="$ROOT/dist/supvan-client-${version}.${rpmarch}.rpm" ;;
    zst) out="$ROOT/dist/supvan-client-${version}-1-${rpmarch}.pkg.tar.zst" ;;
esac
if [[ -z "$dep_yaml" ]]; then echo "无法确定 $ptype 依赖，未生成包" >&2; exit 1; fi
package_type="$ptype"
[[ "$ptype" == zst ]] && package_type=archlinux
"$NFPM" package --config "$build/.nfpm-$ptype-$arch.yaml" --packager "$package_type" --target "$out"
[[ "$ptype" == zst ]] && out="$ROOT/dist/supvan-client-${version}-1-${rpmarch}.pkg.tar.zst"
echo "客户端包：$out"
