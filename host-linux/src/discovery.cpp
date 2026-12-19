#include "discovery.hpp"
#include "config.hpp"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
#include <cstring>

namespace d2x {

void UdpSessionTarget::handleUnencryptedMouseMove(uint32_t seq, float normX, float normY) {
    if (!isAlive()) return;
    {
        std::lock_guard<std::mutex> lk(seqMu_);
        if (lastSeq_ != 0 && static_cast<int32_t>(seq - lastSeq_) <= 0) return;
        lastSeq_ = seq;
    }
    KdiPacket pkt;
    pkt.cmd = KdiCmd::MOUSE_MOVE;
    pkt.normX = normX;
    pkt.normY = normY;
    if (onInputPacket) onInputPacket(pkt);
}

void UdpSessionTarget::handlePlainKdi12(const uint8_t plain12[12]) {
    if (!isAlive()) return;
    KdiPacket pkt = KdiPacket::decodePlain12(plain12);
    if (pkt.cmd == KdiCmd::REQUEST_IDR) {
        if (onForceKeyframe) onForceKeyframe();
    } else if (onInputPacket) {
        onInputPacket(pkt);
    }
}

DiscoveryService::DiscoveryService(uint16_t tcpPort, uint16_t udpPort)
    : tcpPort_(tcpPort), udpPort_(udpPort) {}

DiscoveryService::~DiscoveryService() {
    stop();
}

void DiscoveryService::registerUdpTarget(const std::shared_ptr<UdpSessionTarget>& target) {
    std::lock_guard<std::mutex> lk(mu_);
    targets_[target->key] = target;
}

void DiscoveryService::unregisterUdpTarget(uint64_t key) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = targets_.find(key);
    if (it != targets_.end()) {
        it->second->markDead();
        targets_.erase(it);
    }
}

void DiscoveryService::start() {
    if (running_.load()) return;
    startAvahi();

    int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        HostLogger::shared().err("[udp] socket() failed");
        return;
    }
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof(yes));
#endif
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(udpPort_);

    if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        HostLogger::shared().err("[udp] bind port " + std::to_string(udpPort_) + " failed errno=" + std::to_string(errno));
        ::close(fd);
        return;
    }

    struct timeval tv{};
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    // Join multicast 239.255.75.68 on INADDR_ANY and each local IPv4
    struct ip_mreq mreq{};
    inet_pton(AF_INET, "239.255.75.68", &mreq.imr_multiaddr);
    mreq.imr_interface.s_addr = htonl(INADDR_ANY);
    setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
    for (const auto& ip : getLocalIPv4Addresses()) {
        struct ip_mreq m2{};
        inet_pton(AF_INET, "239.255.75.68", &m2.imr_multiaddr);
        inet_pton(AF_INET, ip.c_str(), &m2.imr_interface);
        setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m2, sizeof(m2));
    }

    udpFd_ = fd;
    running_.store(true);
    udpThread_ = std::thread(&DiscoveryService::udpLoop, this);
}

void DiscoveryService::stop() {
    bool was = running_.exchange(false);
    int fd = -1;
    {
        std::lock_guard<std::mutex> lk(mu_);
        fd = udpFd_;
        udpFd_ = -1;
        for (auto& kv : targets_) kv.second->markDead();
        targets_.clear();
    }
    if (fd >= 0) {
        ::shutdown(fd, SHUT_RDWR);
        ::close(fd);
    }
    if (was && udpThread_.joinable()) {
        udpThread_.join();
    }
    stopAvahi();
}

void DiscoveryService::startAvahi() {
    auto cfg = ConfigStore::shared().snapshot().config;
    std::string portStr = std::to_string(tcpPort_);
    std::string txtId = "id=" + cfg.host_id;
    std::string txtVer = std::string("ver=") + DESK2XR_HOST_VERSION;
    std::string txtPort = "port=" + portStr;
    std::string txtOs = "os=linux";

    pid_t pid = ::fork();
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) ::close(devnull);
        }
        execlp("avahi-publish-service", "avahi-publish-service",
               cfg.server_name.c_str(), "_desk2xr._tcp", portStr.c_str(),
               txtId.c_str(), txtVer.c_str(), txtPort.c_str(), txtOs.c_str(),
               static_cast<char*>(nullptr));
        _exit(127);
    } else if (pid > 0) {
        avahiPid_ = pid;
        HostLogger::shared().info("[avahi] Publishing _desk2xr._tcp name=\"" + cfg.server_name + "\" port=" + portStr);
    }
}

void DiscoveryService::stopAvahi() {
    if (avahiPid_ > 0) {
        ::kill(avahiPid_, SIGTERM);
        int status = 0;
        ::waitpid(avahiPid_, &status, 0);
        avahiPid_ = -1;
    }
}

