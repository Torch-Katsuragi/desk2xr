#pragma once

#include <windows.h>
#include <oleauto.h>
#include <netfw.h>

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

#include "logger_win.hpp"

namespace desk2xr {

// Explicitly set Domain | Private | Public (7) instead of NET_FW_PROFILE2_ALL (0x7FFFFFFF).
// Omitting explicit Profile= entries caused rules on Windows 11 Build 26300 to stay in
// PersistentStore only and drop out of ActiveStore / netsh.
constexpr long DESK2XR_FW_PROFILES_ALL_EXPLICIT =
    NET_FW_PROFILE2_DOMAIN | NET_FW_PROFILE2_PRIVATE | NET_FW_PROFILE2_PUBLIC;

constexpr const wchar_t* DESK2XR_FW_RULE_TCP = L"Desk2XR Host TCP";
constexpr const wchar_t* DESK2XR_FW_RULE_UDP = L"Desk2XR Host UDP";
constexpr const wchar_t* DESK2XR_FW_RULE_APP = L"Desk2XR Host App";
constexpr const wchar_t* DESK2XR_FW_RULE_ADB = L"Desk2XR Host ADB";
constexpr const wchar_t* DESK2XR_FW_RULE_TSBRIDGE = L"Desk2XR Host TSBridge";

inline std::wstring fw_to_lower_w(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        out.push_back(static_cast<wchar_t>(std::towlower(ch)));
    }
    return out;
}

inline std::wstring normalize_fw_path_w(const std::wstring& raw) {
    std::wstring s = raw;
    auto is_ws = [](wchar_t ch) { return std::iswspace(ch) != 0; };
    while (!s.empty() && is_ws(s.front())) s.erase(s.begin());
    while (!s.empty() && is_ws(s.back())) s.pop_back();
    if (s.size() >= 2 && s.front() == L'"' && s.back() == L'"') {
        s = s.substr(1, s.size() - 2);
        while (!s.empty() && is_ws(s.front())) s.erase(s.begin());
        while (!s.empty() && is_ws(s.back())) s.pop_back();
    }
    if (s.empty()) return s;

    if (s.find(L'%') != std::wstring::npos) {
        DWORD needed = ExpandEnvironmentStringsW(s.c_str(), nullptr, 0);
        if (needed > 1 && needed < 32768) {
            std::wstring expanded(needed, L'\0');
            DWORD written = ExpandEnvironmentStringsW(s.c_str(), expanded.data(), needed);
            if (written > 0 && written <= needed) {
                expanded.resize(written - 1);
                s = std::move(expanded);
            }
        }
    }

    for (wchar_t& ch : s) {
        if (ch == L'/') ch = L'\\';
    }

    const bool isUnc = (s.size() >= 2 && s[0] == L'\\' && s[1] == L'\\');
    std::wstring collapsed;
    collapsed.reserve(s.size());
    size_t i = 0;
    if (isUnc) {
        collapsed.append(L"\\\\");
        while (i < s.size() && s[i] == L'\\') ++i;
    }
    bool prevSlash = false;
    for (; i < s.size(); ++i) {
        const wchar_t ch = s[i];
        if (ch == L'\\') {
            if (!prevSlash) collapsed.push_back(L'\\');
            prevSlash = true;
        } else {
            collapsed.push_back(ch);
            prevSlash = false;
        }
    }
    s = std::move(collapsed);

    while (s.size() > 1 && s.back() == L'\\') {
        if (s.size() == 3 && std::iswalpha(s[0]) && s[1] == L':') {
            break; // Preserve drive root such as "c:\"
        }
        s.pop_back();
    }
    return fw_to_lower_w(s);
}

inline bool is_managed_desk2xr_rule_name(const std::wstring& name) {
    const std::wstring low = fw_to_lower_w(name);
    return low == L"desk2xr host tcp" ||
           low == L"desk2xr host udp" ||
           low == L"desk2xr host app" ||
           low == L"desk2xr host adb" ||
           low == L"desk2xr host tsbridge";
}

inline bool is_auto_query_user_block_rule_name(const std::wstring& name) {
    const std::wstring low = fw_to_lower_w(name);
    return low == L"desk2xr host - android xr multi-monitor streaming server" ||
           low == L"desk2xr-host.exe" ||
           low == L"desk2xr-host" ||
           low == L"adb" ||
           low == L"adb.exe" ||
           low == L"desk2xr-tsbridge.exe" ||
           low == L"desk2xr-tsbridge";
}

struct FwRuleSnapshot {
    std::wstring name;
    std::wstring appName;
    std::wstring grouping;
    bool enabled = false;
    bool isInbound = false;
    bool isBlock = false;
};

