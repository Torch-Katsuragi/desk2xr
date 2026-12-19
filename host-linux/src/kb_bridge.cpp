#include "kb_bridge.hpp"
#include "clipboard_sync.hpp"
#include "config.hpp"
#include "vk_keymap.hpp"
#include <linux/input.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace d2x {

namespace KdkWire {

std::vector<uint8_t> encodePacket(uint16_t cmd, uint16_t arg1, const std::vector<uint8_t>& payload) {
    size_t plen = std::min<size_t>(payload.size(), 65536);
    std::vector<uint8_t> out;
    out.reserve(12 + plen);
    appendLE32(out, WireMagic::KDK1);
    appendLE16(out, cmd);
    appendLE16(out, arg1);
    appendLE32(out, static_cast<uint32_t>(plen));
    if (plen > 0) out.insert(out.end(), payload.begin(), payload.begin() + static_cast<ptrdiff_t>(plen));
    return out;
}

std::optional<Header> parseHeader(const uint8_t* data, size_t len) {
    if (len < 12) return std::nullopt;
    if (readLE32(data) != WireMagic::KDK1) return std::nullopt;
    Header h;
    h.cmd = readLE16(data + 4);
    h.arg1 = readLE16(data + 6);
    h.payloadLen = readLE32(data + 8);
    return h;
}

} // namespace KdkWire

namespace {

bool testBit(const unsigned long* arr, int bit) {
    return (arr[bit / (sizeof(unsigned long) * 8)] & (1UL << (bit % (sizeof(unsigned long) * 8)))) != 0;
}

std::vector<int> openPhysicalEvdevFds() {
    std::vector<int> fds;
    DIR* dir = ::opendir("/dev/input");
    if (!dir) return fds;
    struct dirent* ent = nullptr;
    while ((ent = ::readdir(dir)) != nullptr) {
        if (std::strncmp(ent->d_name, "event", 5) != 0) continue;
        std::string path = std::string("/dev/input/") + ent->d_name;
        int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;

        char name[256]{};
        if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) < 0) {
            ::close(fd);
            continue;
        }
        std::string nstr(name);
        if (nstr.find("Desk2XR") != std::string::npos ||
            nstr.find("X-Box 360 pad") != std::string::npos ||
            nstr.find("uhid") != std::string::npos) {
            ::close(fd);
            continue;
        }

        unsigned long evBits[(EV_MAX + 63) / 64]{};
        if (ioctl(fd, EVIOCGBIT(0, sizeof(evBits)), evBits) < 0) {
            ::close(fd);
            continue;
        }
        bool isKb = testBit(evBits, EV_KEY);
        bool isRel = testBit(evBits, EV_REL);
        if (isKb || isRel) {
            fds.push_back(fd);
        } else {
            ::close(fd);
        }
    }
    ::closedir(dir);
    return fds;
}

} // namespace

KbBridgeSession::KbBridgeSession(int fd, std::string clientIp, int adbPort, int mousePct, int wheelPct)
    : fd_(fd),
      clientIp_(std::move(clientIp)),
      adbPort_(adbPort),
      mousePct_(std::clamp(mousePct > 0 ? mousePct : 100, 25, 300)),
      wheelPct_(std::clamp(wheelPct > 0 ? wheelPct : 100, 25, 250)) {}

void KbBridgeSession::stop() {
    if (alive_.exchange(false)) {
        sendPacket(KdkWire::CMD_HOST_STOPPED);
        ::shutdown(fd_, SHUT_RDWR);
    }
}

void KbBridgeSession::notifyClipboardChanged(const std::string& kind, const std::string& hash) {
    if (!alive_.load() || kind.empty() || hash.empty()) return;
    std::string meta = kind + ":" + hash;
    std::vector<uint8_t> payload(meta.begin(), meta.end());
    sendPacket(KdkWire::CMD_CLIPBOARD_CHANGED, 0, payload);
}

