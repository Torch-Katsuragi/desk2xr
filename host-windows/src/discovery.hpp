#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <windns.h>

#include "sources.hpp"
#include "updater_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace desk2xr {

inline std::wstring utf8_to_wide_disc(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

inline bool contains_icase_w(const wchar_t* haystack, const wchar_t* needle) {
    if (!haystack || !needle || !*needle) return false;
    std::wstring h(haystack);
    std::wstring n(needle);
    for (auto& ch : h) ch = static_cast<wchar_t>(std::towlower(ch));
    for (auto& ch : n) ch = static_cast<wchar_t>(std::towlower(ch));
    return h.find(n) != std::wstring::npos;
}

inline bool is_usb_or_p2p_adapter(const IP_ADAPTER_ADDRESSES* aa) {
    if (!aa) return false;
    static const wchar_t* kTags[] = { L"usb", L"rndis", L"remote ndis", L"ncm", L"p2p", L"thunderbolt" };
    for (const wchar_t* tag : kTags) {
        if (contains_icase_w(aa->Description, tag) || contains_icase_w(aa->FriendlyName, tag)) {
            return true;
        }
    }
    return false;
}

inline int ipv4_priority(const std::string& ip, bool isUsbAdapter = false) {
    if (isUsbAdapter) return -1;
    if (ip.rfind("192.168.", 0) == 0) return 0;
    if (ip.rfind("10.", 0) == 0) return 1;
    if (ip.rfind("172.", 0) == 0) {
        int second = std::atoi(ip.c_str() + 4);
        if (second >= 16 && second <= 31) return 2;
    }
    if (ip.rfind("100.", 0) == 0) return 3;
    return 4;
}

inline std::vector<std::string> get_local_ipv4_addresses() {
    struct AddrItem {
        std::string ip;
        bool isUsb;
    };
    std::vector<AddrItem> items;
    ULONG bufLen = 16384;
    std::vector<uint8_t> buf(bufLen);
    auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = GetAdaptersAddresses(AF_INET, flags, nullptr, addrs, &bufLen);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufLen);
        addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        rc = GetAdaptersAddresses(AF_INET, flags, nullptr, addrs, &bufLen);
    }
    if (rc != NO_ERROR) return {};

    for (auto* aa = addrs; aa != nullptr; aa = aa->Next) {
        if (aa->OperStatus != IfOperStatusUp) continue;
        if (aa->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        bool usbAdp = is_usb_or_p2p_adapter(aa);
        for (auto* ua = aa->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
            if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
            char ipBuf[INET_ADDRSTRLEN]{};
            if (!inet_ntop(AF_INET, &sin->sin_addr, ipBuf, sizeof(ipBuf))) continue;
            std::string ip(ipBuf);
            if (ip.rfind("127.", 0) == 0) continue;
            if (!usbAdp && ip.rfind("169.254.", 0) == 0) continue;
            bool dup = false;
            for (const auto& it : items) {
                if (it.ip == ip) { dup = true; break; }
            }
            if (!dup) {
                items.push_back({ std::move(ip), usbAdp });
            }
        }
    }

    std::stable_sort(items.begin(), items.end(), [](const AddrItem& a, const AddrItem& b) {
        return ipv4_priority(a.ip, a.isUsb) < ipv4_priority(b.ip, b.isUsb);
    });
    std::vector<std::string> ips;
    ips.reserve(items.size());
    for (auto& it : items) {
        ips.push_back(std::move(it.ip));
    }
    return ips;
}

inline bool is_wired_usb_client_ip(const std::string& clientIp) {
    if (clientIp == "127.0.0.1") return true;
    in_addr clientIn{};
    if (inet_pton(AF_INET, clientIp.c_str(), &clientIn) != 1) return false;
    uint32_t clientHost = ntohl(clientIn.s_addr);

    ULONG bufLen = 16384;
    std::vector<uint8_t> buf(bufLen);
    auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = GetAdaptersAddresses(AF_INET, flags, nullptr, addrs, &bufLen);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufLen);
        addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        rc = GetAdaptersAddresses(AF_INET, flags, nullptr, addrs, &bufLen);
    }
    if (rc != NO_ERROR) return false;

    for (auto* aa = addrs; aa != nullptr; aa = aa->Next) {
        if (aa->OperStatus != IfOperStatusUp) continue;
        if (!is_usb_or_p2p_adapter(aa)) continue;
        for (auto* ua = aa->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
            if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
            uint32_t adpHost = ntohl(sin->sin_addr.s_addr);
            uint8_t plen = ua->OnLinkPrefixLength;
            if (plen == 0 || plen > 32) continue;
            uint32_t mask = (plen == 32) ? 0xFFFFFFFFu : (~0u << (32 - plen));
            if ((clientHost & mask) == (adpHost & mask)) {
                return true;
            }
        }
    }
    return false;
}

