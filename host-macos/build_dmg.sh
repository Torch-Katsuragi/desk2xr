#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
"$SCRIPT_DIR/build.sh"

APP_BUNDLE="$SCRIPT_DIR/build/Desk2XRHost.app"
STAGE_DIR="$SCRIPT_DIR/build/dmg_stage"
ARCH="$(uname -m)"
VER="$(grep -E 'DESK2XR_HOST_VERSION' "$SCRIPT_DIR/src/Config.swift" | head -n1 | sed -E 's/.*"([^"]+)".*/\1/')"
DMG_NAME="Desk2XRHost-macOS-v${VER}-${ARCH}.dmg"
DMG_OUT="$SCRIPT_DIR/build/$DMG_NAME"

rm -rf "$STAGE_DIR" "$DMG_OUT"
mkdir -p "$STAGE_DIR"
cp -R "$APP_BUNDLE" "$STAGE_DIR/Desk2XRHost.app"
ln -s /Applications "$STAGE_DIR/Applications"

echo "[dmg] Creating $DMG_OUT..."
hdiutil create \
    -volname "Desk2XR Host" \
    -srcfolder "$STAGE_DIR" \
    -ov \
    -format UDZO \
    "$DMG_OUT"

rm -rf "$STAGE_DIR"
echo "[dmg] Done: $DMG_OUT"
ls -lh "$DMG_OUT"
