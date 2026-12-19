#include "kb_bridge.hpp"
#include "clipboard_sync.hpp"
#include "config.hpp"
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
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

KbBridgeSession::KbBridgeSession(int fd, std::string clientIp)
    : fd_(fd), clientIp_(std::move(clientIp)) {}

void KbBridgeSession::stop() {
    if (alive_.exchange(false)) {
        sendPacket(KdkWire::CMD_HOST_STOPPED);
        ::shutdown(fd_, SHUT_RDWR);
    }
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

void KbBridgeSession::run() {
    int yes = 1;
    setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));

    const std::string okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-kb\r\nCache-Control: no-cache\r\n\r\n";
    if (!sendAll(reinterpret_cast<const uint8_t*>(okHdr.data()), okHdr.size())) return;

    HostLogger::shared().info("[kb_bridge] START (" + clientIp_ + ")");
    sendPacket(KdkWire::CMD_BRIDGE_CAPS, 0);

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
        } else if (hdr->cmd == KdkWire::CMD_SET_PC_CLIPBOARD && !payload.empty()) {
            std::string txt(payload.begin(), payload.end());
            ClipboardSyncManager::shared().writeUtf8Text(txt, false);
        }
    }

    stop();
    if (hbThread.joinable()) hbThread.join();
    HostLogger::shared().info("[kb_bridge] END (" + clientIp_ + ")");
}

} // namespace d2x
