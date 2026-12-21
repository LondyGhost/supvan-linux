#!/usr/bin/env bash
# 在对应发行版镜像中安装两包、测试程序启动和 API 干跑；不访问实际打印机。
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"
runtime="${PACKAGE_TOOL:-docker}"
dist="$repo/dist"
rc=/tmp/supvan_dryrun_verify.py
cat > "$rc" <<'PY'
import glob,json,shutil,sys,time,subprocess,urllib.request
base='http://127.0.0.1:18848/api/'
for i in range(40):
    try:
        st=json.load(urllib.request.urlopen(base+'health')); assert st.get('ok') is True
        assert json.load(urllib.request.urlopen(base+'status')).get('dry_run') is True
        print('SERVER_DRY_RUN_OK')
        break
    except (OSError,ValueError):
        time.sleep(.4)
else: raise SystemExit('server health failed')
client=glob.glob('/pkg/supvan-client_*_amd64.deb')
# 依赖清单断言只在 deb 分支的容器里执行（那里才有 dpkg-deb）。
if client and shutil.which('dpkg-deb'):
    deps=subprocess.check_output(['dpkg-deb','--field',client[0],'Depends'],text=True).split(',')
    print('DEB_DEPENDS',deps)
    assert any(d.strip().startswith('libqt6printsupport6') for d in deps), deps
    assert any(d.strip().startswith('libzint') for d in deps), deps
# 开始菜单入口与图标：绝对图标路径、全尺寸 PNG、SVG 和 pixmaps 兜底都要装到系统目录。
import struct
desktop=open('/usr/share/applications/supvan.desktop',encoding='utf-8').read().splitlines()
for line in ('Icon=/usr/share/pixmaps/supvan.png',
             'Exec=/usr/bin/supvan --papers /usr/share/supvan/papers.json',
             'Terminal=false','StartupWMClass=supvan'):
    assert line in desktop, ('desktop entry',line)
for sz in (16,24,32,48,64,128,256,512):
    p=f'/usr/share/icons/hicolor/{sz}x{sz}/apps/supvan.png'
    b=open(p,'rb').read(24)
    assert b[:8]==b'\x89PNG\r\n\x1a\n',p
    assert struct.unpack('>II',b[16:24])==(sz,sz),(p,struct.unpack('>II',b[16:24]))
p='/usr/share/pixmaps/supvan.png'
b=open(p,'rb').read(24)
assert b[:8]==b'\x89PNG\r\n\x1a\n' and struct.unpack('>II',b[16:24])==(256,256),p
assert open('/usr/share/icons/hicolor/scalable/apps/supvan.svg',encoding='utf-8').read(5)=='<svg '
print('MENU_ICON_OK')
print('PACKAGE_CHECK_OK')
PY
for ptype in "$@"; do
    case "$ptype" in
        deb) image=debian:bookworm-slim ;;
        rpm) image=fedora:42 ;;
        zst) image=archlinux:latest ;;
        *) echo "未知包格式: $ptype" >&2; exit 2 ;;
    esac
    echo "==> 验证干净系统安装：$ptype"
    "$runtime" run --rm --network "${VERIFY_NETWORK:-bridge}" -e VERIFY_VERSION="${VERIFY_VERSION:-2.0.0}" \
        -v "$dist:/pkg:ro" -v "$rc:/verify.py:ro" "$image" bash -euxc '
        case '"$ptype"' in
          deb)
            export DEBIAN_FRONTEND=noninteractive
            apt-get update -qq
            # 验证容器是 amd64：只装 amd64 包（CI 的 dist 里同时有 arm64）。
            apt-get install -qy --no-install-recommends ./pkg/supvan-*_amd64.deb python3 binutils
            dpkg-query -W supvan-client supvan-server
            ;;
          rpm)
            dnf -qy install --setopt=install_weak_deps=False ./pkg/supvan-*x86_64.rpm python3 binutils
            rpm -q supvan-client supvan-server
            ;;
          zst)
            # pacman 装本地包用 -U（-S 会把路径按「仓库/包名」解析）；依赖来自先同步的仓库。
            pacman -Sy --noconfirm --needed python binutils
            pacman -U --noconfirm --needed --assume-installed wqy-zenhei ./pkg/supvan-*x86_64.pkg.tar.zst
            pacman -Q supvan-client supvan-server
            ;;
        esac
        test -x /usr/bin/supvan
        test -x /usr/bin/supvan-server
        test -x /usr/libexec/supvan/supvan-hid
        test -f /usr/share/supvan/papers.json
        test -f /usr/lib/supvan/plugins/platforms/libqxcb.so
        readelf -d /usr/lib/supvan/plugins/platforms/libqxcb.so | grep RUNPATH
        find /usr/lib/supvan -type f -name "*.so*" -exec sh -c '\''test "$(stat -c %s "$1")" -gt 4096 || exit 1'\'' _ {} \;
        cd /tmp
        supvan-server version | grep "supvan-server $VERIFY_VERSION"
        supvan-server list | grep "商品价签"
        mkdir -p /tmp/t50test
        T50_DRYRUN=1 T50_AUTH= T50_DATA=/tmp/t50test supvan-server serve --host 127.0.0.1 --port 18848 >/tmp/t50.log 2>&1 &
        pid=$!
        trap '\''kill "$pid" 2>/dev/null || true'\'' EXIT
        python3 /verify.py
        mkdir -m 700 /tmp/client-runtime
        cd /tmp
        export XDG_RUNTIME_DIR=/tmp/client-runtime QT_QPA_PLATFORM=offscreen
        supvan --papers /usr/share/supvan/papers.json --export-pdf /tmp/test-export.pdf
        test -s /tmp/test-export.pdf
        supvan --papers /usr/share/supvan/papers.json --export-zpl /tmp/test-export.zpl
        test -s /tmp/test-export.zpl
        supvan --papers /usr/share/supvan/papers.json --export-tspl /tmp/test-export.tspl
        test -s /tmp/test-export.tspl
        supvan --papers /usr/share/supvan/papers.json --dump-icons /tmp/client-icons
        test -s /tmp/client-icons/supvan-256.png
        test -s /tmp/test-export.zpl
        echo '"$ptype"'_INSTALL_AND_LAUNCH_OK
    '
done
