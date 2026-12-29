#include "http_server.hpp"
#include "audio_pipeline.hpp"
#include "clipboard_sync.hpp"
#include "config.hpp"
#include "tsbridge_linux.hpp"
#include "gamepad_uinput.hpp"
#include "input_crypto.hpp"
#include "kb_bridge.hpp"
#include "mutter_backend.hpp"
#include "uhid_adb.hpp"
#include "updater.hpp"
#include "video_encoder.hpp"
#include "watchdog.hpp"
#include "xr_media_hub_linux.hpp"
#ifdef HAVE_QRENCODE
#include <qrencode.h>
#endif
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <openssl/rand.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace d2x {

namespace {

bool sendAllBytes(int fd, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = ::send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool sendAllStr(int fd, const std::string& s) {
    return sendAllBytes(fd, reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

bool recvExactBytes(int fd, uint8_t* buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        ssize_t n = ::recv(fd, buf + got, len - got, 0);
        if (n <= 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

void sendHttpJson(int fd, int status, const char* reason, const std::string& json) {
    std::string hdr = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n"
                      "Content-Type: application/json; charset=utf-8\r\n"
                      "Content-Length: " + std::to_string(json.size()) + "\r\n"
                      "Connection: close\r\n\r\n";
    sendAllStr(fd, hdr);
    sendAllStr(fd, json);
}

bool readHttpHeaders(int fd, std::string& hdrOut, std::vector<uint8_t>& initialBody) {
    struct timeval tv{10, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    std::vector<uint8_t> buf;
    uint8_t chunk[4096];
    const std::string delim = "\r\n\r\n";
    while (buf.size() < 32768) {
        ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
        if (n <= 0) return false;
        buf.insert(buf.end(), chunk, chunk + n);
        auto it = std::search(buf.begin(), buf.end(), delim.begin(), delim.end());
        if (it != buf.end()) {
            hdrOut.assign(buf.begin(), it);
            initialBody.assign(it + 4, buf.end());
            struct timeval noTv{0, 0};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &noTv, sizeof(noTv));
            return true;
        }
    }
    return false;
}

std::vector<uint8_t> readRemainingBody(int fd, const std::vector<uint8_t>& initial, size_t totalLen) {
    std::vector<uint8_t> out = initial;
    if (out.size() > totalLen) {
        out.resize(totalLen);
        return out;
    }
    uint8_t chunk[8192];
    while (out.size() < totalLen) {
        size_t need = std::min(sizeof(chunk), totalLen - out.size());
        ssize_t n = ::recv(fd, chunk, need, 0);
        if (n <= 0) break;
        out.insert(out.end(), chunk, chunk + n);
    }
    return out;
}

std::string urlDecode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            char h[3] = {s[i + 1], s[i + 2], 0};
            out.push_back(static_cast<char>(std::strtol(h, nullptr, 16)));
            i += 2;
        } else if (s[i] == '+') {
            out.push_back(' ');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::string queryParam(const std::string& target, const std::string& key) {
    size_t q = target.find('?');
    if (q == std::string::npos) return "";
    std::string qs = target.substr(q + 1);
    size_t start = 0;
    while (start < qs.size()) {
        size_t amp = qs.find('&', start);
        std::string pair = qs.substr(start, amp == std::string::npos ? std::string::npos : (amp - start));
        size_t eq = pair.find('=');
        if (eq != std::string::npos && pair.substr(0, eq) == key) {
            return urlDecode(pair.substr(eq + 1));
        }
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    return "";
}

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimWs(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string extractToken(const std::unordered_map<std::string, std::string>& headers, const std::string& target) {
    std::string qTok = queryParam(target, "token");
    if (!qTok.empty()) return qTok;
    if (auto it = headers.find("authorization"); it != headers.end()) {
        std::string low = toLower(it->second);
        if (low.rfind("bearer ", 0) == 0) {
            return trimWs(it->second.substr(7));
        }
    }
    return "";
}

bool spawnDetached(const std::vector<std::string>& args) {
    if (args.empty()) return false;
    pid_t pid = ::fork();
    if (pid < 0) return false;
    if (pid == 0) {
        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        int devNull = ::open("/dev/null", O_RDWR);
        if (devNull >= 0) {
            ::dup2(devNull, STDIN_FILENO);
            ::dup2(devNull, STDOUT_FILENO);
            ::dup2(devNull, STDERR_FILENO);
            if (devNull > 2) ::close(devNull);
        }
        ::execvp(argv[0], argv.data());
        _exit(127);
    }
    return true;
}

void runAdbReverseForSerial(const std::string& serial, uint16_t tcpPort) {
    auto runOne = [&](uint16_t remotePort) -> bool {
        pid_t pid = ::fork();
        if (pid < 0) return false;
        if (pid == 0) {
            int devNull = ::open("/dev/null", O_RDWR);
            if (devNull >= 0) {
                ::dup2(devNull, STDIN_FILENO);
                ::dup2(devNull, STDOUT_FILENO);
                ::dup2(devNull, STDERR_FILENO);
                if (devNull > 2) ::close(devNull);
            }
            std::string remote = "tcp:" + std::to_string(remotePort);
            std::string local = "tcp:" + std::to_string(tcpPort);
            const char* argv[] = {"adb", "-s", serial.c_str(), "reverse", remote.c_str(), local.c_str(), nullptr};
            ::execvp("adb", const_cast<char* const*>(argv));
            _exit(127);
        }
        int status = 0;
        if (::waitpid(pid, &status, 0) < 0) return false;
        return WIFEXITED(status) && WEXITSTATUS(status) == 0;
    };
    if (!runOne(tcpPort)) {
        return;
    }
    if (tcpPort != DESK2XR_DEFAULT_TCP_PORT) {
        (void)runOne(DESK2XR_DEFAULT_TCP_PORT);
    }
}

void dispatchKdiInput(
    uint64_t sessionId,
    const std::string& monitorId,
    const KdiPacket& pkt,
    const std::function<void()>& onRequestIdr
) {
    auto& dm = MutterDisplayManager::shared();
    const uint16_t baseCmd = pkt.cmd & 0x00FF;
    switch (baseCmd) {
        case KdiCmd::REQUEST_IDR:
            if (onRequestIdr) onRequestIdr();
            break;
        case KdiCmd::WINDOW_FOCUS:
            if (pkt.buttonOrDelta == 0) {
                dm.cancelTouchSession(sessionId);
                dm.releaseAllInputs();
            }
            break;
        case KdiCmd::MOUSE_MOVE:
            dm.injectMouseMove(monitorId, pkt.normX, pkt.normY);
            break;
        case KdiCmd::MOUSE_DOWN:
            dm.injectMouseButton(monitorId, pkt.buttonOrDelta, true, pkt.normX, pkt.normY);
            break;
        case KdiCmd::MOUSE_UP:
            dm.injectMouseButton(monitorId, pkt.buttonOrDelta, false, pkt.normX, pkt.normY);
            break;
        case KdiCmd::MOUSE_REL:
            dm.injectMouseRelative(pkt.buttonOrDelta, pkt.normX, pkt.normY);
            break;
        case KdiCmd::MOUSE_WHEEL:
            dm.injectWheel(monitorId, pkt.buttonOrDelta, false, pkt.normX, pkt.normY);
            break;
        case KdiCmd::MOUSE_HWHEEL:
            dm.injectWheel(monitorId, pkt.buttonOrDelta, true, pkt.normX, pkt.normY);
            break;
        case KdiCmd::TOUCH_DOWN:
        case KdiCmd::TOUCH_MOVE:
        case KdiCmd::TOUCH_UP:
        case KdiCmd::TOUCH_CANCEL:
            dm.injectTouch(sessionId, monitorId, pkt.cmd, pkt.buttonOrDelta, pkt.normX, pkt.normY);
            break;
        case KdiCmd::KEY_EVENT: {
            uint16_t raw = static_cast<uint16_t>(pkt.buttonOrDelta);
            uint16_t vk = raw & 0xFFu;
            bool isDown = (raw & 0x0100u) != 0;
            uint16_t rawScan = (pkt.normX > 0.5f && pkt.normX < 256.0f)
                ? static_cast<uint16_t>(pkt.normX + 0.5f)
                : 0u;
            dm.injectKeyVk(vk, isDown, rawScan);
            break;
        }
        case KdiCmd::UNICODE_CHAR:
            dm.injectUnicodeUnit(static_cast<uint16_t>(pkt.buttonOrDelta));
            break;
        default:
            break;
    }
}

void processV2Plain(
    uint8_t chan,
    uint16_t type,
    const std::vector<uint8_t>& plain,
    const std::shared_ptr<UdpSessionTarget>& target
) {
    if (!target) return;
    if (chan == ProtoV2::CHAN_INPUT && plain.size() == 12) {
        target->handlePlainKdi12(plain.data(), false);
    } else if (chan == ProtoV2::CHAN_FEEDBACK && type == ProtoV2::TYPE_FEEDBACK_METRICS) {
        if (auto fb = D2xFeedbackPayload::parse(plain.data(), plain.size())) {
            if (target->onFeedback) target->onFeedback(*fb);
        }
    } else if (chan == ProtoV2::CHAN_DECK && plain.size() == 8) {
        if (auto dp = D2xDeckPayload::parse(plain.data(), plain.size())) {
            if (target->onDeck) target->onDeck(*dp, type);
        }
    } else if (chan == ProtoV2::CHAN_GAMEPAD && type == ProtoV2::TYPE_GAMEPAD_STATE && plain.size() == 16) {
        if (auto gp = D2xGamepadPayload::parse(plain.data(), plain.size())) {
            if (target->onGamepad) target->onGamepad(*gp);
        }
    }
}

} // namespace

std::string makePairingQrUrl(uint16_t port) {
    auto snap = ConfigStore::shared().snapshot();
    auto ipsVec = pickPairingQrIps(mergeEffectiveHostIps(getLocalIPv4Addresses(), TsBridgeSupervisor::shared().activeTailscaleIp()));
    std::string ips;
    for (size_t i = 0; i < ipsVec.size(); ++i) {
        if (i > 0) ips += ",";
        ips += ipsVec[i];
    }
    std::string encName = urlEncodeQueryValue(snap.config.server_name.empty() ? "Ubuntu" : snap.config.server_name);
    std::string vdd = MutterDisplayManager::shared().isVddAvailable() ? "1" : "0";
    std::string codec = VideoStreamPipeline::recommendedCodec();
    return "desk2xr://pair?id=" + snap.config.host_id +
           "&n=" + encName +
           "&p=" + std::to_string(port) +
           "&ip=" + ips +
           "&k=" + snap.otk +
           "&pin=" + snap.config.pairing_pin +
           "&c=" + codec + "&vdd=" + vdd;
}

void printAnsiQrToTerminal(const std::string& text) {
#ifdef HAVE_QRENCODE
    QRcode* qr = QRcode_encodeString(text.c_str(), 0, QR_ECLEVEL_M, QR_MODE_8, 1);
    if (!qr) return;
    const int w = qr->width;
    const int quiet = 2;
    auto isDark = [&](int x, int y) -> bool {
        if (x < 0 || y < 0 || x >= w || y >= w) return false;
        return (qr->data[y * w + x] & 1) != 0;
    };
    std::fputs("\n", stdout);
    for (int y = -quiet; y < w + quiet; y += 2) {
        std::fputs("  ", stdout);
        for (int x = -quiet; x < w + quiet; ++x) {
            bool top = isDark(x, y);
            bool bot = isDark(x, y + 1);
            if (!top && !bot) std::fputs("\xE2\x96\x88", stdout);
            else if (!top && bot) std::fputs("\xE2\x96\x80", stdout);
            else if (top && !bot) std::fputs("\xE2\x96\x84", stdout);
            else std::fputs(" ", stdout);
        }
        std::fputs("\n", stdout);
    }
    std::fputs("\n", stdout);
    std::fflush(stdout);
    QRcode_free(qr);
#endif
}

Desk2XRHttpServer::~Desk2XRHttpServer() {
    stop();
}

size_t Desk2XRHttpServer::activeSessionCount() {
    std::lock_guard<std::mutex> lk(sessionsMu_);
    return activeStops_.size();
}

bool Desk2XRHttpServer::shouldLog401(const std::string& clientIp, const std::string& path) {
    const std::string key = clientIp + "|" + path;
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lk(warnMu_);
    auto it = last401Log_.find(key);
    if (it != last401Log_.end() && (now - it->second) < std::chrono::seconds(5)) {
        return false;
    }
    if (last401Log_.size() > 256) last401Log_.clear();
    last401Log_[key] = now;
    return true;
}

void Desk2XRHttpServer::broadcastClipboardChanged(const std::string& kind, const std::string& hash) {
    std::vector<std::shared_ptr<KbBridgeSession>> sessions;
    {
        std::lock_guard<std::mutex> lk(sessionsMu_);
        sessions.reserve(activeKbSessions_.size());
        for (auto& kv : activeKbSessions_) sessions.push_back(kv.second);
    }
    for (auto& kb : sessions) {
        kb->notifyClipboardChanged(kind, hash);
    }
}

bool Desk2XRHttpServer::start(uint16_t preferredPort) {
    ::signal(SIGPIPE, SIG_IGN);
    MutterDisplayManager::shared().init();
    XrMediaHubLinux::shared().startMediaHttpServer(49164u, true, true);

    const std::vector<uint16_t> candidates = {preferredPort, 49154, 49155, 49156, 49157, 49158, 49159, 49160};
    int boundFd = -1;
    for (uint16_t port : candidates) {
        int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
        if (fd < 0) continue;
        int yes = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(port);
        if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0 && ::listen(fd, 32) == 0) {
            boundFd = fd;
            tcpPort_ = port;
            break;
        }
        ::close(fd);
    }

    if (boundFd < 0) {
        HostLogger::shared().err("[server] Failed to bind any TCP port");
        return false;
    }

    listenFd_ = boundFd;
    running_.store(true);

    discovery_ = std::make_unique<DiscoveryService>(tcpPort_, udpPort_);
    discovery_->start();

    auto& clip = ClipboardSyncManager::shared();
    clip.setHasActiveClientsCallback([this]() { return activeSessionCount() > 0; });
    clip.setOnChangedCallback([this](const std::string& kind, const std::string& hash) {
        broadcastClipboardChanged(kind, hash);
    });
    clip.start();

    HostUpdater::shared().startBackgroundChecker();

    auto snap = ConfigStore::shared().snapshot();
    TsBridgeSupervisor::shared().start(
        snap.config.server_name,
        tcpPort_,
        udpPort_,
        ConfigStore::shared().isTailscaleEnabled()
    );
    auto addrs = mergeEffectiveHostIps(getLocalIPv4Addresses(), TsBridgeSupervisor::shared().activeTailscaleIp());
    std::string ipJoined;
    for (size_t i = 0; i < addrs.size(); ++i) {
        if (i > 0) ipJoined += ", ";
        ipJoined += addrs[i];
    }
    HostLogger::shared().info(std::string("[server] Desk2XR Linux Host v") + DESK2XR_HOST_VERSION +
                              " listening TCP " + std::to_string(tcpPort_) + " / UDP " + std::to_string(udpPort_));
    HostLogger::shared().info("[server] Name=\"" + snap.config.server_name + "\" | PIN=" + snap.config.pairing_pin + " | IPs=" + ipJoined);

    acceptThread_ = std::thread(&Desk2XRHttpServer::acceptLoop, this);
    usbThread_ = std::thread(&Desk2XRHttpServer::usbBridgeLoop, this);
    return true;
}

void Desk2XRHttpServer::stop() {
    bool was = running_.exchange(false);
    TsBridgeSupervisor::shared().stop();
    XrMediaHubLinux::shared().stopActiveStream();
    XrMediaHubLinux::shared().stopMediaHttpServer();
    if (listenFd_ >= 0) {
        ::shutdown(listenFd_, SHUT_RDWR);
        ::close(listenFd_);
        listenFd_ = -1;
    }
    if (discovery_) {
        discovery_->stop();
        discovery_.reset();
    }
    HostUpdater::shared().stop();
    ClipboardSyncManager::shared().stop();
    stopAllStreams();
    LinuxGamepadController::shared().unplugAll();
    MutterDisplayManager::shared().restoreOnExit();

    if (was) {
        if (acceptThread_.joinable()) acceptThread_.join();
        if (usbThread_.joinable()) usbThread_.join();
    }
}

void Desk2XRHttpServer::stopAllStreams() {
    std::vector<std::function<void()>> stops;
    {
        std::lock_guard<std::mutex> lk(sessionsMu_);
        for (auto& kv : activeStops_) stops.push_back(kv.second);
        activeStops_.clear();
        activeKbSessions_.clear();
    }
    for (auto& fn : stops) fn();
}

void Desk2XRHttpServer::usbBridgeLoop() {
    while (running_.load()) {
        for (int i = 0; i < 30 && running_.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!running_.load()) break;

        auto serials = listConnectedXrSerials(true);
        for (const auto& serial : serials) {
            runAdbReverseForSerial(serial, tcpPort_);
        }
    }
}

void Desk2XRHttpServer::acceptLoop() {
    while (running_.load()) {
        struct sockaddr_in caddr{};
        socklen_t clen = sizeof(caddr);
        int cfd = ::accept4(listenFd_, reinterpret_cast<struct sockaddr*>(&caddr), &clen, SOCK_CLOEXEC);
        if (cfd < 0) {
            if (!running_.load()) break;
            continue;
        }
        char ipBuf[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &caddr.sin_addr, ipBuf, sizeof(ipBuf));
        std::string clientIp(ipBuf);

        int yes = 1;
        setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));

        std::thread([this, cfd, clientIp]() {
            handleClient(cfd, clientIp);
        }).detach();
    }
}

void Desk2XRHttpServer::handleClient(int fd, std::string clientIp) {
    struct FdCloser {
        int fd;
        ~FdCloser() { if (fd >= 0) ::close(fd); }
    } closer{fd};

    std::string headerBlock;
    std::vector<uint8_t> initialBody;
    if (!readHttpHeaders(fd, headerBlock, initialBody)) return;

    size_t firstCr = headerBlock.find("\r\n");
    std::string reqLine = headerBlock.substr(0, firstCr);
    size_t sp1 = reqLine.find(' ');
    if (sp1 == std::string::npos) return;
    size_t sp2 = reqLine.find(' ', sp1 + 1);
    if (sp2 == std::string::npos) return;

    std::string method = reqLine.substr(0, sp1);
    std::string target = reqLine.substr(sp1 + 1, sp2 - sp1 - 1);
    std::string path = target.substr(0, target.find('?'));

    std::unordered_map<std::string, std::string> headers;
    if (firstCr != std::string::npos) {
        size_t pos = firstCr + 2;
        while (pos < headerBlock.size()) {
            size_t nextCr = headerBlock.find("\r\n", pos);
            std::string line = headerBlock.substr(pos, nextCr == std::string::npos ? std::string::npos : (nextCr - pos));
            size_t colon = line.find(':');
            if (colon != std::string::npos) {
                headers[toLower(trimWs(line.substr(0, colon)))] = trimWs(line.substr(colon + 1));
            }
            if (nextCr == std::string::npos) break;
            pos = nextCr + 2;
        }
    }

    size_t contentLen = 0;
    if (auto it = headers.find("content-length"); it != headers.end()) {
        contentLen = static_cast<size_t>(std::strtoull(it->second.c_str(), nullptr, 10));
    }
    if (clientIp == "127.0.0.1") {
        auto itSec = headers.find("x-desk2xr-tsbridge-secret");
        auto itPeer = headers.find("x-desk2xr-tsbridge-peer");
        if (itSec != headers.end() && itPeer != headers.end()) {
            std::string verifiedPeer;
            if (TsBridgeSupervisor::shared().verifyBridgeHeaders(itSec->second, itPeer->second, verifiedPeer)) {
                clientIp = verifiedPeer;
            }
        }
    }

    if (method == "GET" && path == "/api/info") {
        auto cfg = ConfigStore::shared().snapshot().config;
        auto addrs = mergeEffectiveHostIps(getLocalIPv4Addresses(), TsBridgeSupervisor::shared().activeTailscaleIp());
        auto upd = HostUpdater::shared().snapshot();
        std::string json = "{\"id\":\"" + jsonEscape(cfg.host_id) + "\","
                           "\"name\":\"" + jsonEscape(cfg.server_name) + "\"," +
                           upd.toJsonFields() + ","
                           "\"port\":" + std::to_string(tcpPort_) + ","
                           "\"recommended_codec\":\"" + std::string(VideoStreamPipeline::recommendedCodec()) + "\","
                           "\"usb_wired\":" + std::string(clientIp == "127.0.0.1" ? "true" : "false") + ","
                           "\"vdd_available\":" + std::string(MutterDisplayManager::shared().isVddAvailable() ? "true" : "false") + ","
                           "\"addresses\":" + ipv4ListToJson(addrs) + ","
                           "\"requires_pair\":true}";
        sendHttpJson(fd, 200, "OK", json);
        return;
    }

    if (method == "POST" && path == "/api/pair") {
        if (MutterDisplayManager::shared().isScreenLocked()) {
            HostLogger::shared().warn("[pair] from=" + clientIp + " -> REJECTED host_locked");
            sendHttpJson(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"host_locked\"}");
            return;
        }
        auto bodyVec = readRemainingBody(fd, initialBody, std::min<size_t>(contentLen, 4096));
        std::string bodyStr(bodyVec.begin(), bodyVec.end());
        std::string pin = jsonGetString(bodyStr, "pin");
        std::string otk = jsonGetString(bodyStr, "otk");
        std::string devName = jsonGetString(bodyStr, "device_name", "Android XR");

        auto res = ConfigStore::shared().attemptPair(pin, otk, devName);
        if (res.status == ConfigStore::PairStatus::LockedOut) {
            sendHttpJson(fd, 429, "Too Many Requests", "{\"ok\":false,\"error\":\"too_many_attempts\"}");
        } else if (res.status == ConfigStore::PairStatus::InvalidPin) {
            HostLogger::shared().warn("[pair] from=" + clientIp + " device=\"" + devName + "\" -> REJECTED invalid_pin");
            sendHttpJson(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"invalid_pin\"}");
        } else {
            auto addrs = mergeEffectiveHostIps(getLocalIPv4Addresses(), TsBridgeSupervisor::shared().activeTailscaleIp());
            HostLogger::shared().info("[pair] from=" + clientIp + " device=\"" + devName + "\" -> SUCCESS");
            std::string json = "{\"ok\":true,"
                               "\"token\":\"" + jsonEscape(res.token) + "\","
                               "\"id\":\"" + jsonEscape(res.hostId) + "\","
                               "\"name\":\"" + jsonEscape(res.name) + "\","
                               "\"usb_wired\":" + std::string(clientIp == "127.0.0.1" ? "true" : "false") + ","
                               "\"vdd_available\":" + std::string(MutterDisplayManager::shared().isVddAvailable() ? "true" : "false") + ","
                               "\"recommended_codec\":\"" + std::string(VideoStreamPipeline::recommendedCodec()) + "\","
                               "\"addresses\":" + ipv4ListToJson(addrs) + "}";
            sendHttpJson(fd, 200, "OK", json);
        }
        return;
    }

    // Strict pre-auth guard before reading body
    std::string token = extractToken(headers, target);
    if (!ConfigStore::shared().isAuthorized(token)) {
        if (shouldLog401(clientIp, path)) {
            HostLogger::shared().warn("[http] 401 " + method + " " + path + " from=" + clientIp);
        }
        sendHttpJson(fd, 401, "Unauthorized", "{\"ok\":false,\"error\":\"unauthorized\"}");
        return;
    }

    size_t maxBody = (path == "/api/clipboard/files") ? (256ULL * 1024 * 1024)
                   : (path == "/api/clipboard") ? (24ULL * 1024 * 1024) : 65536ULL;
    std::vector<uint8_t> bodyData = contentLen > 0 ? readRemainingBody(fd, initialBody, std::min(contentLen, maxBody)) : std::vector<uint8_t>{};
    std::string bodyStr(bodyData.begin(), bodyData.end());

    if (method == "GET" && path == "/api/tailscale/status") {
        sendHttpJson(fd, 200, "OK", TsBridgeSupervisor::shared().statusJson());
        return;
    }

    if (method == "POST" && path == "/api/tailscale/config") {
        if (bodyStr.find("\"enabled\"") != std::string::npos) {
            bool en = jsonGetBool(bodyStr, "enabled", ConfigStore::shared().isTailscaleEnabled());
            ConfigStore::shared().setTailscaleEnabled(en);
            TsBridgeSupervisor::shared().setEnabled(en);
        }
        std::string action = jsonGetString(bodyStr, "action");
        if (action == "login") {
            ConfigStore::shared().setTailscaleEnabled(true);
            std::string authUrl, err;
            if (!TsBridgeSupervisor::shared().triggerLogin(authUrl, err)) {
                sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"" + jsonEscape(err) + "\"}");
                return;
            }
        } else if (action == "logout") {
            std::string err;
            if (!TsBridgeSupervisor::shared().triggerLogout(err)) {
                sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"" + jsonEscape(err) + "\"}");
                return;
            }
        }
        sendHttpJson(fd, 200, "OK", TsBridgeSupervisor::shared().statusJson());
        return;
    }

    if (method == "GET" && path == "/api/ping") {
        auto clip = ClipboardSyncManager::shared().snapshot();
        auto& dm = MutterDisplayManager::shared();
        auto upd = HostUpdater::shared().snapshot();
        std::string json = std::string("{\"ok\":true,\"ar_only_mode\":") + (dm.isArOnlyMode() ? "true" : "false") +
                           ",\"physical_blackout\":" + (dm.isBlackoutEnabled() ? "true" : "false") +
                           ",\"secure_desktop_active\":" + (dm.isScreenLocked() ? "true" : "false") + "," +
                           upd.toJsonFields() + ","
                           "\"clip_seq\":" + std::to_string(clip.seq) + ","
                           "\"clip_kind\":\"" + jsonEscape(clip.kind) + "\","
                           "\"clip_hash\":\"" + jsonEscape(clip.hash) + "\","
                           "\"clip_files_bytes\":" + std::to_string(clip.filesBytes) + ","
                           "\"clip_files_count\":" + std::to_string(clip.filesCount) + "}";
        sendHttpJson(fd, 200, "OK", json);
        return;
    }

    if (method == "POST" && path == "/api/host/update/check") {
        auto upd = HostUpdater::shared().checkBlocking(5);
        sendHttpJson(fd, 200, "OK", std::string("{\"ok\":true,") + upd.toJsonFields() + "}");
        return;
    }

    if (method == "POST" && path == "/api/host/update/apply") {
        bool started = HostUpdater::shared().startApplyUpdateAsync();
        auto upd = HostUpdater::shared().snapshot();
        sendHttpJson(fd, started ? 200 : 400, started ? "OK" : "Bad Request",
                     std::string("{\"ok\":") + (started ? "true," : "false,") + upd.toJsonFields() + "}");
        return;
    }

    if (method == "POST" && path == "/api/host/setup/action") {
        std::string action = jsonGetString(bodyStr, "action");
        if (action == "open_release_page") {
            auto upd = HostUpdater::shared().snapshot();
            spawnDetached({"xdg-open", upd.releaseUrl});
            sendHttpJson(fd, 200, "OK", "{\"ok\":true,\"action\":\"open_release_page\"}");
            return;
        }
        sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"unknown_action\"}");
        return;
    }

    if (method == "GET" && path == "/api/host/logs") {
        int lines = std::atoi(queryParam(target, "lines").c_str());
        if (lines <= 0) lines = 200;
        lines = std::clamp(lines, 10, 1000);
        auto snap = ConfigStore::shared().snapshot();
        std::vector<std::string> secrets = snap.config.paired_tokens;
        secrets.push_back(snap.config.pairing_pin);
        secrets.push_back(snap.otk);
        std::string txt = HostLogger::shared().readTailRedacted(lines, secrets);
        std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: " +
                          std::to_string(txt.size()) + "\r\nConnection: close\r\n\r\n";
        sendAllStr(fd, hdr);
        sendAllStr(fd, txt);
        return;
    }

    if (method == "POST" && path == "/api/adb/pair") {
        int pairPort = jsonGetInt(bodyStr, "pair_port", 0);
        int connectPort = jsonGetInt(bodyStr, "connect_port", 0);
        std::string code = jsonGetString(bodyStr, "code");
        auto outcome = pairWirelessAdb(clientIp, pairPort, code, connectPort);
        if (outcome.ok) {
            HostLogger::shared().info("[adb] Paired wireless debugging with " + clientIp + ":" + std::to_string(pairPort) +
                                      " (connected=" + std::to_string(outcome.connected ? 1 : 0) + ")");
            std::string json = "{\"ok\":true,\"connected\":" + std::string(outcome.connected ? "true" : "false") +
                               ",\"detail\":\"" + jsonEscape(outcome.detail) + "\"}";
            sendHttpJson(fd, 200, "OK", json);
        } else {
            HostLogger::shared().warn("[adb] Wireless debugging pair failed for " + clientIp + ":" +
                                      std::to_string(pairPort) + " -> " + outcome.detail);
            std::string json = "{\"ok\":false,\"error\":\"pair_failed\",\"detail\":\"" + jsonEscape(outcome.detail) + "\"}";
            sendHttpJson(fd, 400, "Bad Request", json);
        }
        return;
    }

    if (method == "GET" && path == "/api/sources") {
        sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().sourcesJson());
        return;
    }

    if (method == "GET" && path == "/api/window/icon") {
        std::string id = queryParam(target, "id");
        int sz = std::atoi(queryParam(target, "size").c_str());
        if (sz <= 0) sz = 64;
        std::string desktopId;
        std::string procName;
        if (auto win = MutterDisplayManager::shared().resolveWindow(id)) {
            desktopId = win->desktopId;
            procName = win->process;
        }
        auto png = resolveDesktopIconPng(desktopId, procName, sz);
        if (!png.empty()) {
            std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: " +
                              std::to_string(png.size()) + "\r\nConnection: close\r\n\r\n";
            sendAllStr(fd, hdr);
            sendAllBytes(fd, png.data(), png.size());
        } else {
            sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"icon_unavailable\"}");
        }
        return;
    }

    if (method == "GET" && path == "/api/window/thumbnail") {
        std::string id = queryParam(target, "id");
        int reqW = std::atoi(queryParam(target, "w").c_str());
        if (reqW <= 0) reqW = 320;
        auto jpg = MutterDisplayManager::shared().captureWindowThumbnailJpeg(id, reqW);
        if (!jpg.empty()) {
            std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: " +
                              std::to_string(jpg.size()) + "\r\nConnection: close\r\n\r\n";
            sendAllStr(fd, hdr);
            sendAllBytes(fd, jpg.data(), jpg.size());
        } else {
            sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"thumbnail_unavailable\"}");
        }
        return;
    }

    if (method == "POST" && path == "/api/window/close") {
        auto ids = jsonGetStringArray(bodyStr, "ids");
        if (ids.empty()) {
            std::string single = jsonGetString(bodyStr, "id", "");
            if (!single.empty()) ids.push_back(single);
        }
        int closed = 0;
        for (const auto& wid : ids) {
            if (MutterDisplayManager::shared().closeWindow(wid)) ++closed;
        }
        sendHttpJson(fd, 200, "OK", "{\"ok\":true,\"closed\":" + std::to_string(closed) + "}");
        return;
    }

    if (method == "POST" && path == "/api/window/resize") {
        std::string id = jsonGetString(bodyStr, "id", "");
        int w = jsonGetInt(bodyStr, "width", 0);
        int h = jsonGetInt(bodyStr, "height", 0);
        auto res = MutterDisplayManager::shared().resizeWindow(id, w, h);
        if (res.ok) {
            sendHttpJson(fd, 200, "OK",
                         "{\"ok\":true,\"applied_width\":" + std::to_string(res.appliedW) +
                         ",\"applied_height\":" + std::to_string(res.appliedH) +
                         ",\"changed\":" + std::string(res.changed ? "true" : "false") +
                         ",\"resizable\":" + std::string(res.resizable ? "true" : "false") + "}");
        } else {
            sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"window_not_found\"}");
        }
        return;
    }

    if (method == "GET" && path == "/api/shell/taskbar/icon") {
        std::string appId = queryParam(target, "app_id");
        std::string name = queryParam(target, "name");
        int sz = std::atoi(queryParam(target, "size").c_str());
        if (sz <= 0) sz = 64;
        auto png = resolveDesktopIconPng(appId, name, sz);
        if (!png.empty()) {
            std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: " +
                              std::to_string(png.size()) + "\r\nConnection: close\r\n\r\n";
            sendAllStr(fd, hdr);
            sendAllBytes(fd, png.data(), png.size());
        } else {
            sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"icon_unavailable\"}");
        }
        return;
    }

    if (method == "POST" && path == "/api/shell/taskbar/action") {
        std::string kind = jsonGetString(bodyStr, "kind", "");
        std::string appId = jsonGetString(bodyStr, "app_id", "");
        std::string button = jsonGetString(bodyStr, "button", "left");
        std::string winId = jsonGetString(bodyStr, "window_id", "");
        if (kind == "app" && button == "left") {
            if (!winId.empty()) {
                bool ok = MutterDisplayManager::shared().activateWindow(winId);
                sendHttpJson(fd, 200, "OK", std::string("{\"ok\":") + (ok ? "true}" : "false}"));
                return;
            }
            bool ok = launchDesktopApp(appId);
            sendHttpJson(fd, 200, "OK", std::string("{\"ok\":") + (ok ? "true}" : "false}"));
            return;
        }
        sendHttpJson(fd, 200, "OK", "{\"ok\":false,\"error\":\"unsupported_action\"}");
        return;
    }

    if (method == "GET" && path == "/api/shell/taskbar/menu") {
        std::string appId = queryParam(target, "app_id");
        std::string name = queryParam(target, "name");
        auto favs = enumerateGnomeFavoriteApps();
        std::string appLower = detail_apps::toLowerCopy(appId);
        std::string nameLower = detail_apps::toLowerCopy(name);
        bool pinned = false;
        std::string resolvedId = appId;
        std::string resolvedName = name;
        for (const auto& f : favs) {
            if ((!appLower.empty() && detail_apps::toLowerCopy(f.appId) == appLower) ||
                (!nameLower.empty() && detail_apps::toLowerCopy(f.name) == nameLower)) {
                pinned = true;
                resolvedId = f.appId;
                resolvedName = f.name;
                break;
            }
        }
        auto wins = MutterDisplayManager::shared().enumerateWindows();
        std::string widArr;
        bool first = true;
        std::string rLower = detail_apps::toLowerCopy(resolvedId);
        std::string nLower = detail_apps::toLowerCopy(resolvedName);
        for (const auto& w : wins) {
            bool match = (!rLower.empty() && detail_apps::toLowerCopy(w.desktopId) == rLower) ||
                         (!nLower.empty() && detail_apps::toLowerCopy(w.process) == nLower);
            if (!match) continue;
            if (!first) widArr += ",";
            first = false;
            widArr += "\"" + jsonEscape(w.id) + "\"";
        }
        sendHttpJson(fd, 200, "OK",
                     "{\"ok\":true,\"app_id\":\"" + jsonEscape(resolvedId) +
                     "\",\"app_name\":\"" + jsonEscape(resolvedName) +
                     "\",\"pinned\":" + std::string(pinned ? "true" : "false") +
                     ",\"can_pin\":false,\"window_ids\":[" + widArr + "],\"sections\":[]}");
        return;
    }

    if (method == "POST" && path == "/api/shell/taskbar/menu/invoke") {
        std::string action = jsonGetString(bodyStr, "action", "");
        std::string appId = jsonGetString(bodyStr, "app_id", "");
        if (action == "launch_app") {
            bool ok = launchDesktopApp(appId);
            sendHttpJson(fd, 200, "OK", std::string("{\"ok\":") + (ok ? "true}" : "false}"));
            return;
        }
        sendHttpJson(fd, 200, "OK", "{\"ok\":false,\"error\":\"unsupported_action\"}");
        return;
    }

    if (method == "GET" && path == "/api/display/state") {
        sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().stateJson());
        return;
    }

    if (method == "GET" && path == "/api/thumbnail") {
        std::string id = queryParam(target, "id");
        int reqW = std::atoi(queryParam(target, "w").c_str());
        if (reqW <= 0) reqW = 320;
        auto jpg = MutterDisplayManager::shared().captureThumbnailJpeg(id, reqW);
        if (!jpg.empty()) {
            std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: " +
                              std::to_string(jpg.size()) + "\r\nConnection: close\r\n\r\n";
            sendAllStr(fd, hdr);
            sendAllBytes(fd, jpg.data(), jpg.size());
        } else {
            sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"thumbnail_unavailable\"}");
        }
        return;
    }

    if (method == "POST" && path == "/api/display/mode") {
        bool arOnly = jsonGetBool(bodyStr, "ar_only", false);
        int virtCount = jsonGetInt(bodyStr, "virtual_count", 1);
        int w = jsonGetInt(bodyStr, "width", 0);
        int h = jsonGetInt(bodyStr, "height", 0);
        int hz = jsonGetInt(bodyStr, "hz", jsonGetInt(bodyStr, "refresh_hz", 0));
        int dpi = jsonGetInt(bodyStr, "dpi", 0);
        auto [ok, err] = MutterDisplayManager::shared().setArOnlyMode(arOnly, virtCount, w, h, hz, dpi);
        if (ok) sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().stateJson());
        else sendHttpJson(fd, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + jsonEscape(err) + "\"}");
        return;
    }

    if (method == "POST" && path == "/api/display/blackout") {
        bool en = jsonGetBool(bodyStr, "enabled", true);
        auto [ok, err] = MutterDisplayManager::shared().setBlackout(en);
        if (ok) sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().stateJson());
        else sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"" + jsonEscape(err) + "\"}");
        return;
    }

    if (method == "POST" && path == "/api/system/lock") {
        MutterDisplayManager::shared().releaseAllInputs();
        bool ok = MutterDisplayManager::shared().lockWorkstation();
        sendHttpJson(fd, 200, "OK", ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"lock_failed\"}");
        return;
    }

    if (method == "POST" && path == "/api/display/add_virtual") {
        int w = jsonGetInt(bodyStr, "width", 1920);
        int h = jsonGetInt(bodyStr, "height", 1080);
        int hz = jsonGetInt(bodyStr, "hz", jsonGetInt(bodyStr, "refresh_hz", 60));
        int dpi = jsonGetInt(bodyStr, "dpi", 0);
        auto [addedId, err] = MutterDisplayManager::shared().addVirtualMonitor(w, h, hz, dpi);
        if (!addedId.empty()) sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().stateJson(addedId));
        else sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"" + jsonEscape(err) + "\"}");
        return;
    }

    if (method == "POST" && path == "/api/display/remove_virtual") {
        std::string id = jsonGetString(bodyStr, "id", "");
        bool ok = MutterDisplayManager::shared().removeVirtualMonitor(id);
        if (ok) sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().stateJson());
        else sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"remove_virtual_failed\"}");
        return;
    }

    if (method == "POST" && path == "/api/display/virtual_count") {
        int cnt = jsonGetInt(bodyStr, "count", 0);
        int w = jsonGetInt(bodyStr, "width", 1920);
        int h = jsonGetInt(bodyStr, "height", 1080);
        int hz = jsonGetInt(bodyStr, "hz", jsonGetInt(bodyStr, "refresh_hz", 60));
        int dpi = jsonGetInt(bodyStr, "dpi", 0);
        MutterDisplayManager::shared().setVirtualCount(cnt, w, h, hz, dpi);
        sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().stateJson());
        return;
    }

    if (method == "POST" && path == "/api/display/resolution") {
        std::string id = jsonGetString(bodyStr, "id");
        int w = jsonGetInt(bodyStr, "width", 1920);
        int h = jsonGetInt(bodyStr, "height", 1080);
        int hz = jsonGetInt(bodyStr, "hz", jsonGetInt(bodyStr, "refresh_hz", 60));
        int dpi = jsonGetInt(bodyStr, "dpi", 0);
        bool ok = MutterDisplayManager::shared().updateVirtualResolution(id, w, h, hz);
        if (ok && dpi > 0) MutterDisplayManager::shared().setDpi(id, dpi);
        if (ok) sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().stateJson());
        else sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"resolution_failed\"}");
        return;
    }

    if (method == "POST" && path == "/api/display/adapt_aspect") {
        std::string id = jsonGetString(bodyStr, "id");
        int ratioMilli = jsonGetInt(bodyStr, "ratio_milli", 1778);
        int areaKpix = jsonGetInt(bodyStr, "area_kpix", 2074);
        auto res = MutterDisplayManager::shared().adaptAspect(id, ratioMilli, areaKpix);
        if (res.ok) {
            std::string json = "{\"ok\":true,\"applied_width\":" + std::to_string(res.w) +
                               ",\"applied_height\":" + std::to_string(res.h) +
                               ",\"applied_hz\":" + std::to_string(res.hz) +
                               ",\"changed\":" + std::string(res.changed ? "true" : "false") +
                               ",\"state\":" + MutterDisplayManager::shared().stateJson() + "}";
            sendHttpJson(fd, 200, "OK", json);
        } else {
            sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"adapt_aspect_failed\"}");
        }
        return;
    }

    if (method == "POST" && path == "/api/display/dpi") {
        std::string id = jsonGetString(bodyStr, "id");
        int dpi = jsonGetInt(bodyStr, "dpi", 100);
        bool ok = MutterDisplayManager::shared().setDpi(id, dpi);
        if (ok) sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().stateJson());
        else sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"dpi_failed\"}");
        return;
    }

    if (method == "POST" && path == "/api/display/layout") {
        auto entries = jsonParseMonitorLayout(bodyStr);
        bool ok = !entries.empty() && MutterDisplayManager::shared().setLayout(entries);
        if (ok) sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().stateJson());
        else sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"layout_failed\"}");
        return;
    }

    if (method == "POST" && path == "/api/display/fit_window") {
        sendHttpJson(fd, 200, "OK", "{\"ok\":true,\"fitted_count\":0,\"titles\":[]}");
        return;
    }

    if (method == "GET" && path == "/api/clipboard/files") {
        if (auto fb = ClipboardSyncManager::shared().readCurrentFilesBundle()) {
            std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-files\r\n"
                              "X-Desk2XR-Clip-Hash: " + fb->hash + "\r\n"
                              "Content-Length: " + std::to_string(fb->data.size()) + "\r\n"
                              "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
            sendAllStr(fd, hdr);
            sendAllBytes(fd, fb->data.data(), fb->data.size());
        } else {
            sendAllStr(fd, "HTTP/1.1 204 No Content\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n");
        }
        return;
    }

    if (method == "POST" && path == "/api/clipboard/files") {
        bool doPaste = (queryParam(target, "paste") == "1");
        bool ok = ClipboardSyncManager::shared().writeFilesBundle(bodyData.data(), bodyData.size(), doPaste);
        sendHttpJson(fd, ok ? 200 : 400, ok ? "OK" : "Bad Request", std::string("{\"ok\":") + (ok ? "true" : "false") + "}");
        return;
    }

    if (method == "GET" && path == "/api/clipboard") {
        if (queryParam(target, "accept") == "any") {
            if (auto p = ClipboardSyncManager::shared().readCurrentPayload()) {
                std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: " + p->mime + "\r\n"
                                  "X-Desk2XR-Clip-Hash: " + p->hash + "\r\n"
                                  "Content-Length: " + std::to_string(p->bytes.size()) + "\r\n"
                                  "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
                sendAllStr(fd, hdr);
                sendAllBytes(fd, p->bytes.data(), p->bytes.size());
            } else {
                sendAllStr(fd, "HTTP/1.1 204 No Content\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n");
            }
        } else {
            std::string txt = ClipboardSyncManager::shared().readUtf8Text();
            std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: " +
                              std::to_string(txt.size()) + "\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
            sendAllStr(fd, hdr);
            sendAllStr(fd, txt);
        }
        return;
    }

    if (method == "POST" && path == "/api/clipboard") {
        bool doPaste = (queryParam(target, "paste") == "1");
        std::string ct = headers.count("content-type") ? toLower(headers["content-type"]) : "";
        bool ok = false;
        if (ct.find("image/png") != std::string::npos) {
            ok = ClipboardSyncManager::shared().writePng(bodyData, doPaste);
        } else {
            ok = ClipboardSyncManager::shared().writeUtf8Text(bodyStr, doPaste);
        }
        sendHttpJson(fd, ok ? 200 : 500, ok ? "OK" : "Internal Server Error", std::string("{\"ok\":") + (ok ? "true" : "false") + "}");
        return;
    }

    if (method == "POST" && path == "/api/session/disconnect") {
        stopAllStreams();
        LinuxGamepadController::shared().unplugAll();
        MutterDisplayManager::shared().restoreOnExit();
        MutterDisplayManager::shared().setVirtualCount(0, 1920, 1080, 60, 0);
        sendHttpJson(fd, 200, "OK", MutterDisplayManager::shared().stateJson());
        return;
    }

    if (method == "GET" && path == "/kb_bridge") {
        int adbPort = std::atoi(queryParam(target, "adb_port").c_str());
        int mousePct = std::atoi(queryParam(target, "mouse_pct").c_str());
        int wheelPct = std::atoi(queryParam(target, "wheel_pct").c_str());
        if (mousePct <= 0) mousePct = 100;
        if (wheelPct <= 0) wheelPct = 100;
        auto kb = std::make_shared<KbBridgeSession>(fd, clientIp, adbPort, mousePct, wheelPct);
        uint64_t sid = 0;
        {
            std::lock_guard<std::mutex> lk(sessionsMu_);
            sid = nextSessionId_++;
            activeStops_[sid] = [kb]() { kb->stop(); };
            activeKbSessions_[sid] = kb;
        }
        kb->run();
        {
            std::lock_guard<std::mutex> lk(sessionsMu_);
            activeStops_.erase(sid);
            activeKbSessions_.erase(sid);
        }
        return;
    }

    if (method == "GET" && path == "/xr_view") {
        XrMediaHubLinux::shared().handlePushSession(fd, target, headerBlock, clientIp);
        return;
    }

    if (method == "GET" && path == "/audio") {
        handleAudioSession(fd, target, clientIp);
        return;
    }

    if (method == "GET" && path == "/input") {
        std::string encHdr = headers.count("x-desk2xr-input-enc") ? toLower(headers["x-desk2xr-input-enc"]) : "";
        bool reqAes = encHdr.find("aes256gcm") != std::string::npos;
        int protoVer = headers.count("x-desk2xr-proto") ? std::atoi(headers["x-desk2xr-proto"].c_str()) : 1;
        handleInputSession(fd, target, clientIp, token, reqAes, protoVer >= 2);
        return;
    }

    if (method == "GET" && path == "/stream") {
        std::string encHdr = headers.count("x-desk2xr-input-enc") ? toLower(headers["x-desk2xr-input-enc"]) : "";
        bool reqAes = encHdr.find("aes256gcm") != std::string::npos;
        int protoVer = headers.count("x-desk2xr-proto") ? std::atoi(headers["x-desk2xr-proto"].c_str()) : 1;
        handleStreamSession(fd, target, clientIp, token, reqAes, protoVer >= 2);
        return;
    }

    sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"not_found\"}");
}

