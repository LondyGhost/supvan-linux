#!/usr/bin/env bash
# deb/rpm 安装后脚本：重载 udev、启动服务
set -e
systemctl daemon-reload 2>/dev/null || true
udevadm control --reload-rules 2>/dev/null || true
udevadm trigger 2>/dev/null || true
systemctl enable --now t50.service 2>/dev/null || true
exit 0
