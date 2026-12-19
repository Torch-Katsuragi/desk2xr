#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

VERSION="$(sed -n 's/.*DESK2XR_HOST_VERSION = "\([^"]*\)".*/\1/p' src/config.hpp | head -n1)"
if [[ -z "$VERSION" ]]; then
    echo "ERROR: Could not parse DESK2XR_HOST_VERSION from src/config.hpp" >&2
    exit 1
fi

DEB_ARCH="$(dpkg --print-architecture)"
case "$DEB_ARCH" in
    amd64) PKG_ARCH="x64" ;;
    arm64) PKG_ARCH="arm64" ;;
    *)     PKG_ARCH="$DEB_ARCH" ;;
esac

echo "[package] Building Desk2XR Linux Host v${VERSION} (${DEB_ARCH} / ${PKG_ARCH})..."
chmod +x build.sh
./build.sh

BIN="$SCRIPT_DIR/build/desk2xr-host"
if [[ ! -x "$BIN" ]]; then
    echo "ERROR: Built binary not found at $BIN" >&2
    exit 1
fi

if [[ "${DESK2XR_SKIP_SELFTEST:-0}" != "1" ]]; then
    echo "[package] Running self-test..."
    "$BIN" --self-test
fi

DIST_DIR="$SCRIPT_DIR/dist"
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR"

# ---- 1. Debian package (.deb) ----
DEB_ROOT="$DIST_DIR/deb-root"
mkdir -p \
    "$DEB_ROOT/DEBIAN" \
    "$DEB_ROOT/usr/bin" \
    "$DEB_ROOT/usr/lib/systemd/user" \
    "$DEB_ROOT/usr/lib/udev/rules.d" \
    "$DEB_ROOT/usr/share/applications" \
    "$DEB_ROOT/usr/share/icons/hicolor/scalable/apps" \
    "$DEB_ROOT/usr/share/doc/desk2xr-host"

install -m 0755 "$BIN" "$DEB_ROOT/usr/bin/desk2xr-host"
install -m 0644 packaging/desk2xr-host.service "$DEB_ROOT/usr/lib/systemd/user/desk2xr-host.service"
install -m 0644 packaging/60-desk2xr.rules "$DEB_ROOT/usr/lib/udev/rules.d/60-desk2xr.rules"
install -m 0644 packaging/desk2xr-host.desktop "$DEB_ROOT/usr/share/applications/desk2xr-host.desktop"
install -m 0644 packaging/desk2xr-host.svg "$DEB_ROOT/usr/share/icons/hicolor/scalable/apps/desk2xr-host.svg"
install -m 0644 README.md "$DEB_ROOT/usr/share/doc/desk2xr-host/README.md"

cat > "$DEB_ROOT/DEBIAN/control" <<EOF
Package: desk2xr-host
Version: ${VERSION}
Section: net
Priority: optional
Architecture: ${DEB_ARCH}
Maintainer: Desk2XR <95677091+Torch-Katsuragi@users.noreply.github.com>
Homepage: https://github.com/Torch-Katsuragi/desk2xr
Depends: libc6, libstdc++6, curl, libpipewire-0.3-0t64 | libpipewire-0.3-0, libglib2.0-0t64 | libglib2.0-0, libpulse0, libssl3t64 | libssl3, libavcodec60, libavutil58, libswscale7, libjpeg8 | libjpeg-turbo8, libqrencode4, libva2, libva-drm2
Recommends: wl-clipboard, avahi-utils, adb | android-tools-adb, python3-gi, gir1.2-gtk-4.0
Description: Desk2XR native Linux host for GNOME Wayland
 Streams physical and Mutter virtual displays, audio, input, clipboard,
 virtual gamepad, and spatial keyboard/mouse bridge to Android XR glasses.
EOF

cat > "$DEB_ROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v udevadm >/dev/null 2>&1; then
    udevadm control --reload-rules >/dev/null 2>&1 || true
    udevadm trigger --subsystem-match=misc --sysname-match=uinput >/dev/null 2>&1 || true
    udevadm trigger --subsystem-match=misc --sysname-match=uhid >/dev/null 2>&1 || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications >/dev/null 2>&1 || true
