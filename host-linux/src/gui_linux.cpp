#include "gui_linux.hpp"
#include "config.hpp"
#include "http_server.hpp"
#include "updater.hpp"
#ifdef HAVE_QRENCODE
#include <qrencode.h>
#endif
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace d2x {

namespace {

bool isPortListening(uint16_t port) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    int rc = ::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
    ::close(fd);
    return rc == 0;
}

std::string buildQrBits(const std::string& text, int& outSize) {
    outSize = 0;
#ifdef HAVE_QRENCODE
    QRcode* qr = QRcode_encodeString(text.c_str(), 0, QR_ECLEVEL_M, QR_MODE_8, 1);
    if (!qr) return "";
    outSize = qr->width;
    std::string bits;
    bits.reserve(static_cast<size_t>(qr->width * qr->width));
    for (int i = 0; i < qr->width * qr->width; ++i) {
        bits.push_back((qr->data[i] & 1) ? '1' : '0');
    }
    QRcode_free(qr);
    return bits;
#else
    (void)text;
    return "";
#endif
}

std::string selfExePath() {
    char buf[4096]{};
    ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    return (n > 0) ? std::string(buf, static_cast<size_t>(n)) : "/usr/bin/desk2xr-host";
}

} // namespace

int runLinuxCompanionUi(uint16_t port) {
    std::unique_ptr<Desk2XRHttpServer> embedded;
    uint16_t activePort = port;
    if (!isPortListening(port)) {
        embedded = std::make_unique<Desk2XRHttpServer>();
        if (!embedded->start(port)) {
            std::fprintf(stderr, "Failed to start Desk2XR host server\n");
            return 1;
        }
        activePort = embedded->tcpPort();
    }

    auto snap = ConfigStore::shared().snapshot();
    auto ips = getLocalIPv4Addresses();
    std::string primaryIp = ips.empty() ? "127.0.0.1" : ips.front();
    std::string qrUrl = makePairingQrUrl(activePort);
    int qrSize = 0;
    std::string qrBits = buildQrBits(qrUrl, qrSize);
    auto upd = HostUpdater::shared().snapshot();
    const char* langEnv = std::getenv("LANG");
    bool isJa = (langEnv && std::string(langEnv).rfind("ja", 0) == 0);

    std::string py = R"PY(
import os, sys, json, subprocess
import gi
gi.require_version('Gtk', '4.0')
from gi.repository import Gtk, Gdk

host_name, addr, pin, ver, qr_size_s, qr_bits, is_ja_s, log_path = sys.argv[1:9]
qr_size = int(qr_size_s)
is_ja = (is_ja_s == '1')

CSS = b"""
window { background-color: #161920; color: #F0F3F8; }
label.title { font-size: 20px; font-weight: 700; color: #FFFFFF; }
label.sub { font-size: 12px; color: #9BA5B4; }
label.pin { font-size: 24px; font-weight: 700; letter-spacing: 4px; color: #FFFFFF; }
button { background: #262B36; color: #F0F3F8; border: 1px solid #3A4252; border-radius: 8px; padding: 8px 14px; }
button:hover { background: #323947; }
"""

def tr(en, ja):
    return ja if is_ja else en

def on_draw(area, cr, width, height):
    cr.set_source_rgb(1, 1, 1)
    cr.rectangle(0, 0, width, height)
    cr.fill()
    if qr_size <= 0 or len(qr_bits) != qr_size * qr_size:
        return
    quiet = 2
    total = qr_size + quiet * 2
    cell = min(width, height) / float(total)
    ox = (width - cell * total) * 0.5
    oy = (height - cell * total) * 0.5
    cr.set_source_rgb(0.06, 0.07, 0.09)
    for y in range(qr_size):
        row = y * qr_size
        for x in range(qr_size):
            if qr_bits[row + x] == '1':
                cr.rectangle(ox + (x + quiet) * cell, oy + (y + quiet) * cell, cell + 0.35, cell + 0.35)
    cr.fill()

def on_activate(app):
    prov = Gtk.CssProvider()
    prov.load_from_data(CSS)
    Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), prov, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)

    win = Gtk.ApplicationWindow(application=app)
    win.set_title("Desk2XR Host")
    win.set_default_size(380, 560)
    win.set_resizable(False)

    box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=12)
    box.set_margin_top(20); box.set_margin_bottom(20)
    box.set_margin_start(24); box.set_margin_end(24)

    title = Gtk.Label(label="Desk2XR Host v" + ver)
    title.add_css_class("title")
    box.append(title)

    sub = Gtk.Label(label=f"{host_name}  •  {addr}")
    sub.add_css_class("sub")
    box.append(sub)

    qr = Gtk.DrawingArea()
    qr.set_content_width(240)
    qr.set_content_height(240)
    qr.set_draw_func(on_draw)
    box.append(qr)

    hint = Gtk.Label(label=tr("Scan this QR code in Desk2XR on your headset", "ヘッドセットの Desk2XR で QR を読み取ってください"))
    hint.add_css_class("sub")
    box.append(hint)

    pin_lbl = Gtk.Label(label=pin)
    pin_lbl.add_css_class("pin")
    box.append(pin_lbl)

    row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
    row.set_halign(Gtk.Align.CENTER)
    copy_btn = Gtk.Button(label=tr("Copy PIN", "PIN をコピー"))
    def on_copy(_b):
        Gdk.Display.get_default().get_clipboard().set(pin)
    copy_btn.connect("clicked", on_copy)
    row.append(copy_btn)

    log_btn = Gtk.Button(label=tr("Open Logs", "ログを開く"))
    def on_log(_b):
        if os.path.exists(log_path):
            subprocess.Popen(["xdg-open", log_path])
    log_btn.connect("clicked", on_log)
    row.append(log_btn)
    box.append(row)

    status_lbl = Gtk.Label(label=tr("Running • PipeWire + Mutter Wayland", "稼働中 • PipeWire + Mutter Wayland"))
    status_lbl.add_css_class("sub")
    box.append(status_lbl)

    auto_chk = Gtk.CheckButton(label=tr("Start automatically on login", "ログイン時に自動起動"))
    rc = subprocess.run(["systemctl", "--user", "is-enabled", "desk2xr-host.service"],
                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
    auto_chk.set_active(rc == 0)
    def on_toggle(btn):
        act = "enable" if btn.get_active() else "disable"
        subprocess.run(["systemctl", "--user", act, "--now", "desk2xr-host.service"],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    auto_chk.connect("toggled", on_toggle)
    auto_chk.set_halign(Gtk.Align.CENTER)
    box.append(auto_chk)

    win.set_child(box)
    win.present()

app = Gtk.Application(application_id="com.k_root.desk2xr.hostui")
app.connect("activate", on_activate)
app.run(None)
)PY";

    std::string addrStr = primaryIp + ":" + std::to_string(activePort);
    std::string logPath = HostLogger::shared().logFilePath().string();
    std::string qrSizeStr = std::to_string(qrSize);
    std::string jaStr = isJa ? "1" : "0";

    pid_t pid = ::fork();
    if (pid == 0) {
        execlp("python3", "python3", "-c", py.c_str(),
               snap.config.server_name.c_str(),
               addrStr.c_str(),
               snap.config.pairing_pin.c_str(),
               upd.currentVersion.c_str(),
               qrSizeStr.c_str(),
               qrBits.c_str(),
               jaStr.c_str(),
               logPath.c_str(),
               static_cast<char*>(nullptr));
        _exit(127);
    }
    int st = 0;
    if (pid > 0) {
        ::waitpid(pid, &st, 0);
    }
    if (embedded) embedded->stop();

    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        std::printf("Desk2XR Linux Host v%s\n  Address: %s\n  PIN: %s\n  QR: %s\n",
                    DESK2XR_HOST_VERSION, addrStr.c_str(), snap.config.pairing_pin.c_str(), qrUrl.c_str());
        printAnsiQrToTerminal(qrUrl);
    }
    return 0;
}

