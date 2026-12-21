#!/bin/sh
# 安装/升级后刷新桌面菜单与图标缓存，让开始菜单立即显示客户端图标。
# 缺这些工具的精简系统或桌面自己会刷新时静默跳过，不影响安装。
if command -v gtk-update-icon-cache >/dev/null 2>&1 && [ -d /usr/share/icons/hicolor ]; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1 && [ -d /usr/share/applications ]; then
    update-desktop-database -q /usr/share/applications >/dev/null 2>&1 || true
fi
exit 0
