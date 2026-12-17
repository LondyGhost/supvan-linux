#!/usr/bin/env bash
# DEB / RPM / Arch 安装与升级后脚本。不初始化配置、不更改监听地址或访问密钥。
set -e
if command -v systemctl >/dev/null 2>&1; then
    systemctl daemon-reload >/dev/null 2>&1 || true
    unit=/etc/systemd/system/t50.service
    if [[ -f "$unit" ]] && [[ ! -L "$unit" ]] && grep -q '^ExecStart=/usr/local/bin/t50 serve' "$unit"; then
        # 兼容从旧一键 install.sh 升级；用户配置和其它单元不动。
        rm -f "$unit"
        systemctl daemon-reload >/dev/null 2>&1 || true
    fi
    if getent group plugdev >/dev/null 2>&1; then
        usermod -aG plugdev t50 >/dev/null 2>&1 || true
    fi
    # 不改动停用的服务。用户已启用的 t50 在升级后尝试启动新版本。
    if [[ -f /lib/systemd/system/t50.service ]] && systemctl is-enabled --quiet t50.service >/dev/null 2>&1; then
        systemctl restart t50.service >/dev/null 2>&1 || true
    fi
fi
if command -v udevadm >/dev/null 2>&1; then
    udevadm control --reload-rules >/dev/null 2>&1 || true
    udevadm trigger >/dev/null 2>&1 || true
fi
exit 0
