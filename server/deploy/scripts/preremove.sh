#!/usr/bin/env bash
# 卸载前脚本：停止服务
set -e
systemctl stop t50.service 2>/dev/null || true
systemctl disable t50.service 2>/dev/null || true
exit 0