enum class StaleBlockDisposition {
    Ignore,
    RemoveByName,
    DisableRuleOnly,
};

inline std::vector<StaleBlockDisposition> classify_stale_block_rules(
    const std::vector<FwRuleSnapshot>& rules,
    const std::vector<std::wstring>& targetExePaths
) {
    std::vector<std::wstring> normTargets;
    normTargets.reserve(targetExePaths.size());
    for (const auto& p : targetExePaths) {
        std::wstring np = normalize_fw_path_w(p);
        if (!np.empty()) normTargets.push_back(std::move(np));
    }

    const size_t n = rules.size();
    std::vector<bool> isCandidate(n, false);
    std::vector<std::wstring> normNames(n);
    for (size_t i = 0; i < n; ++i) {
        const auto& r = rules[i];
        normNames[i] = fw_to_lower_w(r.name);
        if (!r.enabled || !r.isInbound || !r.isBlock) continue;
        if (!r.grouping.empty()) continue;
        if (!is_auto_query_user_block_rule_name(r.name)) continue;
        const std::wstring normApp = normalize_fw_path_w(r.appName);
        if (normApp.empty()) continue;
        if (std::find(normTargets.begin(), normTargets.end(), normApp) != normTargets.end()) {
            isCandidate[i] = true;
        }
    }

    std::vector<StaleBlockDisposition> out(n, StaleBlockDisposition::Ignore);
    for (size_t i = 0; i < n; ++i) {
        if (!isCandidate[i]) continue;
        bool hasCollision = false;
        for (size_t j = 0; j < n; ++j) {
            if (!isCandidate[j] && normNames[j] == normNames[i]) {
                hasCollision = true;
                break;
            }
        }
        out[i] = hasCollision ? StaleBlockDisposition::DisableRuleOnly
                              : StaleBlockDisposition::RemoveByName;
    }
    return out;
}

namespace fw_detail {

struct ScopedBstr {
    BSTR bstr = nullptr;
    explicit ScopedBstr(const wchar_t* s) : bstr(s ? SysAllocString(s) : nullptr) {}
    ~ScopedBstr() {
        if (bstr) SysFreeString(bstr);
    }
    ScopedBstr(const ScopedBstr&) = delete;
    ScopedBstr& operator=(const ScopedBstr&) = delete;
};

inline std::wstring consume_bstr(BSTR b) {
    if (!b) return {};
    std::wstring s(b, SysStringLen(b));
    SysFreeString(b);
    return s;
}

inline int remove_all_fw_rules_by_name(INetFwRules* rules, const wchar_t* name) {
    if (!rules || !name || !*name) return 0;
    ScopedBstr bName(name);
    if (!bName.bstr) return 0;
    int removed = 0;
    for (int iter = 0; iter < 32; ++iter) {
        INetFwRule* found = nullptr;
        HRESULT hrItem = rules->Item(bName.bstr, &found);
        if (FAILED(hrItem) || !found) {
            break;
        }
        found->Release();
        HRESULT hrRem = rules->Remove(bName.bstr);
        if (FAILED(hrRem)) {
            DESK2XR_LOG_WARN("[firewall] INetFwRules::Remove('%ls') failed hr=0x%08lX",
                             name, static_cast<unsigned long>(hrRem));
            break;
        }
        ++removed;
    }
    return removed;
}

inline bool add_inbound_allow_fw_rule(
    INetFwRules* rules,
    const wchar_t* name,
    long protocol,
    const wchar_t* localPortsOrNull,
    const wchar_t* appPathOrNull
) {
    if (!rules || !name || !*name) return false;
    INetFwRule* rule = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&rule));
    if (FAILED(hr) || !rule) {
        DESK2XR_LOG_WARN("[firewall] CoCreateInstance(NetFwRule) failed hr=0x%08lX", static_cast<unsigned long>(hr));
        return false;
    }

    auto setBstr = [&](HRESULT (STDMETHODCALLTYPE INetFwRule::*fn)(BSTR), const wchar_t* val) -> HRESULT {
        ScopedBstr b(val);
        if (!b.bstr) return E_OUTOFMEMORY;
        return (rule->*fn)(b.bstr);
    };

    hr = setBstr(&INetFwRule::put_Name, name);
    if (SUCCEEDED(hr)) hr = rule->put_Direction(NET_FW_RULE_DIR_IN);
    if (SUCCEEDED(hr)) hr = rule->put_Action(NET_FW_ACTION_ALLOW);
    if (SUCCEEDED(hr)) hr = rule->put_Profiles(DESK2XR_FW_PROFILES_ALL_EXPLICIT);
    if (SUCCEEDED(hr)) hr = rule->put_Enabled(VARIANT_TRUE);
    // Protocol MUST be set before LocalPorts (otherwise E_INVALIDARG).
    if (SUCCEEDED(hr)) hr = rule->put_Protocol(protocol);
    if (SUCCEEDED(hr) && localPortsOrNull && *localPortsOrNull) {
        hr = setBstr(&INetFwRule::put_LocalPorts, localPortsOrNull);
    }
    if (SUCCEEDED(hr) && appPathOrNull && *appPathOrNull) {
        hr = setBstr(&INetFwRule::put_ApplicationName, appPathOrNull);
    }
    if (SUCCEEDED(hr)) {
        hr = rules->Add(rule);
    }
    rule->Release();
    if (FAILED(hr)) {
        DESK2XR_LOG_WARN("[firewall] Failed to add rule '%ls' hr=0x%08lX",
                         name, static_cast<unsigned long>(hr));
        return false;
    }
    return true;
}

} // namespace fw_detail