void Desk2XRHttpServer::handleAudioSession(int fd, const std::string& target, const std::string& clientIp) {
    bool enableSpk = (queryParam(target, "spk") != "0");
    bool enableMic = (queryParam(target, "mic") == "1");
    bool mutePc = (queryParam(target, "mute_pc") != "0");

    if (!sendAllStr(fd, "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-audio\r\nCache-Control: no-cache\r\n\r\n")) {
        return;
    }
    HostLogger::shared().info("[audio] START (" + clientIp + ") spk=" + std::to_string(enableSpk ? 1 : 0) +
                              " mic=" + std::to_string(enableMic ? 1 : 0) +
                              " mute_pc=" + std::to_string(mutePc ? 1 : 0));

    std::mutex sendMu;
    std::atomic<bool> alive{true};
    std::atomic<uint64_t> lastSentUs{monotonicUs()};

    auto markDead = [&]() {
        if (alive.exchange(false)) {
            ::shutdown(fd, SHUT_RDWR);
        }
    };

    SystemAudioRedirectGuard redirectGuard;
    std::string monitorSource;
    if (enableSpk) {
        monitorSource = redirectGuard.acquire(mutePc);
    }

    auto sendPcm = [&](const uint8_t* pcm, size_t len) {
        if (!alive.load() || len == 0) return;
        size_t chunkLen = std::min<size_t>(len, 65535);
        auto hdr = encodeKda1Header(AudioType::SPEAKER, static_cast<uint16_t>(chunkLen));
        std::lock_guard<std::mutex> lk(sendMu);
        bool ok = sendAllBytes(fd, hdr.data(), hdr.size()) && sendAllBytes(fd, pcm, chunkLen);
        if (ok) lastSentUs.store(monotonicUs());
        else markDead();
    };

    std::unique_ptr<AudioStreamPipeline> pipe;
    if (enableSpk && !monitorSource.empty()) {
        pipe = std::make_unique<AudioStreamPipeline>(monitorSource, sendPcm, [&](const std::string&) { markDead(); });
        pipe->start();
    }

    std::unique_ptr<VirtualMicPipeline> micPipe;
    if (enableMic) {
        micPipe = std::make_unique<VirtualMicPipeline>();
        if (!micPipe->start()) {
            HostLogger::shared().warn("[audio] Virtual mic requested but failed to start");
            micPipe.reset();
        }
    }

    uint64_t sid = 0;
    {
        std::lock_guard<std::mutex> lk(sessionsMu_);
        sid = nextSessionId_++;
        activeStops_[sid] = markDead;
    }

    std::thread keepalive([&]() {
        std::vector<uint8_t> silence(1920, 0);
        while (alive.load()) {
            for (int i = 0; i < 5 && alive.load(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            if (!alive.load()) break;
            if (enableSpk && monotonicUs() - lastSentUs.load() >= 450000ULL) {
                sendPcm(silence.data(), silence.size());
            }
        }
    });

    std::vector<uint8_t> micBuf;
    while (alive.load()) {
        uint8_t hdr[8];
        if (!recvExactBytes(fd, hdr, 8)) {
            markDead();
            break;
        }
        uint32_t magic = readLE32(hdr);
        if (magic != WireMagic::KDA1) {
            markDead();
            break;
        }
        uint16_t type = readLE16(hdr + 4);
        uint16_t payloadLen = readLE16(hdr + 6);
        if (payloadLen > 0) {
            micBuf.resize(payloadLen);
            if (!recvExactBytes(fd, micBuf.data(), payloadLen)) {
                markDead();
                break;
            }
            if (type == AudioType::MIC) {
                XrMediaHubLinux::shared().pushLegacyMicPcm16(micBuf.data(), micBuf.size());
                if (micPipe) micPipe->writePcm(micBuf.data(), micBuf.size());
            }
        }
    }

    if (keepalive.joinable()) keepalive.join();
    if (pipe) pipe->stop();
    if (micPipe) micPipe->stop();
    redirectGuard.restore();
    {
        std::lock_guard<std::mutex> lk(sessionsMu_);
        activeStops_.erase(sid);
    }
    HostLogger::shared().info("[audio] END (" + clientIp + ")");
}

void Desk2XRHttpServer::handleInputSession(
    int fd,
    const std::string& target,
    const std::string& clientIp,
    const std::string& authToken,
    bool reqAesGcm,
    bool reqProtoV2
) {
    std::string keyHex = queryParam(target, "key");
    if (keyHex.empty() || keyHex.size() > 16) {
        sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_key\"}");
        return;
    }
    uint64_t sessKey = 0;
    try {
        sessKey = std::stoull(keyHex, nullptr, 16);
    } catch (...) {
        sessKey = 0;
    }
    if (sessKey == 0 || !discovery_) {
        sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_key\"}");
        return;
    }

    auto streamTarget = discovery_->findUdpTarget(sessKey);
    if (!streamTarget || !streamTarget->isAlive() ||
        (!streamTarget->authToken.empty() && !ConfigStore::constantTimeEquals(streamTarget->authToken, authToken))) {
        sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"stream_not_found\"}");
        return;
    }

    bool encEnabled = false;
    bool useProtoV2 = false;
    std::string encNonceHex;
    std::shared_ptr<InputAesGcmCipher> auxV1;
    std::shared_ptr<V2SessionCiphers> auxV2;

    if (reqAesGcm && !authToken.empty()) {
        std::string nonce = generateNonceHex();
        auto v1 = InputAesGcmCipher::create(authToken, nonce);
        if (v1) {
            encEnabled = true;
            encNonceHex = nonce;
            auxV1 = std::move(v1);
            if (reqProtoV2) {
                auto v2 = V2SessionCiphers::create(authToken, nonce, ProtoV2::DIR_C2H);
                if (v2) {
                    useProtoV2 = true;
                    auxV2 = std::move(v2);
                }
            }
        }
    }

    const bool streamEnc = (streamTarget->v1Cipher != nullptr);
    if (streamEnc && !encEnabled) {
        sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"encryption_required\"}");
        return;
    }

    int sndBuf = 32768;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndBuf, sizeof(sndBuf));

    std::string okHdr = "HTTP/1.1 200 OK\r\n"
                        "Content-Type: application/x-desk2xr-input\r\n"
                        "Cache-Control: no-cache\r\n";
    if (encEnabled) okHdr += "X-Desk2XR-Input-Nonce: " + encNonceHex + "\r\n";
    if (useProtoV2) okHdr += "X-Desk2XR-Proto: 2\r\n";
    okHdr += "\r\n";
    if (!sendAllStr(fd, okHdr)) return;

    std::atomic<bool> alive{true};
    auto markDead = [&]() {
        if (alive.exchange(false)) ::shutdown(fd, SHUT_RDWR);
    };
    uint64_t sid = 0;
    {
        std::lock_guard<std::mutex> lk(sessionsMu_);
        sid = nextSessionId_++;
        activeStops_[sid] = markDead;
    }

    HostLogger::shared().info("[input] ATTACH key=" + keyHex + " (" + clientIp + ") proto=" + (useProtoV2 ? "v2" : "v1"));

    while (alive.load() && streamTarget->isAlive()) {
        if (encEnabled) {
            uint8_t magicBuf[4];
            if (!recvExactBytes(fd, magicBuf, 4)) break;
            uint32_t magic = readLE32(magicBuf);

            if (magic == WireMagic::KDE2 && useProtoV2) {
                uint8_t hdrRaw[20];
                std::memcpy(hdrRaw, magicBuf, 4);
                if (!recvExactBytes(fd, hdrRaw + 4, 16)) break;
                auto k2h = Kde2Header::parse(hdrRaw, 20);
                if (!k2h || k2h->ver != ProtoV2::VER2 || k2h->payloadLen > ProtoV2::MAX_PAYLOAD) break;
                std::vector<uint8_t> ctAndTag(static_cast<size_t>(k2h->payloadLen) + 16);
                if (!recvExactBytes(fd, ctAndTag.data(), ctAndTag.size())) break;
                if (auto* ch = auxV2 ? auxV2->channel(k2h->chan) : nullptr) {
                    if (auto plain = ch->decryptKde2(*k2h, hdrRaw, ctAndTag.data(), k2h->payloadLen, ctAndTag.data() + k2h->payloadLen)) {
                        processV2Plain(k2h->chan, k2h->type, *plain, streamTarget);
                    }
                }
            } else if (magic == WireMagic::KDE1 && auxV1) {
                uint8_t pkt40[40];
                std::memcpy(pkt40, magicBuf, 4);
                if (!recvExactBytes(fd, pkt40 + 4, 36)) break;
                if (auto plain12 = auxV1->decryptKde1(pkt40, 40)) {
                    streamTarget->handlePlainKdi12(plain12->data(), false);
                }
            } else {
                break;
            }
        } else {
            uint8_t pkt16[16];
            if (!recvExactBytes(fd, pkt16, 16)) break;
            if (auto pkt = KdiPacket::decode(pkt16, 16)) {
                if (streamTarget->onInputPacket) streamTarget->onInputPacket(*pkt);
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(sessionsMu_);
        activeStops_.erase(sid);
    }
    HostLogger::shared().info("[input] DETACH key=" + keyHex + " (" + clientIp + ")");
}

void Desk2XRHttpServer::handleStreamSession(
    int fd, const std::string& target, const std::string& clientIp,
    const std::string& authToken, bool reqAesGcm, bool reqProtoV2
) {
    std::string srcType = toLower(queryParam(target, "type"));
    std::string id = queryParam(target, "id");
    std::string codecReq = toLower(queryParam(target, "codec"));
    bool useHevc = (codecReq != "h264" && codecReq != "avc");
    int fpsReq = std::atoi(queryParam(target, "fps").c_str());
    if (fpsReq <= 0) fpsReq = 60;
    int brReq = std::atoi(queryParam(target, "bitrate").c_str());
    if (brReq <= 0) brReq = 30000000;
    int maxEdgeReq = std::atoi(queryParam(target, "max_edge").c_str());

    const bool isWindow = (srcType == "window");
    const bool isSecure = (srcType == "secure");
    std::string monitorId;
    if (isWindow) {
        auto winOpt = MutterDisplayManager::shared().resolveWindow(id);
        if (!winOpt) {
            sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"window_not_found\"}");
            return;
        }
        monitorId = winOpt->id;
    } else if (isSecure) {
        auto mons = MutterDisplayManager::shared().enumerateMonitors();
        if (mons.empty()) {
            sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"display_not_found\"}");
            return;
        }
        const LinuxMonitorInfo* prim = &mons[0];
        for (const auto& m : mons) {
            if (m.isPrimary) {
                prim = &m;
                break;
            }
        }
        monitorId = prim->id;
    } else {
        auto monOpt = MutterDisplayManager::shared().resolveDisplay(id);
        if (!monOpt) {
            sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"display_not_found\"}");
            return;
        }
        monitorId = monOpt->id;
    }

    uint64_t udpKey = 0;
    RAND_bytes(reinterpret_cast<uint8_t*>(&udpKey), sizeof(udpKey));
    if (udpKey == 0) udpKey = 1;

    bool encEnabled = false;
    bool useProtoV2 = false;
    std::string encNonceHex;
    std::shared_ptr<InputAesGcmCipher> tcpV1, udpV1;
    std::shared_ptr<V2SessionCiphers> tcpV2, udpV2, tcpH2C;

    if (reqAesGcm && !authToken.empty()) {
        std::string nonce = generateNonceHex();
        auto tv1 = InputAesGcmCipher::create(authToken, nonce);
        auto uv1 = InputAesGcmCipher::create(authToken, nonce);
        if (tv1 && uv1) {
            encEnabled = true;
            encNonceHex = nonce;
            tcpV1 = std::move(tv1);
            udpV1 = std::move(uv1);
            if (reqProtoV2) {
                auto tv2 = V2SessionCiphers::create(authToken, nonce, ProtoV2::DIR_C2H);
                auto uv2 = V2SessionCiphers::create(authToken, nonce, ProtoV2::DIR_C2H);
                auto h2c = V2SessionCiphers::create(authToken, nonce, ProtoV2::DIR_H2C);
                if (tv2 && uv2 && h2c) {
                    useProtoV2 = true;
                    tcpV2 = std::move(tv2);
                    udpV2 = std::move(uv2);
                    tcpH2C = std::move(h2c);
                }
            }
        }
    }

    bool isUsb = (clientIp == "127.0.0.1" || clientIp == "::1");
    bool isTailscale = isTailscaleCgnatIp(clientIp);
    StreamAbrController abr(brReq, isUsb, isTailscale);

    std::mutex sendMu;
    std::atomic<bool> sessionAlive{true};
    int lastW = 0, lastH = 0;
    uint32_t frameSeq = 0;

    auto markDead = [&]() {
        if (sessionAlive.exchange(false)) {
            ::shutdown(fd, SHUT_RDWR);
        }
    };

    bool cachedSecureLocked = MutterDisplayManager::shared().isScreenLocked();
    uint64_t lastLockPollUs = monotonicUs();

    VideoStreamPipeline pipeline(
        monitorId, fpsReq, brReq, useHevc, maxEdgeReq,
        [&](const EncodedVideoFrame& frame) {
            if (!sessionAlive.load()) return;
            uint16_t flags = 0;
            if (frame.isKeyframe) flags |= KdvFlag::KEYFRAME;
            if (frame.isHevc) flags |= KdvFlag::HEVC;
            uint64_t lockNowUs = monotonicUs();
            if (lockNowUs - lastLockPollUs >= 200000ULL) {
                cachedSecureLocked = MutterDisplayManager::shared().isScreenLocked();
                lastLockPollUs = lockNowUs;
            }
            if (cachedSecureLocked) flags |= KdvFlag::SECURE_DESKTOP_ACTIVE;
            if (frame.width != lastW || frame.height != lastH) {
                if (lastW != 0) flags |= KdvFlag::RES_CHANGED;
                lastW = frame.width;
                lastH = frame.height;
            }

            std::vector<uint8_t> hdr;
            if (useProtoV2) {
                frameSeq += 1;
                if (frameSeq == 0) frameSeq = 1;
                hdr = encodeKdv2Header(
                    flags,
                    static_cast<uint16_t>(frame.width),
                    static_cast<uint16_t>(frame.height),
                    frame.isHevc ? 1 : 0,
                    abr.tier(),
                    frameSeq,
                    frame.ptsUs,
                    monotonicUs(),
                    static_cast<uint32_t>(frame.data.size())
                );
            } else {
                KdvHeader h{flags, static_cast<uint16_t>(frame.width), static_cast<uint16_t>(frame.height),
                            frame.ptsUs, static_cast<uint32_t>(frame.data.size())};
                hdr = h.encode();
            }

            std::lock_guard<std::mutex> lk(sendMu);
            bool ok = sendAllBytes(fd, hdr.data(), hdr.size()) &&
                      sendAllBytes(fd, frame.data.data(), frame.data.size());
            if (!ok) markDead();
        },
        [&](const std::string& errMsg) {
            HostLogger::shared().warn("[stream] " + errMsg);
            markDead();
        },
        isWindow
    );

    int sndBuf = isUsb ? 524288 : 262144;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndBuf, sizeof(sndBuf));

    char keyHex[20];
    std::snprintf(keyHex, sizeof(keyHex), "%016llx", static_cast<unsigned long long>(udpKey));
    std::string okHdr = "HTTP/1.1 200 OK\r\n"
                        "Content-Type: application/x-desk2xr-h264\r\n"
                        "Cache-Control: no-cache\r\n"
                        "X-Desk2XR-Tcp-Input: 1\r\n"
                        "X-Desk2XR-Udp-Input: " + std::to_string(udpPort_) + "," + keyHex + "\r\n";
    if (encEnabled) okHdr += "X-Desk2XR-Input-Nonce: " + encNonceHex + "\r\n";
    if (useProtoV2) okHdr += "X-Desk2XR-Proto: 2\r\n";
    okHdr += "\r\n";

    {
        std::lock_guard<std::mutex> lk(sendMu);
        if (!sendAllStr(fd, okHdr)) return;
    }

    int encW = 0, encH = 0;
    if (!pipeline.start(&encW, &encH)) {
        markDead();
        return;
    }

    uint64_t sid = 0;
    {
        std::lock_guard<std::mutex> lk(sessionsMu_);
        sid = nextSessionId_++;
        activeStops_[sid] = markDead;
    }

    HostLogger::shared().info("[stream] START target=" + monitorId + " (" + clientIp + ") proto=" +
                              (useProtoV2 ? "v2" : "v1") + " enc=" + (encEnabled ? "aes256gcm" : "plain") +
                              " codec=" + (useHevc ? "HEVC" : "H264") + " " + std::to_string(encW) + "x" + std::to_string(encH));

    auto handleFeedback = [&](const D2xFeedbackPayload& fb) {
        if (auto nextBps = abr.onFeedback(fb)) {
            pipeline.updateBitrate(*nextBps);
        }
    };
    auto handleDeck = [&](const D2xDeckPayload& dp, uint16_t type) {
        pipeline.noteUserInput();
        if (type == ProtoV2::TYPE_DECK_STATE) {
            MutterDisplayManager::shared().applyDeckState(dp.latchedMods, dp.lockedMods);
        } else if (type == ProtoV2::TYPE_DECK_ACTION) {
            MutterDisplayManager::shared().executeDeckAction(dp.actionId);
        }
    };
    auto handleGamepad = [&](const D2xGamepadPayload& gp) {
        pipeline.noteUserInput();
        LinuxGamepadController::shared().applySnapshot(gp);
    };

    auto udpTarget = std::make_shared<UdpSessionTarget>(udpKey);
    udpTarget->authToken = authToken;
    udpTarget->v1Cipher = udpV1;
    udpTarget->v2Ciphers = udpV2;
    udpTarget->onInputPacket = [&, sid, isWindow](const KdiPacket& pkt) {
        const uint16_t baseCmd = pkt.cmd & 0x00FF;
        if (baseCmd == KdiCmd::WINDOW_FOCUS) {
            const bool focused = (pkt.buttonOrDelta != 0);
            pipeline.setWindowFocused(focused);
            if (isWindow && focused) {
                MutterDisplayManager::shared().activateWindowThrottled(monitorId);
            }
        } else if (baseCmd != KdiCmd::REQUEST_IDR) {
            pipeline.noteUserInput();
        }
        dispatchKdiInput(sid, monitorId, pkt, [&]() { pipeline.forceKeyframe(); });
    };
    udpTarget->onFeedback = handleFeedback;
    udpTarget->onDeck = handleDeck;
    udpTarget->onGamepad = handleGamepad;
    udpTarget->onForceKeyframe = [&]() { pipeline.forceKeyframe(); };

    if (discovery_) discovery_->registerUdpTarget(udpTarget);

    // Background thread for gamepad watchdog + DIR_H2C rumble/status feedback on /stream
    std::thread h2cThread([&]() {
        uint64_t h2cGpSeq = 1;
        uint64_t seenGpFbSeq = LinuxGamepadController::shared().currentFeedbackSeq();
        while (sessionAlive.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
            if (!sessionAlive.load()) break;
            LinuxGamepadController::shared().tickWatchdog();
            if (useProtoV2 && tcpH2C) {
                D2xGamepadFeedbackPayload gpFb;
                while (LinuxGamepadController::shared().pollFeedback(seenGpFbSeq, gpFb)) {
                    if (auto* gpCh = tcpH2C->channel(ProtoV2::CHAN_GAMEPAD)) {
                        if (auto pkt = gpCh->encryptKde2(ProtoV2::TYPE_GAMEPAD_FEEDBACK, 0, h2cGpSeq++, gpFb.encode())) {
                            std::lock_guard<std::mutex> lk(sendMu);
                            if (!sendAllBytes(fd, pkt->data(), pkt->size())) {
                                markDead();
                                break;
                            }
                        }
                    }
                }
            }
        }
    });

    while (sessionAlive.load()) {
        if (encEnabled) {
            uint8_t magicBuf[4];
            if (!recvExactBytes(fd, magicBuf, 4)) break;
            uint32_t magic = readLE32(magicBuf);

            if (magic == WireMagic::KDE2 && useProtoV2) {
                uint8_t hdrRaw[20];
                std::memcpy(hdrRaw, magicBuf, 4);
                if (!recvExactBytes(fd, hdrRaw + 4, 16)) break;
                auto k2h = Kde2Header::parse(hdrRaw, 20);
                if (!k2h || k2h->ver != ProtoV2::VER2 || k2h->payloadLen > ProtoV2::MAX_PAYLOAD) break;
                std::vector<uint8_t> ctAndTag(static_cast<size_t>(k2h->payloadLen) + 16);
                if (!recvExactBytes(fd, ctAndTag.data(), ctAndTag.size())) break;
                if (auto* ch = tcpV2 ? tcpV2->channel(k2h->chan) : nullptr) {
                    if (auto plain = ch->decryptKde2(*k2h, hdrRaw, ctAndTag.data(), k2h->payloadLen, ctAndTag.data() + k2h->payloadLen)) {
                        processV2Plain(k2h->chan, k2h->type, *plain, udpTarget);
                    }
                }
            } else if (magic == WireMagic::KDE1 && tcpV1) {
                uint8_t pkt40[40];
                std::memcpy(pkt40, magicBuf, 4);
                if (!recvExactBytes(fd, pkt40 + 4, 36)) break;
                if (auto plain12 = tcpV1->decryptKde1(pkt40, 40)) {
                    udpTarget->handlePlainKdi12(plain12->data(), false);
                }
            } else {
                break;
            }
        } else {
            uint8_t pkt16[16];
            if (!recvExactBytes(fd, pkt16, 16)) break;
            if (auto pkt = KdiPacket::decode(pkt16, 16)) {
                const uint16_t baseCmd = pkt->cmd & 0x00FF;
                if (baseCmd == KdiCmd::WINDOW_FOCUS) {
                    const bool focused = (pkt->buttonOrDelta != 0);
                    pipeline.setWindowFocused(focused);
                    if (isWindow && focused) {
                        MutterDisplayManager::shared().activateWindowThrottled(monitorId);
                    }
                } else if (baseCmd != KdiCmd::REQUEST_IDR) {
                    pipeline.noteUserInput();
                }
                dispatchKdiInput(sid, monitorId, *pkt, [&]() { pipeline.forceKeyframe(); });
            }
        }
    }

    markDead();
    udpTarget->markDead();
    if (h2cThread.joinable()) h2cThread.join();
    pipeline.stop();
    MutterDisplayManager::shared().cancelTouchSession(sid);
    MutterDisplayManager::shared().releaseAllInputs();
    if (discovery_) discovery_->unregisterUdpTarget(udpKey);
    size_t remaining = 0;
    {
        std::lock_guard<std::mutex> lk(sessionsMu_);
        activeStops_.erase(sid);
        remaining = activeStops_.size();
    }
    if (remaining == 0 && running_.load()) {
        auto& mgr = MutterDisplayManager::shared();
        if (mgr.isArOnlyMode() || mgr.isBlackoutEnabled()) {
            std::thread([this]() {
                std::this_thread::sleep_for(std::chrono::seconds(6));
                if (!running_.load()) return;
                if (activeSessionCount() > 0) return;
                auto& dm = MutterDisplayManager::shared();
                const bool wasBlackout = dm.isBlackoutEnabled();
                const bool wasArOnly = dm.isArOnlyMode();
                if (!wasBlackout && !wasArOnly) return;
                if (wasBlackout) {
                    dm.lockWorkstation();
                    std::this_thread::sleep_for(std::chrono::milliseconds(60));
                    dm.restoreOnExit();
                } else {
                    dm.restoreOnExit();
                    dm.lockWorkstation();
                }
                HostLogger::shared().info("[security] Safety fallback restored displays and locked Linux session");
            }).detach();
        }
    }
    HostLogger::shared().info("[stream] END target=" + monitorId + " (" + clientIp + ")");
}

} // namespace d2x
