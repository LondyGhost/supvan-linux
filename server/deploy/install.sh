#!/usr/bin/env bash
# 硕方 T50Pro 打印服务 —— Linux 安装脚本
#
#   sudo ./deploy/install.sh
#
# 做的事：装中文字体 → 放二进制 → 建运行用户/权限 → 写 udev 规则 →
# 生成 API 密钥 → 注册 systemd → 自检。
#
# 默认只监听 127.0.0.1。需要手机在同一局域网直连时，把
# /etc/t50/env 里的 T50_ADDR 改成 0.0.0.0，并确保防火墙只放行可信网段。

set -euo pipefail

APP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ARCH="$(uname -m)"
BIN="$APP_DIR/dist/t50-linux-$([ "$ARCH" = "aarch64" ] && echo arm64 || echo amd64)"
ENV_DIR="/etc/t50"
ENV_FILE="$ENV_DIR/env"
DATA_DIR="${T50_DATA:-/var/lib/t50}"

say() { printf "\033[1;34m==>\033[0m %s\n" "$*"; }
die() { printf "\033[1;31m错误:\033[0m %s\n" "$*" >&2; exit 1; }

[[ $EUID -eq 0 ]] || die "请用 sudo 运行"
[[ -f "$BIN" ]] || die "找不到二进制 $BIN（先在开发机执行 deploy/build.sh）"

# ---------------------------------------------------------------- 运行用户
RUN_USER="${SUDO_USER:-}"
if [[ -z "$RUN_USER" || "$RUN_USER" == "root" ]]; then
    RUN_USER="${T50_USER:-t50}"
fi
if ! id "$RUN_USER" >/dev/null 2>&1; then
    say "创建系统用户 $RUN_USER"
    useradd --system --create-home --home-dir "$DATA_DIR" \
        --shell /usr/sbin/nologin "$RUN_USER"
fi
if ! getent group plugdev >/dev/null 2>&1; then
    say "创建 plugdev 组"
    groupadd --system plugdev
fi
usermod -aG plugdev "$RUN_USER"
RUN_GROUP="$(id -gn "$RUN_USER")"
install -d -m 0755 -o "$RUN_USER" -g "$RUN_GROUP" "$DATA_DIR"

# ---------------------------------------------------------------- 中文字体
say "检查中文字体（渲染必需）"
if ! fc-list 2>/dev/null | grep -qiE "wqy|noto.*cjk|source han|simhei|uming"; then
    if command -v apt-get >/dev/null; then
        apt-get update -qq && apt-get install -y -qq fonts-wqy-zenhei || true
    elif command -v dnf >/dev/null; then
        dnf install -y -q wqy-zenhei-fonts || true
    elif command -v pacman >/dev/null; then
        pacman -Sy --noconfirm wqy-zenhei || true
    elif command -v apk >/dev/null; then
        apk add --no-cache font-wqy-zenhei || true
    fi
else
    echo "  已安装"
fi

# ---------------------------------------------------------------- 二进制
say "安装 /usr/local/bin/t50"
install -m 0755 "$BIN" /usr/local/bin/t50
/usr/local/bin/t50 version

# ---------------------------------------------------------------- 权限
say "写入 udev 规则"
cat > /etc/udev/rules.d/99-supvan.rules <<'EOF'
# 硕方 T50Pro（HID 打印通道）
SUBSYSTEM=="hidraw", ATTRS{idVendor}=="1820", ATTRS{idProduct}=="2073", MODE="0660", GROUP="plugdev"
# 同系列其他机型
SUBSYSTEM=="hidraw", ATTRS{idVendor}=="1820", MODE="0660", GROUP="plugdev"
EOF
udevadm control --reload-rules || true
udevadm trigger || true

# ---------------------------------------------------------------- 密钥
gen_key() {
    if command -v openssl >/dev/null 2>&1; then
        openssl rand -hex 24
    else
        od -An -N24 -tx1 /dev/urandom | tr -d ' \n'
    fi
}

install -d -m 0755 "$ENV_DIR"
if [[ -f "$ENV_FILE" ]]; then
    # 保留已有配置，只补缺失项
    set -a
    # shellcheck disable=SC1090
    . "$ENV_FILE"
    set +a
fi
T50_ADDR="${T50_ADDR:-127.0.0.1}"
T50_PORT="${T50_PORT:-8848}"
T50_AUTH="${T50_AUTH:-$(gen_key)}"
T50_DATA="$DATA_DIR"

umask 077
cat > "$ENV_FILE" <<EOF
T50_ADDR=$T50_ADDR
T50_PORT=$T50_PORT
T50_AUTH=$T50_AUTH
T50_DATA=$T50_DATA
EOF
chmod 600 "$ENV_FILE"

# ---------------------------------------------------------------- 服务
say "注册 systemd 服务"
cat > /etc/systemd/system/t50.service <<EOF
[Unit]
Description=Supvan T50Pro Print Service
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=$RUN_USER
SupplementaryGroups=plugdev
EnvironmentFile=$ENV_FILE
ExecStart=/usr/local/bin/t50 serve
Restart=on-failure
RestartSec=3
NoNewPrivileges=true
PrivateTmp=true
ProtectSystem=strict
ProtectHome=true
ReadWritePaths=$DATA_DIR

[Install]
WantedBy=multi-user.target
EOF
systemctl daemon-reload
systemctl enable --now t50.service

# ---------------------------------------------------------------- 自检
say "自检"
sleep 1
if curl -fsS -m 3 -H "X-API-Key: $T50_AUTH" \
    "http://127.0.0.1:${T50_PORT}/api/health" | grep -q '"ok":true'; then
    echo "  服务正常"
else
    echo "  服务未响应，查看: journalctl -u t50 -n 30"
fi
if ls /dev/hidraw* >/dev/null 2>&1; then
    echo "  hidraw 设备: $(ls /dev/hidraw* | tr '\n' ' ')"
else
    echo "  未发现 /dev/hidraw*，请确认打印机已插好"
fi

IP="$(hostname -I 2>/dev/null | awk '{print $1}')"
echo
say "完成"
echo "  命令行 : t50 list"
echo "  本机   : http://127.0.0.1:${T50_PORT}"
echo "  服务   : systemctl status t50"
echo "  API 密钥: $T50_AUTH"
echo "  密钥文件: $ENV_FILE（权限 600）"
echo
echo "  局域网直连：把 $ENV_FILE 里的 T50_ADDR 改为 0.0.0.0，"
echo "  再 systemctl restart t50；不要把 ${T50_PORT} 端口直接暴露到公网。"
