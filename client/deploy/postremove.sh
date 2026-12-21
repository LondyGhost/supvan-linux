#!/bin/sh
# 卸载后清掉缓存里的旧菜单项和图标，避免开始菜单留下空图标。
if command -v gtk-update-icon-cache >/dev/null 2>&1 && [ -d /usr/share/icons/hicolor ]; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1 && [ -d /usr/share/applications ]; then
    update-desktop-database -q /usr/share/applications >/dev/null 2>&1 || true
fi
exit 0