inline std::string ipv4_list_to_json(const std::vector<std::string>& ips) {
    std::ostringstream oss;
    oss << "[";
    for (size_t i = 0; i < ips.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "\"" << json_escape(ips[i]) << "\"";
    }
    oss << "]";
    return oss.str();
}

inline std::string string_list_to_json(const std::vector<std::string>& items) {
    return ipv4_list_to_json(items);
}

struct WolNetworkInfo {
    std::vector<std::string> macs;
    std::vector<std::string> broadcasts;
};

inline std::string format_mac_colon_upper(const uint8_t* bytes, size_t len) {
    if (!bytes || len != 6) return {};
    bool allZero = true;
    bool allFf = true;
    for (size_t i = 0; i < 6; ++i) {
        if (bytes[i] != 0x00) allZero = false;
        if (bytes[i] != 0xFF) allFf = false;
    }
    if (allZero || allFf) return {};
    if ((bytes[0] & 0x01u) != 0u) return {}; // reject multicast/group MAC
    char buf[18]{};
    std::snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
                  bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5]);
    return std::string(buf, 17);
}

inline std::string compute_directed_broadcast_ipv4(uint32_t ipHostOrder, uint8_t prefixLen) {
    if (prefixLen < 8 || prefixLen > 30) return {};
    if ((ipHostOrder >> 24) == 127u) return {};
    if ((ipHostOrder & 0xFFFF0000u) == 0xA9FE0000u) return {}; // 169.254.0.0/16
    if ((ipHostOrder & 0xFFC00000u) == 0x64400000u) return {}; // 100.64.0.0/10 (Tailscale/CGNAT)
    uint32_t mask = (~0u) << (32u - prefixLen);
    uint32_t bcastHost = ipHostOrder | (~mask);
    in_addr addr{};
    addr.s_addr = htonl(bcastHost);
    char buf[INET_ADDRSTRLEN]{};
    if (!inet_ntop(AF_INET, &addr, buf, sizeof(buf))) return {};
    return std::string(buf);
}

inline WolNetworkInfo get_local_wol_network_info() {
    WolNetworkInfo info;
    struct RankedMac {
        std::string mac;
        int rank;
    };
    std::vector<RankedMac> ranked;

    ULONG bufLen = 16384;
    std::vector<uint8_t> buf(bufLen);
    auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    ULONG flags = GAA_FLAG_INCLUDE_PREFIX | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = GetAdaptersAddresses(AF_INET, flags, nullptr, addrs, &bufLen);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufLen);
        addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        rc = GetAdaptersAddresses(AF_INET, flags, nullptr, addrs, &bufLen);
    }
    if (rc != NO_ERROR) return info;

    for (auto* aa = addrs; aa != nullptr; aa = aa->Next) {
        if (aa->IfType != IF_TYPE_ETHERNET_CSMACD && aa->IfType != IF_TYPE_IEEE80211) continue;
        if (aa->PhysicalAddressLength != 6) continue;

        MIB_IF_ROW2 ifRow{};
        ifRow.InterfaceLuid = aa->Luid;
        if (GetIfEntry2(&ifRow) != NO_ERROR) continue;
        if (ifRow.InterfaceAndOperStatusFlags.HardwareInterface == FALSE) continue;

        std::string mac = format_mac_colon_upper(aa->PhysicalAddress, aa->PhysicalAddressLength);
        if (!mac.empty()) {
            int rank = (aa->IfType == IF_TYPE_ETHERNET_CSMACD)
                ? ((aa->OperStatus == IfOperStatusUp) ? 0 : 1)
                : ((aa->OperStatus == IfOperStatusUp) ? 2 : 3);
            if (rank <= 2) {
                ranked.push_back({ mac, rank });
            }
        }

        if (aa->OperStatus != IfOperStatusUp) continue;
        if (is_usb_or_p2p_adapter(aa)) continue;

        for (auto* ua = aa->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
            if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
            uint32_t ipHost = ntohl(sin->sin_addr.s_addr);
            std::string bcast = compute_directed_broadcast_ipv4(ipHost, ua->OnLinkPrefixLength);
            if (!bcast.empty() &&
                std::find(info.broadcasts.begin(), info.broadcasts.end(), bcast) == info.broadcasts.end()) {
                info.broadcasts.push_back(std::move(bcast));
            }
        }
    }

    std::stable_sort(ranked.begin(), ranked.end(), [](const RankedMac& a, const RankedMac& b) {
        return a.rank < b.rank;
    });
    for (const auto& r : ranked) {
        if (std::find(info.macs.begin(), info.macs.end(), r.mac) == info.macs.end()) {
            info.macs.push_back(r.mac);
        }
    }
    return info;
}

