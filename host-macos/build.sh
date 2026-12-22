#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build"
APP_BUNDLE="$BUILD_DIR/Desk2XRHost.app"
CONTENTS_DIR="$APP_BUNDLE/Contents"
MACOS_DIR="$CONTENTS_DIR/MacOS"
TARGET="arm64-apple-macos14.0"

rm -rf "$BUILD_DIR"
mkdir -p "$MACOS_DIR"

echo "[build] Compiling Obj-C / Obj-C++ bridges ($TARGET)..."
clang -target "$TARGET" -c -O2 -fobjc-arc \
    "$SCRIPT_DIR/src/ObjCBridge/CGVirtualDisplayBridge.m" \
    -o "$BUILD_DIR/CGVirtualDisplayBridge.o"
clang++ -target "$TARGET" -std=c++20 -c -O2 -fobjc-arc \
    "$SCRIPT_DIR/src/ObjCBridge/XrMediaCoreBridge.mm" \
    -o "$BUILD_DIR/XrMediaCoreBridge.o"

echo "[build] Compiling Swift sources ($TARGET)..."
swiftc -O -target "$TARGET" \
    -import-objc-header "$SCRIPT_DIR/src/ObjCBridge/CGVirtualDisplayBridge.h" \
    "$BUILD_DIR/CGVirtualDisplayBridge.o" \
    "$BUILD_DIR/XrMediaCoreBridge.o" \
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
    "$SCRIPT_DIR/src/McpServer.swift" \
    "$SCRIPT_DIR/src/XrViewWindowMac.swift" \
    "$SCRIPT_DIR/src/XrMediaHubMac.swift" \
    "$SCRIPT_DIR/src/HttpServer.swift" \
    "$SCRIPT_DIR/src/E2ETestMac.swift" \
    "$SCRIPT_DIR/src/OnboardingWizard.swift" \
    "$SCRIPT_DIR/src/main.swift" \
    -o "$MACOS_DIR/Desk2XRHost" \
    -framework Foundation \
    -framework AppKit \
    -framework AVFoundation \
    -framework CoreGraphics \
    -framework CoreMedia \
    -framework CoreVideo \
    -framework VideoToolbox \
    -framework ScreenCaptureKit \
    -framework ApplicationServices \
    -framework ImageIO \
    -framework UniformTypeIdentifiers \
    -framework CoreAudio \
    -framework AudioToolbox \
    -framework CoreImage \
    -framework CryptoKit \
    -framework ServiceManagement \
    -lc++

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