void DiscoveryService::udpLoop() {
    uint8_t buf[1024];
    while (running_.load()) {
        struct sockaddr_in from{};
        socklen_t fromLen = sizeof(from);
        ssize_t n = ::recvfrom(udpFd_, buf, sizeof(buf) - 1, 0, reinterpret_cast<struct sockaddr*>(&from), &fromLen);
        if (n <= 0) continue;

        if (n >= 4) {
            uint32_t magic = readLE32(buf);

            // KUE2 (Proto v2 encrypted UDP: 24B hdr + payload + 16B tag)
            if (magic == WireMagic::KUE2 && n >= 40) {
                auto u2h = Kue2Header::parse(buf, static_cast<size_t>(n));
                if (u2h && static_cast<size_t>(n) == static_cast<size_t>(24 + u2h->payloadLen + 16)) {
                    std::shared_ptr<UdpSessionTarget> target;
                    {
                        std::lock_guard<std::mutex> lk(mu_);
                        auto it = targets_.find(u2h->sessionKey);
                        if (it != targets_.end()) target = it->second;
                    }
                    if (target && target->isAlive() && target->v2Ciphers) {
                        if (auto* ch = target->v2Ciphers->channel(u2h->chan)) {
                            auto plain = ch->decryptKue2(*u2h, buf, buf + 24, u2h->payloadLen, buf + 24 + u2h->payloadLen);
                            if (plain) {
                                if (u2h->chan == ProtoV2::CHAN_INPUT && plain->size() == 12) {
                                    uint16_t cmd = readLE16(plain->data());
                                    if (cmd == 0) {
                                        ::sendto(udpFd_, "KUI1OK", 6, 0, reinterpret_cast<struct sockaddr*>(&from), fromLen);
                                    } else {
                                        target->handlePlainKdi12(plain->data());
                                    }
                                } else if (u2h->chan == ProtoV2::CHAN_FEEDBACK && u2h->type == ProtoV2::TYPE_FEEDBACK_METRICS) {
                                    if (auto fb = D2xFeedbackPayload::parse(plain->data(), plain->size()); fb && target->onFeedback) {
                                        target->onFeedback(*fb);
                                    }
                                } else if (u2h->chan == ProtoV2::CHAN_DECK && plain->size() == 8 && u2h->type == ProtoV2::TYPE_DECK_ACTION) {
                                    if (target->onDeckAction) target->onDeckAction((*plain)[2]);
                                }
                            }
                        }
                    }
                }
                continue;
            }

            // KUE1 (Proto v1 encrypted UDP: 44B)
            if (magic == WireMagic::KUE1 && n == 44) {
                uint64_t sk = readLE64(buf + 4);
                std::shared_ptr<UdpSessionTarget> target;
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    auto it = targets_.find(sk);
                    if (it != targets_.end()) target = it->second;
                }
                if (target && target->isAlive() && target->v1Cipher) {
                    if (auto res = target->v1Cipher->decryptKue1(buf, 44)) {
                        uint16_t cmd = readLE16(res->plain12.data());
                        if (cmd == 0) {
                            ::sendto(udpFd_, "KUI1OK", 6, 0, reinterpret_cast<struct sockaddr*>(&from), fromLen);
                        } else {
                            target->handlePlainKdi12(res->plain12.data());
                        }
                    }
                }
                continue;
            }
        }

        // KUI1 (plaintext UDP: 32B)
        if (n == static_cast<ssize_t>(KuiPacket::BYTE_SIZE)) {
            if (auto kui = KuiPacket::decode(buf, KuiPacket::BYTE_SIZE)) {
                std::shared_ptr<UdpSessionTarget> target;
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    auto it = targets_.find(kui->sessionKey);
                    if (it != targets_.end()) target = it->second;
                }
                if (target && !target->v1Cipher) {
                    if (kui->kdi.cmd == 0) {
                        ::sendto(udpFd_, "KUI1OK", 6, 0, reinterpret_cast<struct sockaddr*>(&from), fromLen);
                    } else if (kui->kdi.cmd == KdiCmd::MOUSE_MOVE) {
                        target->handleUnencryptedMouseMove(kui->seq, kui->kdi.normX, kui->kdi.normY);
                    }
                }
                continue;
            }
        }

        buf[n] = 0;
        std::string text(reinterpret_cast<char*>(buf), static_cast<size_t>(n));
        if (text.find("DESK2XR_DISCOVER") != std::string::npos) {
            auto cfg = ConfigStore::shared().snapshot().config;
            auto addrs = getLocalIPv4Addresses();
            std::string reply = "{\"id\":\"" + jsonEscape(cfg.host_id) + "\","
                                "\"name\":\"" + jsonEscape(cfg.server_name) + "\","
                                "\"port\":" + std::to_string(tcpPort_) + ","
                                "\"version\":\"" + std::string(DESK2XR_HOST_VERSION) + "\","
                                "\"addresses\":" + ipv4ListToJson(addrs) + "}";
            ::sendto(udpFd_, reply.data(), reply.size(), 0, reinterpret_cast<struct sockaddr*>(&from), fromLen);
        }
    }
}

} // namespace d2x
