#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <windns.h>

#include "sources.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace kokage {

inline std::wstring utf8_to_wide_disc(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

inline int ipv4_priority(const std::string& ip) {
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
    std::vector<std::string> ips;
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
    if (rc != NO_ERROR) return ips;

    for (auto* aa = addrs; aa != nullptr; aa = aa->Next) {
        if (aa->OperStatus != IfOperStatusUp) continue;
        if (aa->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* ua = aa->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
            if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
            char ipBuf[INET_ADDRSTRLEN]{};
            if (!inet_ntop(AF_INET, &sin->sin_addr, ipBuf, sizeof(ipBuf))) continue;
            std::string ip(ipBuf);
            if (ip.rfind("127.", 0) == 0 || ip.rfind("169.254.", 0) == 0) continue;
            if (std::find(ips.begin(), ips.end(), ip) == ips.end()) {
                ips.push_back(std::move(ip));
            }
        }
    }

    std::stable_sort(ips.begin(), ips.end(), [](const std::string& a, const std::string& b) {
        return ipv4_priority(a) < ipv4_priority(b);
    });
    return ips;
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

        std::string safeName = serverName.empty() ? "KokageDeskHost" : serverName;
        for (char& c : safeName) {
            if (c == '.') c = '-';
        }
        m_serviceNameW = utf8_to_wide_disc(safeName + "._kokagedesk._tcp.local");
        m_hostNameW = utf8_to_wide_disc(safeName + ".local");
        m_idW = utf8_to_wide_disc(hostId);
        m_nameW = utf8_to_wide_disc(serverName);
        m_verW = L"0.1.0";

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
            std::printf("[mdns] DnsServiceConstructInstance failed\n");
            std::fflush(stdout);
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
            std::printf("[mdns] Registering _kokagedesk._tcp.local (status=%lu)\n", status);
        } else {
            std::printf("[mdns] DnsServiceRegister failed (status=%lu)\n", status);
            DnsServiceFreeInstance(m_instance);
            m_instance = nullptr;
        }
        std::fflush(stdout);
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
        std::printf("[mdns] Registered _kokagedesk._tcp.local (status=%lu)\n", status);
        std::fflush(stdout);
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

} // namespace kokage