fi
exit 0
EOF
chmod 0755 "$DEB_ROOT/DEBIAN/postinst"

cat > "$DEB_ROOT/DEBIAN/prerm" <<'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications >/dev/null 2>&1 || true
fi
exit 0
EOF
chmod 0755 "$DEB_ROOT/DEBIAN/prerm"

DEB_OUT="$DIST_DIR/Desk2XRHost-Linux-${PKG_ARCH}.deb"
dpkg-deb --build --root-owner-group "$DEB_ROOT" "$DEB_OUT"
rm -rf "$DEB_ROOT"

# ---- 2. Portable archive (.tar.gz) ----
TAR_NAME="Desk2XRHost-Linux-${PKG_ARCH}"
TAR_ROOT="$DIST_DIR/$TAR_NAME"
mkdir -p "$TAR_ROOT/packaging"
install -m 0755 "$BIN" "$TAR_ROOT/desk2xr-host"
install -m 0644 packaging/desk2xr-host.service "$TAR_ROOT/packaging/desk2xr-host.service"
install -m 0644 packaging/60-desk2xr.rules "$TAR_ROOT/packaging/60-desk2xr.rules"
install -m 0644 packaging/desk2xr-host.desktop "$TAR_ROOT/packaging/desk2xr-host.desktop"
install -m 0644 packaging/desk2xr-host.svg "$TAR_ROOT/packaging/desk2xr-host.svg"
install -m 0644 README.md "$TAR_ROOT/README.md"

cat > "$TAR_ROOT/install.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
mkdir -p "$HOME/.local/bin" "$HOME/.config/systemd/user" "$HOME/.local/share/applications" "$HOME/.local/share/icons/hicolor/scalable/apps"
install -m 0755 "$SRC/desk2xr-host" "$HOME/.local/bin/desk2xr-host"
sed "s|/usr/bin/desk2xr-host|$HOME/.local/bin/desk2xr-host|g" "$SRC/packaging/desk2xr-host.service" > "$HOME/.config/systemd/user/desk2xr-host.service"
sed "s|/usr/bin/desk2xr-host|$HOME/.local/bin/desk2xr-host|g" "$SRC/packaging/desk2xr-host.desktop" > "$HOME/.local/share/applications/desk2xr-host.desktop"
install -m 0644 "$SRC/packaging/desk2xr-host.svg" "$HOME/.local/share/icons/hicolor/scalable/apps/desk2xr-host.svg"
if [[ -w /etc/udev/rules.d ]]; then
    install -m 0644 "$SRC/packaging/60-desk2xr.rules" /etc/udev/rules.d/60-desk2xr.rules
    udevadm control --reload-rules >/dev/null 2>&1 || true
else
    echo "NOTE: Run 'sudo cp $SRC/packaging/60-desk2xr.rules /etc/udev/rules.d/ && sudo udevadm control --reload-rules && sudo udevadm trigger' to enable virtual gamepad/uhid permissions."
fi
systemctl --user daemon-reload >/dev/null 2>&1 || true
echo "Installed Desk2XR Linux Host to $HOME/.local/bin/desk2xr-host"
echo "Enable autostart: systemctl --user enable --now desk2xr-host.service"
EOF
chmod 0755 "$TAR_ROOT/install.sh"

cat > "$TAR_ROOT/uninstall.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
systemctl --user disable --now desk2xr-host.service >/dev/null 2>&1 || true
rm -f "$HOME/.config/systemd/user/desk2xr-host.service"
rm -f "$HOME/.local/share/applications/desk2xr-host.desktop"
rm -f "$HOME/.local/share/icons/hicolor/scalable/apps/desk2xr-host.svg"
rm -f "$HOME/.local/bin/desk2xr-host"
systemctl --user daemon-reload >/dev/null 2>&1 || true
echo "Uninstalled Desk2XR Linux Host user files."
EOF
chmod 0755 "$TAR_ROOT/uninstall.sh"

TAR_OUT="$DIST_DIR/${TAR_NAME}.tar.gz"
tar -C "$DIST_DIR" -czf "$TAR_OUT" "$TAR_NAME"
rm -rf "$TAR_ROOT"

echo "[package] Created:"
ls -lh "$DEB_OUT" "$TAR_OUT"