inline bool test_wol_discovery_helpers_self_test() {
    const uint8_t validMac[6] = { 0x00, 0x53, 0x00, 0x11, 0x22, 0x33 };
    if (format_mac_colon_upper(validMac, 6) != "00:53:00:11:22:33") return false;
    const uint8_t zeroMac[6] = { 0, 0, 0, 0, 0, 0 };
    const uint8_t mcastMac[6] = { 0x01, 0x53, 0x00, 0x11, 0x22, 0x33 };
    const uint8_t bcastMac[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    if (!format_mac_colon_upper(zeroMac, 6).empty()) return false;
    if (!format_mac_colon_upper(mcastMac, 6).empty()) return false;
    if (!format_mac_colon_upper(bcastMac, 6).empty()) return false;

    if (compute_directed_broadcast_ipv4(0xC000020Au, 24) != "192.0.2.255") return false;
    if (!compute_directed_broadcast_ipv4(0x64400005u, 10).empty()) return false;
    if (!compute_directed_broadcast_ipv4(0x7F000001u, 8).empty()) return false;

    std::string j = string_list_to_json({ "00:53:00:11:22:33" });
    if (j != "[\"00:53:00:11:22:33\"]") return false;

    WolNetworkInfo live = get_local_wol_network_info();
    for (const auto& m : live.macs) {
        if (m.size() != 17) return false;
    }
    return true;
}

class MdnsAdvertiser {
public:
    ~MdnsAdvertiser() { stop(); }

    void start(const std::string& serverName, const std::string& hostId, uint16_t tcpPort) {
        stop();

        std::string safeName = serverName.empty() ? "Desk2XRHost" : serverName;
        for (char& c : safeName) {
            if (c == '.') c = '-';
        }
        m_serviceNameW = utf8_to_wide_disc(safeName + "._desk2xr._tcp.local");
        m_hostNameW = utf8_to_wide_disc(safeName + ".local");
        m_idW = utf8_to_wide_disc(hostId);
        m_nameW = utf8_to_wide_disc(serverName);
        m_verW = DESK2XR_HOST_VERSION_W;

        PCWSTR keys[3] = { L"id", L"name", L"ver" };
        PCWSTR vals[3] = { m_idW.c_str(), m_nameW.c_str(), m_verW.c_str() };

        m_instance = DnsServiceConstructInstance(
            m_serviceNameW.c_str(),
            m_hostNameW.c_str(),
            nullptr,
            nullptr,
            tcpPort,
            0,
            0,
            3,
            keys,
            vals
        );
        if (!m_instance) {
            DESK2XR_LOG_WARN("[mdns] DnsServiceConstructInstance failed");
            return;
        }

        ZeroMemory(&m_req, sizeof(m_req));
        m_req.Version = DNS_QUERY_REQUEST_VERSION1;
        m_req.InterfaceIndex = 0;
        m_req.pServiceInstance = m_instance;
        m_req.pRegisterCompletionCallback = &MdnsAdvertiser::on_register_complete;
        m_req.pQueryContext = this;
        m_req.unicastEnabled = FALSE;

        DWORD status = DnsServiceRegister(&m_req, &m_cancel);
        if (status == DNS_REQUEST_PENDING || status == ERROR_SUCCESS) {
            m_registered = true;
            DESK2XR_LOG_INFO("[mdns] Registering _desk2xr._tcp.local (status=%lu)", status);
        } else {
            DESK2XR_LOG_WARN("[mdns] DnsServiceRegister failed (status=%lu)", status);
            DnsServiceFreeInstance(m_instance);
            m_instance = nullptr;
        }
    }

    void stop() {
        if (m_registered) {
            DnsServiceDeRegister(&m_req, nullptr);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            m_registered = false;
        }
        if (m_instance) {
            DnsServiceFreeInstance(m_instance);
            m_instance = nullptr;
        }
    }

private:
    static VOID WINAPI on_register_complete(DWORD status, PVOID /*pQueryContext*/, PDNS_SERVICE_INSTANCE pInstance) {
        DESK2XR_LOG_INFO("[mdns] Registered _desk2xr._tcp.local (status=%lu)", status);
        if (pInstance) {
            DnsServiceFreeInstance(pInstance);
        }
    }

    std::wstring m_serviceNameW;
    std::wstring m_hostNameW;
    std::wstring m_idW;
    std::wstring m_nameW;
    std::wstring m_verW;
    PDNS_SERVICE_INSTANCE m_instance = nullptr;
    DNS_SERVICE_REGISTER_REQUEST m_req{};
    DNS_SERVICE_CANCEL m_cancel{};
    bool m_registered = false;
};

} // namespace desk2xr
