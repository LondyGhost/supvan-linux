#!/usr/bin/env bash
# packages upgraded in place call postremove first, before the new postinstall.
# Only perform one reload after the removal; never restart the newly installed service.
set -e
if command -v systemctl >/dev/null 2>&1; then
    systemctl daemon-reload >/dev/null 2>&1 || true
fi
exit 0