int installUserAutostart() {
    const char* home = std::getenv("HOME");
    if (!home) return 1;
    std::filesystem::path h(home);
    std::filesystem::path unitDir = h / ".config/systemd/user";
    std::filesystem::path appDir = h / ".local/share/applications";
    std::error_code ec;
    std::filesystem::create_directories(unitDir, ec);
    std::filesystem::create_directories(appDir, ec);

    std::string exe = selfExePath();
    {
        std::ofstream ofs(unitDir / "desk2xr-host.service", std::ios::trunc);
        ofs << "[Unit]\n"
            << "Description=Desk2XR Linux Host Service\n"
            << "After=graphical-session.target pipewire.service\n\n"
            << "[Service]\n"
            << "Type=simple\n"
            << "Environment=XDG_RUNTIME_DIR=%t\n"
            << "Environment=DBUS_SESSION_BUS_ADDRESS=unix:path=%t/bus\n"
            << "Environment=WAYLAND_DISPLAY=wayland-0\n"
            << "ExecStart=" << exe << " --no-qr\n"
            << "Restart=on-failure\n"
            << "RestartSec=2\n\n"
            << "[Install]\n"
            << "WantedBy=default.target\n";
    }
    {
        std::ofstream ofs(appDir / "desk2xr-host.desktop", std::ios::trunc);
        ofs << "[Desktop Entry]\n"
            << "Type=Application\n"
            << "Name=Desk2XR Host\n"
            << "Comment=Multi-monitor XR streaming host for Android XR\n"
            << "Exec=" << exe << " --show-ui\n"
            << "Icon=desk2xr-host\n"
            << "Terminal=false\n"
            << "Categories=Utility;Network;\n";
    }
    int r1 = std::system("systemctl --user daemon-reload >/dev/null 2>&1");
    int r2 = std::system("systemctl --user enable --now desk2xr-host.service >/dev/null 2>&1");
    (void)r1;
    (void)r2;
    std::printf("[OK] Installed Desk2XR user autostart service and desktop shortcut (%s)\n", exe.c_str());
    return 0;
}

int uninstallUserAutostart() {
    const char* home = std::getenv("HOME");
    if (!home) return 1;
    int r1 = std::system("systemctl --user disable --now desk2xr-host.service >/dev/null 2>&1");
    (void)r1;
    std::filesystem::path h(home);
    std::error_code ec;
    std::filesystem::remove(h / ".config/systemd/user/desk2xr-host.service", ec);
    std::filesystem::remove(h / ".local/share/applications/desk2xr-host.desktop", ec);
    int r2 = std::system("systemctl --user daemon-reload >/dev/null 2>&1");
    (void)r2;
    std::printf("[OK] Removed Desk2XR user autostart service and desktop shortcut\n");
    return 0;
}

} // namespace d2x