inline bool register_windows_firewall_rules(const std::wstring& installDirW) {
    std::wstring dir = installDirW;
    while (dir.size() > 1 && (dir.back() == L'\\' || dir.back() == L'/')) {
        if (dir.size() == 3 && std::iswalpha(dir[0]) && dir[1] == L':') break;
        dir.pop_back();
    }
    if (dir.empty()) {
        DESK2XR_LOG_WARN("[firewall] Empty install directory");
        return false;
    }

    const std::wstring hostExe = dir + L"\\desk2xr-host.exe";
    const std::wstring adbExe = dir + L"\\adb\\adb.exe";
    const std::wstring tsExe = dir + L"\\tsbridge\\desk2xr-tsbridge.exe";

    INetFwPolicy2* policy = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy));
    if (FAILED(hr) || !policy) {
        DESK2XR_LOG_WARN("[firewall] CoCreateInstance(NetFwPolicy2) failed hr=0x%08lX",
                         static_cast<unsigned long>(hr));
        return false;
    }

    INetFwRules* rules = nullptr;
    hr = policy->get_Rules(&rules);
    if (FAILED(hr) || !rules) {
        DESK2XR_LOG_WARN("[firewall] get_Rules failed hr=0x%08lX", static_cast<unsigned long>(hr));
        policy->Release();
        return false;
    }

    std::vector<INetFwRule*> enumeratedPtrs;
    std::vector<FwRuleSnapshot> snapshots;
    IUnknown* unkEnum = nullptr;
    if (SUCCEEDED(rules->get__NewEnum(&unkEnum)) && unkEnum) {
        IEnumVARIANT* enumVar = nullptr;
        if (SUCCEEDED(unkEnum->QueryInterface(IID_PPV_ARGS(&enumVar))) && enumVar) {
            VARIANT var;
            VariantInit(&var);
            ULONG fetched = 0;
            while (enumVar->Next(1, &var, &fetched) == S_OK && fetched == 1) {
                if (var.vt == VT_DISPATCH && var.pdispVal) {
                    INetFwRule* rule = nullptr;
                    if (SUCCEEDED(var.pdispVal->QueryInterface(IID_PPV_ARGS(&rule))) && rule) {
                        FwRuleSnapshot snap;
                        BSTR b = nullptr;
                        if (SUCCEEDED(rule->get_Name(&b))) snap.name = fw_detail::consume_bstr(b);
                        b = nullptr;
                        if (SUCCEEDED(rule->get_ApplicationName(&b))) snap.appName = fw_detail::consume_bstr(b);
                        b = nullptr;
                        if (SUCCEEDED(rule->get_Grouping(&b))) snap.grouping = fw_detail::consume_bstr(b);
                        VARIANT_BOOL en = VARIANT_FALSE;
                        if (SUCCEEDED(rule->get_Enabled(&en))) snap.enabled = (en == VARIANT_TRUE);
                        NET_FW_RULE_DIRECTION dirVal = NET_FW_RULE_DIR_MAX;
                        if (SUCCEEDED(rule->get_Direction(&dirVal))) snap.isInbound = (dirVal == NET_FW_RULE_DIR_IN);
                        NET_FW_ACTION actVal = NET_FW_ACTION_MAX;
                        if (SUCCEEDED(rule->get_Action(&actVal))) snap.isBlock = (actVal == NET_FW_ACTION_BLOCK);
                        snapshots.push_back(std::move(snap));
                        enumeratedPtrs.push_back(rule);
                    }
                }
                VariantClear(&var);
            }
            enumVar->Release();
        }
        unkEnum->Release();
    }

    const std::vector<std::wstring> targetExes = { hostExe, adbExe, tsExe };
    const auto dispositions = classify_stale_block_rules(snapshots, targetExes);

    int removedStaleBlocks = 0;
    int disabledStaleBlocks = 0;
    std::vector<std::wstring> removedNameList;
    for (size_t i = 0; i < dispositions.size(); ++i) {
        if (dispositions[i] == StaleBlockDisposition::DisableRuleOnly) {
            if (SUCCEEDED(enumeratedPtrs[i]->put_Enabled(VARIANT_FALSE))) {
                ++disabledStaleBlocks;
            }
        } else if (dispositions[i] == StaleBlockDisposition::RemoveByName) {
            const std::wstring lowName = fw_to_lower_w(snapshots[i].name);
            if (std::find(removedNameList.begin(), removedNameList.end(), lowName) == removedNameList.end()) {
                removedNameList.push_back(lowName);
                int r = fw_detail::remove_all_fw_rules_by_name(rules, snapshots[i].name.c_str());
                if (r > 0) {
                    removedStaleBlocks += r;
                } else if (SUCCEEDED(enumeratedPtrs[i]->put_Enabled(VARIANT_FALSE))) {
                    ++disabledStaleBlocks;
                }
            }
        }
    }

    for (INetFwRule* p : enumeratedPtrs) {
        p->Release();
    }
    enumeratedPtrs.clear();

    const wchar_t* managedNames[] = {
        DESK2XR_FW_RULE_TCP,
        DESK2XR_FW_RULE_UDP,
        DESK2XR_FW_RULE_APP,
        DESK2XR_FW_RULE_ADB,
        DESK2XR_FW_RULE_TSBRIDGE,
    };
    int removedManaged = 0;
    for (const wchar_t* name : managedNames) {
        removedManaged += fw_detail::remove_all_fw_rules_by_name(rules, name);
    }

    bool okTcp = fw_detail::add_inbound_allow_fw_rule(rules, DESK2XR_FW_RULE_TCP, NET_FW_IP_PROTOCOL_TCP, L"49152", nullptr);
    bool okUdp = fw_detail::add_inbound_allow_fw_rule(rules, DESK2XR_FW_RULE_UDP, NET_FW_IP_PROTOCOL_UDP, L"49153", nullptr);
    bool okApp = fw_detail::add_inbound_allow_fw_rule(rules, DESK2XR_FW_RULE_APP, NET_FW_IP_PROTOCOL_ANY, nullptr, hostExe.c_str());
    bool okAdb = fw_detail::add_inbound_allow_fw_rule(rules, DESK2XR_FW_RULE_ADB, NET_FW_IP_PROTOCOL_ANY, nullptr, adbExe.c_str());
    bool okTs = fw_detail::add_inbound_allow_fw_rule(rules, DESK2XR_FW_RULE_TSBRIDGE, NET_FW_IP_PROTOCOL_ANY, nullptr, tsExe.c_str());

    rules->Release();
    policy->Release();

    const bool allOk = okTcp && okUdp && okApp && okAdb && okTs;
    DESK2XR_LOG_INFO(
        "[firewall] register_windows_firewall_rules ok=%d dir='%ls' removed_managed=%d removed_stale_blocks=%d disabled_stale_blocks=%d added=(tcp=%d,udp=%d,app=%d,adb=%d,ts=%d)",
        allOk ? 1 : 0, dir.c_str(), removedManaged, removedStaleBlocks, disabledStaleBlocks,
        okTcp ? 1 : 0, okUdp ? 1 : 0, okApp ? 1 : 0, okAdb ? 1 : 0, okTs ? 1 : 0
    );
    return allOk;
}