bool KbBridgeSession::sendAll(const uint8_t* data, size_t len) {
    std::lock_guard<std::mutex> lk(sendMu_);
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = ::send(fd_, data + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool KbBridgeSession::sendPacket(uint16_t cmd, uint16_t arg1, const std::vector<uint8_t>& payload) {
    auto pkt = KdkWire::encodePacket(cmd, arg1, payload);
    return sendAll(pkt.data(), pkt.size());
}

bool KbBridgeSession::recvExact(uint8_t* buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        ssize_t n = ::recv(fd_, buf + got, len - got, 0);
        if (n <= 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

void KbBridgeSession::evdevLoop() {
    auto fds = openPhysicalEvdevFds();
    if (fds.empty()) {
        HostLogger::shared().info("[kb_bridge] No readable /dev/input/event* devices; clipboard-only bridge active");
        return;
    }

    bool uhidOk = uhid_.start(clientIp_, adbPort_);
    uint16_t caps = uhidOk ? 0x02 : 0x00;
    sendPacket(KdkWire::CMD_BRIDGE_CAPS, caps);

    bool ctrlHeld = false, altHeld = false, shiftHeld = false;
    uint8_t btnMask = 0;
    int pendingDx = 0, pendingDy = 0, pendingWheel = 0, pendingHwheel = 0;

    std::vector<struct pollfd> pfds;
    pfds.reserve(fds.size());
    for (int f : fds) pfds.push_back({f, POLLIN, 0});

    while (alive_.load()) {
        int prc = ::poll(pfds.data(), pfds.size(), 50);
        if (prc <= 0) continue;

        uint16_t ef = editorFlags_.load();
        bool extActive = (ef & KdkWire::EDITOR_FLAG_ACTIVE) && (ef & KdkWire::EDITOR_FLAG_EXTERNAL_WIN);
        bool remoteLocked = (ef & KdkWire::EDITOR_FLAG_REMOTE_LOCKED) != 0;

        for (auto& pfd : pfds) {
            if (!(pfd.revents & POLLIN)) continue;
            struct input_event ev{};
            while (::read(pfd.fd, &ev, sizeof(ev)) == sizeof(ev)) {
                if (ev.type == EV_KEY) {
                    bool isDown = (ev.value != 0);
                    if (ev.code == KEY_LEFTCTRL || ev.code == KEY_RIGHTCTRL) ctrlHeld = isDown;
                    else if (ev.code == KEY_LEFTALT || ev.code == KEY_RIGHTALT) altHeld = isDown;
                    else if (ev.code == KEY_LEFTSHIFT || ev.code == KEY_RIGHTSHIFT) shiftHeld = isDown;

                    // Global shortcut: Ctrl+Alt+Shift+Home summons Launcher
                    if (isDown && ev.code == KEY_HOME && ctrlHeld && altHeld && shiftHeld) {
                        sendPacket(KdkWire::CMD_SUMMON_LAUNCHER, 0);
                        continue;
                    }
                    // Emergency release: Ctrl+Alt+Shift+Esc
                    if (isDown && ev.code == KEY_ESC && ctrlHeld && altHeld && shiftHeld) {
                        uhid_.releaseAll();
                        btnMask = 0;
                        continue;
                    }

                    // Mouse buttons
                    int btnBit = 0;
                    if (ev.code == BTN_LEFT) btnBit = 0x01;
                    else if (ev.code == BTN_RIGHT) btnBit = 0x02;
                    else if (ev.code == BTN_MIDDLE) btnBit = 0x04;
                    else if (ev.code == BTN_SIDE) btnBit = 0x08;
                    else if (ev.code == BTN_EXTRA) btnBit = 0x10;
                    if (btnBit != 0) {
                        if (isDown) btnMask |= static_cast<uint8_t>(btnBit);
                        else btnMask &= static_cast<uint8_t>(~btnBit);
                        if (remoteLocked) {
                            std::vector<uint8_t> pl(6, 0);
                            uint16_t arg1 = RelMouse::HAS_BTN_MASK | btnMask;
                            sendPacket(KdkWire::CMD_REMOTE_MOUSE_REL, arg1, pl);
                        } else if (uhid_.isConnected() && extActive) {
                            uhid_.setMouseButtons(btnMask);
                        }
                        continue;
                    }

                    if (uhid_.isConnected() && extActive) {
                        uhid_.setKeyEvdev(ev.code, isDown);
                    } else if ((ef & KdkWire::EDITOR_FLAG_REMOTE_STREAM) != 0) {
                        uint16_t vk = mapLinuxKeyToWinVk(ev.code);
                        if (vk != 0) {
                            uint16_t arg1 = vk | (isDown ? 0x0100 : 0);
                            sendPacket(KdkWire::CMD_RAW_KEY, arg1, {0, 0});
                        }
                    }
                } else if (ev.type == EV_REL) {
                    if (ev.code == REL_X) pendingDx += ev.value;
                    else if (ev.code == REL_Y) pendingDy += ev.value;
                    else if (ev.code == REL_WHEEL) pendingWheel += ev.value;
                    else if (ev.code == REL_HWHEEL) pendingHwheel += ev.value;
                } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                    if (pendingDx != 0 || pendingDy != 0 || pendingWheel != 0 || pendingHwheel != 0) {
                        double ms = mousePct_.load() / 100.0;
                        double ws = wheelPct_.load() / 100.0;
                        int sdx = static_cast<int>(std::lround(pendingDx * ms));
                        int sdy = static_cast<int>(std::lround(pendingDy * ms));
                        int sw = pendingWheel != 0 ? static_cast<int>(std::lround(pendingWheel * ws)) : 0;
                        int shw = pendingHwheel != 0 ? static_cast<int>(std::lround(pendingHwheel * ws)) : 0;
                        if (remoteLocked) {
                            std::vector<uint8_t> pl;
                            appendLE16(pl, static_cast<uint16_t>(static_cast<int16_t>(std::clamp(sdx, -32767, 32767))));
                            appendLE16(pl, static_cast<uint16_t>(static_cast<int16_t>(std::clamp(sdy, -32767, 32767))));
                            pl.push_back(static_cast<uint8_t>(static_cast<int8_t>(std::clamp(sw, -127, 127))));
                            pl.push_back(static_cast<uint8_t>(static_cast<int8_t>(std::clamp(shw, -127, 127))));
                            sendPacket(KdkWire::CMD_REMOTE_MOUSE_REL, RelMouse::HAS_BTN_MASK | btnMask, pl);
                        } else if (uhid_.isConnected() && extActive) {
                            uhid_.pushMouseDelta(sdx, sdy, sw, shw);
                        }
                        pendingDx = pendingDy = pendingWheel = pendingHwheel = 0;
                    }
                }
            }
        }
    }

    uhid_.stop();
    for (int f : fds) ::close(f);
}

void KbBridgeSession::run() {
    int yes = 1;
    setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));

    const std::string okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-kb\r\nCache-Control: no-cache\r\n\r\n";
    if (!sendAll(reinterpret_cast<const uint8_t*>(okHdr.data()), okHdr.size())) return;

    HostLogger::shared().info("[kb_bridge] START (" + clientIp_ + ")");
    sendPacket(KdkWire::CMD_BRIDGE_CAPS, 0);

    evdevThread_ = std::thread(&KbBridgeSession::evdevLoop, this);

    std::thread hbThread([this]() {
        while (alive_.load()) {
            for (int i = 0; i < 40 && alive_.load(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            if (!alive_.load()) break;
            if (!sendPacket(KdkWire::CMD_HEARTBEAT)) {
                stop();
                break;
            }
        }
    });

    uint8_t hdrBuf[12];
    while (alive_.load()) {
        if (!recvExact(hdrBuf, 12)) break;
        auto hdr = KdkWire::parseHeader(hdrBuf, 12);
        if (!hdr || hdr->payloadLen > 65536) break;
        std::vector<uint8_t> payload(hdr->payloadLen);
        if (hdr->payloadLen > 0 && !recvExact(payload.data(), hdr->payloadLen)) break;

        if (hdr->cmd == KdkWire::CMD_CLIENT_STOP) {
            break;
        } else if (hdr->cmd == KdkWire::CMD_EDITOR_STATE) {
            editorFlags_.store(hdr->arg1);
        } else if (hdr->cmd == KdkWire::CMD_SET_SENSITIVITY && payload.size() >= 4) {
            int mp = static_cast<int>(readLE16(payload.data()));
            int wp = static_cast<int>(readLE16(payload.data() + 2));
            mousePct_.store(std::clamp(mp, 25, 300));
            wheelPct_.store(std::clamp(wp, 25, 250));
        } else if (hdr->cmd == KdkWire::CMD_SET_PC_CLIPBOARD && !payload.empty()) {
            std::string txt(payload.begin(), payload.end());
            ClipboardSyncManager::shared().writeUtf8Text(txt, false);
        }
    }

    stop();
    if (evdevThread_.joinable()) evdevThread_.join();
    if (hbThread.joinable()) hbThread.join();
    HostLogger::shared().info("[kb_bridge] END (" + clientIp_ + ")");
}

} // namespace d2x
