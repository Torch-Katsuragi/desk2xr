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
#include "text_json_win.hpp"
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

inline bool is_tailscale_cgnat_ip(const std::string& ip) {
    in_addr addr{};
    if (inet_pton(AF_INET, ip.c_str(), &addr) != 1) return false;
    uint32_t hostOrder = ntohl(addr.s_addr);
    // 100.64.0.0/10 -> mask 0xFFC00000 == 0x64400000 (100.64.0.0 .. 100.127.255.255)
    return (hostOrder & 0xFFC00000u) == 0x64400000u;
}

inline std::vector<std::string> pick_pairing_qr_ips(const std::vector<std::string>& effectiveIps) {
    std::vector<std::string> picked;
    std::string topLan;
    std::string topTs;
    for (const auto& ip : effectiveIps) {
        if (is_tailscale_cgnat_ip(ip)) {
            if (topTs.empty()) topTs = ip;
        } else {
            if (topLan.empty()) topLan = ip;
        }
    }
    if (!topLan.empty()) picked.push_back(topLan);
    if (!topTs.empty() && std::find(picked.begin(), picked.end(), topTs) == picked.end()) {
        picked.push_back(topTs);
    }
    for (const auto& ip : effectiveIps) {
        if (picked.size() >= 2) break;
        if (std::find(picked.begin(), picked.end(), ip) == picked.end()) {
            picked.push_back(ip);
        }
    }
    return picked;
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

class MdnsAdvertiser {
public:
    ~MdnsAdvertiser() { stop(); }

    void start(const std::string& serverName, const std::string& hostId, uint16_t tcpPort) {
        stop();

        std::string safeName = serverName.empty() ? "Desk2XRHost" : serverName;
        for (char& c : safeName) {
            if (c == '.') c = '-';
        }
        m_serviceNameW = utf8_to_wide(safeName + "._desk2xr._tcp.local");
        m_hostNameW = utf8_to_wide(safeName + ".local");
        m_idW = utf8_to_wide(hostId);
        m_nameW = utf8_to_wide(serverName);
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