inline bool unregister_windows_firewall_rules() {
    INetFwPolicy2* policy = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy));
    if (FAILED(hr) || !policy) {
        DESK2XR_LOG_WARN("[firewall] CoCreateInstance(NetFwPolicy2) failed hr=0x%08lX",
                         static_cast<unsigned long>(hr));
        return false;
    }

    INetFwRules* rules = nullptr;
    hr = policy->get_Rules(&rules);
    if (FAILED(hr) || !rules) {
        DESK2XR_LOG_WARN("[firewall] get_Rules failed hr=0x%08lX", static_cast<unsigned long>(hr));
        policy->Release();
        return false;
    }

    const wchar_t* managedNames[] = {
        DESK2XR_FW_RULE_TCP,
        DESK2XR_FW_RULE_UDP,
        DESK2XR_FW_RULE_APP,
        DESK2XR_FW_RULE_ADB,
        DESK2XR_FW_RULE_TSBRIDGE,
    };
    int removed = 0;
    for (const wchar_t* name : managedNames) {
        removed += fw_detail::remove_all_fw_rules_by_name(rules, name);
    }

    rules->Release();
    policy->Release();
    DESK2XR_LOG_INFO("[firewall] unregister_windows_firewall_rules removed=%d", removed);
    return true;
}

} // namespace desk2xr
