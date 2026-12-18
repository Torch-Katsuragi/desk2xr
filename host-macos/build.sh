#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build"
APP_BUNDLE="$BUILD_DIR/Desk2XRHost.app"
CONTENTS_DIR="$APP_BUNDLE/Contents"
MACOS_DIR="$CONTENTS_DIR/MacOS"

rm -rf "$BUILD_DIR"
mkdir -p "$MACOS_DIR"

echo "[build] Compiling Obj-C bridge..."
clang -c -O2 -fobjc-arc \
    "$SCRIPT_DIR/src/ObjCBridge/CGVirtualDisplayBridge.m" \
    -o "$BUILD_DIR/CGVirtualDisplayBridge.o"

echo "[build] Compiling Swift sources..."
swiftc -O \
    -import-objc-header "$SCRIPT_DIR/src/ObjCBridge/CGVirtualDisplayBridge.h" \
    "$BUILD_DIR/CGVirtualDisplayBridge.o" \
    "$SCRIPT_DIR/src/Config.swift" \
    "$SCRIPT_DIR/src/I18n.swift" \
    "$SCRIPT_DIR/src/Updater.swift" \
    "$SCRIPT_DIR/src/WireProtocol.swift" \
    "$SCRIPT_DIR/src/InputCrypto.swift" \
    "$SCRIPT_DIR/src/DisplayManager.swift" \
    "$SCRIPT_DIR/src/InputInjector.swift" \
    "$SCRIPT_DIR/src/VideoPipeline.swift" \
    "$SCRIPT_DIR/src/AudioPipeline.swift" \
    "$SCRIPT_DIR/src/ClipboardSync.swift" \
    "$SCRIPT_DIR/src/KbBridge.swift" \
    "$SCRIPT_DIR/src/UsbBridge.swift" \
    "$SCRIPT_DIR/src/Discovery.swift" \
    "$SCRIPT_DIR/src/HttpServer.swift" \
    "$SCRIPT_DIR/src/OnboardingWizard.swift" \
    "$SCRIPT_DIR/src/main.swift" \
    -o "$MACOS_DIR/Desk2XRHost" \
    -framework Foundation \
    -framework AppKit \
    -framework CoreGraphics \
    -framework CoreMedia \
    -framework CoreVideo \
    -framework VideoToolbox \
    -framework ScreenCaptureKit \
    -framework ApplicationServices \
    -framework ImageIO \
    -framework UniformTypeIdentifiers \
    -framework CoreAudio \
    -framework CoreImage \
    -framework CryptoKit \
    -framework ServiceManagement

cp "$SCRIPT_DIR/Info.plist" "$CONTENTS_DIR/Info.plist"

SIGN_ID="${DESK2XR_SIGN_IDENTITY:-}"
if [ -z "$SIGN_ID" ]; then
    if security find-identity -p codesigning 2>/dev/null | grep -q "Desk2XR Local Dev"; then
        SIGN_ID="Desk2XR Local Dev"
    else
        SIGN_ID="-"
    fi
fi
echo "[build] Signing app bundle with identity: $SIGN_ID"
codesign --force --deep --sign "$SIGN_ID" --identifier "com.k-root.desk2xr.host" "$APP_BUNDLE"

echo "[build] Done: $APP_BUNDLE"
