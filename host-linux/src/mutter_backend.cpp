#include "mutter_backend.hpp"
#include "vk_keymap.hpp"
#include "pw_stream_helper.hpp"
#include <gio/gio.h>
#include <unistd.h>
#include <cmath>
#include <thread>

namespace d2x {

namespace {
GMainLoop* gMainLoop = nullptr;
std::mutex gNodeMu;
std::condition_variable gNodeCv;
std::unordered_map<std::string, uint32_t> gStreamNodes;

void onPipeWireStreamAdded(
    GDBusConnection*, const gchar*, const gchar* objectPath,
    const gchar*, const gchar*, GVariant* parameters, gpointer
) {
    if (!objectPath || !parameters) return;
    uint32_t nodeId = 0;
    g_variant_get(parameters, "(u)", &nodeId);
    {
        std::lock_guard<std::mutex> lk(gNodeMu);
        gStreamNodes[objectPath] = nodeId;
    }
    gNodeCv.notify_all();
}

std::string queryStreamMappingId(GDBusConnection* conn, const std::string& streamPath) {
    GError* err = nullptr;
    GVariant* res = g_dbus_connection_call_sync(
        conn,
        "org.gnome.Mutter.ScreenCast",
        streamPath.c_str(),
        "org.freedesktop.DBus.Properties",
        "Get",
        g_variant_new("(ss)", "org.gnome.Mutter.ScreenCast.Stream", "Parameters"),
        G_VARIANT_TYPE("(v)"),
        G_DBUS_CALL_FLAGS_NONE,
        2000,
        nullptr,
        &err
    );
    if (!res) {
        if (err) g_error_free(err);
        return "";
    }
    GVariant* inner = nullptr;
    g_variant_get(res, "(v)", &inner);
    std::string mappingId;
    if (inner) {
        const gchar* mid = nullptr;
        if (g_variant_lookup(inner, "mapping-id", "&s", &mid) && mid) {
            mappingId = mid;
        }
        g_variant_unref(inner);
    }
    g_variant_unref(res);
    return mappingId;
}
} // namespace

MutterDisplayManager& MutterDisplayManager::shared() {
    static MutterDisplayManager inst;
    return inst;
}

int MutterDisplayManager::mapWindowsVkToEvdev(uint16_t vk) {
    return mapWinVkToLinuxKey(vk);
}

void MutterDisplayManager::ensureEnvVars() {
    uid_t uid = getuid();
    std::string runDir = "/run/user/" + std::to_string(uid);
    if (!std::getenv("XDG_RUNTIME_DIR")) {
        setenv("XDG_RUNTIME_DIR", runDir.c_str(), 0);
    }
    if (!std::getenv("DBUS_SESSION_BUS_ADDRESS")) {
        std::string busAddr = "unix:path=" + runDir + "/bus";
        setenv("DBUS_SESSION_BUS_ADDRESS", busAddr.c_str(), 0);
    }
    if (!std::getenv("WAYLAND_DISPLAY")) {
        std::string wlPath = runDir + "/wayland-0";
        if (::access(wlPath.c_str(), F_OK) == 0) {
            setenv("WAYLAND_DISPLAY", "wayland-0", 0);
        }
    }
}

bool MutterDisplayManager::init() {
    std::lock_guard<std::mutex> lk(mu_);
    if (initialized_.load()) return true;
    ensureEnvVars();

    GError* err = nullptr;
    GDBusConnection* conn = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (!conn) {
        HostLogger::shared().err(std::string("[mutter] Failed to connect session D-Bus: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        return false;
    }

    if (!gMainLoop) {
        gMainLoop = g_main_loop_new(nullptr, FALSE);
        std::thread([]() { g_main_loop_run(gMainLoop); }).detach();
    }

    g_dbus_connection_signal_subscribe(
        conn,
        nullptr,
        "org.gnome.Mutter.ScreenCast.Stream",
        "PipeWireStreamAdded",
        nullptr,
        nullptr,
        G_DBUS_SIGNAL_FLAGS_NONE,
        &onPipeWireStreamAdded,
        nullptr,
        nullptr
    );

    GVariant* rdRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.RemoteDesktop", "/org/gnome/Mutter/RemoteDesktop",
        "org.gnome.Mutter.RemoteDesktop", "CreateSession",
        nullptr, G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &err
    );
    if (!rdRes) {
        HostLogger::shared().err(std::string("[mutter] RemoteDesktop.CreateSession failed: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        return false;
    }
    const gchar* rdPathC = nullptr;
    g_variant_get(rdRes, "(&o)", &rdPathC);
    rdSessionPath_ = rdPathC ? rdPathC : "";
    g_variant_unref(rdRes);

    GVariant* sidRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.RemoteDesktop", rdSessionPath_.c_str(),
        "org.freedesktop.DBus.Properties", "Get",
        g_variant_new("(ss)", "org.gnome.Mutter.RemoteDesktop.Session", "SessionId"),
        G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &err
    );
    if (!sidRes) {
        HostLogger::shared().err("[mutter] Failed to read RemoteDesktop SessionId");
        if (err) g_error_free(err);
        return false;
    }
    GVariant* sidVar = nullptr;
    g_variant_get(sidRes, "(v)", &sidVar);
    if (sidVar) {
        const gchar* sidStr = g_variant_get_string(sidVar, nullptr);
        if (sidStr) rdSessionId_ = sidStr;
        g_variant_unref(sidVar);
    }
    g_variant_unref(sidRes);

    GVariantBuilder scOpts;
    g_variant_builder_init(&scOpts, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&scOpts, "{sv}", "remote-desktop-session-id", g_variant_new_string(rdSessionId_.c_str()));

    GVariant* scRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.ScreenCast", "/org/gnome/Mutter/ScreenCast",
        "org.gnome.Mutter.ScreenCast", "CreateSession",
        g_variant_new("(a{sv})", &scOpts), G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &err
    );
    if (!scRes) {
        HostLogger::shared().err(std::string("[mutter] ScreenCast.CreateSession failed: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        return false;
    }
    const gchar* scPathC = nullptr;
    g_variant_get(scRes, "(&o)", &scPathC);
    scSessionPath_ = scPathC ? scPathC : "";
    g_variant_unref(scRes);

    GVariant* startRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.RemoteDesktop", rdSessionPath_.c_str(),
        "org.gnome.Mutter.RemoteDesktop.Session", "Start",
        nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &err
    );
    if (!startRes) {
        HostLogger::shared().err(std::string("[mutter] RemoteDesktop.Start failed: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        return false;
    }
    g_variant_unref(startRes);

    dbusConn_ = conn;
    initialized_.store(true);
    HostLogger::shared().info("[mutter] GNOME Mutter ScreenCast + RemoteDesktop session initialized");
    return true;
}

void MutterDisplayManager::shutdown() {
    restoreOnExit();
    std::lock_guard<std::mutex> lk(mu_);
    virtualSlots_.clear();
    physStreams_.clear();
    if (dbusConn_ && !rdSessionPath_.empty()) {
        auto* conn = static_cast<GDBusConnection*>(dbusConn_);
        GVariant* r = g_dbus_connection_call_sync(
            conn, "org.gnome.Mutter.RemoteDesktop", rdSessionPath_.c_str(),
            "org.gnome.Mutter.RemoteDesktop.Session", "Stop",
            nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr
        );
        if (r) g_variant_unref(r);
    }
    rdSessionPath_.clear();
    scSessionPath_.clear();
    initialized_.store(false);
}

bool MutterDisplayManager::isArOnlyMode() const {
    std::lock_guard<std::mutex> lk(mu_);
    return arOnlyMode_;
}

bool MutterDisplayManager::isBlackoutEnabled() const {
    std::lock_guard<std::mutex> lk(mu_);
    return blackoutEnabled_;
}

std::vector<LinuxMonitorInfo> MutterDisplayManager::enumerateMonitors() {
    if (!initialized_.load()) init();
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<LinuxMonitorInfo> result;
    if (!dbusConn_) return result;
    auto* conn = static_cast<GDBusConnection*>(dbusConn_);

    GError* err = nullptr;
    GVariant* res = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.DisplayConfig", "/org/gnome/Mutter/DisplayConfig",
        "org.gnome.Mutter.DisplayConfig", "GetCurrentState",
        nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 2500, nullptr, &err
    );

    struct DcMode {
        int w = 1920;
        int h = 1080;
        int hz = 60;
    };
    std::unordered_map<std::string, DcMode> activeModes;
    std::unordered_map<std::string, std::tuple<int, int, double, bool>> logicalInfo;
    std::vector<std::string> connectorOrder;

    if (res) {
        GVariant* monitorsVar = g_variant_get_child_value(res, 1);
        GVariant* logicalVar = g_variant_get_child_value(res, 2);

        GVariantIter lIter;
        g_variant_iter_init(&lIter, logicalVar);
        GVariant* lChild = nullptr;
        while ((lChild = g_variant_iter_next_value(&lIter)) != nullptr) {
            int32_t lx = 0, ly = 0;
            double scale = 1.0;
            uint32_t transform = 0;
            gboolean primary = FALSE;
            GVariant* monList = nullptr;
            g_variant_get_child(lChild, 0, "i", &lx);
            g_variant_get_child(lChild, 1, "i", &ly);
            g_variant_get_child(lChild, 2, "d", &scale);
            g_variant_get_child(lChild, 3, "u", &transform);
            g_variant_get_child(lChild, 4, "b", &primary);
            monList = g_variant_get_child_value(lChild, 5);
            if (monList) {
                GVariantIter mRefIter;
                g_variant_iter_init(&mRefIter, monList);
                GVariant* mRef = nullptr;
                while ((mRef = g_variant_iter_next_value(&mRefIter)) != nullptr) {
                    const gchar* connName = nullptr;
                    g_variant_get_child(mRef, 0, "&s", &connName);
                    if (connName) {
                        logicalInfo[connName] = {lx, ly, scale > 0.1 ? scale : 1.0, primary != FALSE};
                    }
                    g_variant_unref(mRef);
                }
                g_variant_unref(monList);
            }
            g_variant_unref(lChild);
        }

        GVariantIter mIter;
        g_variant_iter_init(&mIter, monitorsVar);
        GVariant* mChild = nullptr;
        while ((mChild = g_variant_iter_next_value(&mIter)) != nullptr) {
            GVariant* spec = g_variant_get_child_value(mChild, 0);
            GVariant* modes = g_variant_get_child_value(mChild, 1);
            const gchar* connName = nullptr;
            g_variant_get_child(spec, 0, "&s", &connName);
            if (connName) {
                std::string cStr(connName);
                // Meta-0 / MetaVirtualMonitor connectors belong to virtualSlots_
                if (cStr.rfind("Meta-", 0) != 0) {
                    connectorOrder.push_back(cStr);
                    DcMode chosen;
                    GVariantIter modeIter;
                    g_variant_iter_init(&modeIter, modes);
                    GVariant* modeItem = nullptr;
                    bool gotCurrent = false;
                    while ((modeItem = g_variant_iter_next_value(&modeIter)) != nullptr) {
                        int32_t mw = 0, mh = 0;
                        double mhz = 60.0;
                        g_variant_get_child(modeItem, 1, "i", &mw);
                        g_variant_get_child(modeItem, 2, "i", &mh);
                        g_variant_get_child(modeItem, 3, "d", &mhz);
                        GVariant* props = g_variant_get_child_value(modeItem, 6);
                        gboolean isCur = FALSE;
                        if (props) {
                            g_variant_lookup(props, "is-current", "b", &isCur);
                            g_variant_unref(props);
                        }
                        if (isCur || !gotCurrent) {
                            chosen.w = mw > 0 ? mw : 1920;
                            chosen.h = mh > 0 ? mh : 1080;
                            chosen.hz = mhz > 1.0 ? static_cast<int>(std::round(mhz)) : 60;
                            if (isCur) gotCurrent = true;
                        }
                        g_variant_unref(modeItem);
                    }
                    activeModes[cStr] = chosen;
                }
            }
            g_variant_unref(spec);
            g_variant_unref(modes);
            g_variant_unref(mChild);
        }

        g_variant_unref(monitorsVar);
        g_variant_unref(logicalVar);
        g_variant_unref(res);
    } else if (err) {
        g_error_free(err);
    }

    int idx = 0;
    for (const auto& connName : connectorOrder) {
        const auto& md = activeModes[connName];
        int lx = 0, ly = 0;
        double scale = 1.0;
        bool primary = (idx == 0);
        if (auto it = logicalInfo.find(connName); it != logicalInfo.end()) {
            std::tie(lx, ly, scale, primary) = it->second;
        }
        LinuxMonitorInfo info;
        info.id = "display_" + std::to_string(idx);
        info.connector = connName;
        info.name = "Ubuntu Display " + std::to_string(idx + 1) + " (" + connName + ")";
        info.device = connName;
        info.x = lx;
        info.y = ly;
        info.pixelWidth = md.w;
        info.pixelHeight = md.h;
        info.width = std::max(1, static_cast<int>(std::round(md.w / scale)));
        info.height = std::max(1, static_cast<int>(std::round(md.h / scale)));
        info.refreshHz = md.hz;
        info.dpiPercent = std::max(100, static_cast<int>(std::round(scale * 100.0)));
        info.isPrimary = primary && !arOnlyMode_;
        info.isVirtual = false;
        if (auto sit = physStreams_.find(connName); sit != physStreams_.end() && sit->second) {
            info.mappingId = sit->second->mappingId;
        }
        result.push_back(info);
        ++idx;
    }

    int autoX = result.empty() ? 0 : (result.back().x + result.back().width);
    for (size_t vi = 0; vi < virtualSlots_.size(); ++vi) {
        const auto& slot = virtualSlots_[vi];
        LinuxMonitorInfo vinfo;
        vinfo.id = slot.id;
        vinfo.connector = slot.id;
        vinfo.name = slot.name;
        vinfo.device = "MutterVirtual-" + std::to_string(slot.serial);
        vinfo.mappingId = slot.stream ? slot.stream->mappingId : "";
        vinfo.x = (slot.x != 0 || slot.y != 0 || vi == 0) ? slot.x : autoX;
        vinfo.y = slot.y;
        double scale = slot.dpiPercent / 100.0;
        vinfo.pixelWidth = slot.width;
        vinfo.pixelHeight = slot.height;
        vinfo.width = std::max(1, static_cast<int>(std::round(slot.width / scale)));
        vinfo.height = std::max(1, static_cast<int>(std::round(slot.height / scale)));
        vinfo.refreshHz = slot.hz;
        vinfo.dpiPercent = slot.dpiPercent;
        vinfo.isPrimary = (arOnlyMode_ && vi == 0) || (result.empty() && vi == 0);
        vinfo.isVirtual = true;
        autoX = vinfo.x + vinfo.width;
        result.push_back(vinfo);
    }

    return result;
}

std::optional<LinuxMonitorInfo> MutterDisplayManager::resolveDisplay(const std::string& id) {
    auto mons = enumerateMonitors();
    for (const auto& m : mons) {
        if (m.id == id || m.device == id || m.connector == id) return m;
    }
    if (!id.empty() && std::isdigit(static_cast<unsigned char>(id[0]))) {
        int idx = std::atoi(id.c_str());
        if (idx >= 0 && static_cast<size_t>(idx) < mons.size()) return mons[static_cast<size_t>(idx)];
    }
    for (const auto& m : mons) {
        if (m.isPrimary) return m;
    }
    if (!mons.empty()) return mons.front();
    return std::nullopt;
}

std::string MutterDisplayManager::sourcesJson() {
    auto allMons = enumerateMonitors();
    bool ar = isArOnlyMode();
    std::vector<LinuxMonitorInfo> mons;
    for (const auto& m : allMons) {
        if (!ar || m.isVirtual) mons.push_back(m);
    }
    std::string items;
    for (size_t i = 0; i < mons.size(); ++i) {
        if (i > 0) items += ",";
        const auto& m = mons[i];
        items += "{"
                 "\"id\":\"" + jsonEscape(m.id) + "\","
                 "\"name\":\"" + jsonEscape(m.name) + "\","
                 "\"device\":\"" + jsonEscape(m.device) + "\","
                 "\"x\":" + std::to_string(m.x) + ","
                 "\"y\":" + std::to_string(m.y) + ","
                 "\"width\":" + std::to_string(m.width) + ","
                 "\"height\":" + std::to_string(m.height) + ","
                 "\"refresh_hz\":" + std::to_string(m.refreshHz) + ","
                 "\"dpi_percent\":" + std::to_string(m.dpiPercent) + ","
                 "\"is_primary\":" + std::string(m.isPrimary ? "true" : "false") + ","
                 "\"is_virtual\":" + std::string(m.isVirtual ? "true" : "false") +
                 "}";
    }
    return "{\"monitors\":[" + items + "],\"windows\":[]}";
}

std::string MutterDisplayManager::stateJson() {
    auto mons = enumerateMonitors();
    int virt = 0, phys = 0;
    for (const auto& m : mons) {
        if (m.isVirtual) ++virt; else ++phys;
    }
    bool ar = isArOnlyMode() && virt > 0;
    int physRep = ar ? 0 : phys;
    bool bo = isBlackoutEnabled() && !ar && phys > 0;
    return std::string("{\"ok\":true,\"vdd_available\":") + (isVddAvailable() ? "true" : "false") +
           ",\"ar_only_mode\":" + (ar ? "true" : "false") +
           ",\"physical_blackout\":" + (bo ? "true" : "false") +
           ",\"virtual_count\":" + std::to_string(virt) +
           ",\"physical_active_count\":" + std::to_string(physRep) + "}";
}

std::shared_ptr<PipeWireCaptureStream> MutterDisplayManager::ensureMonitorStreamLocked(const LinuxMonitorInfo& mon) {
    if (mon.isVirtual) {
        for (auto& slot : virtualSlots_) {
            if (slot.id == mon.id) return slot.stream;
        }
        return nullptr;
    }
    if (auto it = physStreams_.find(mon.connector); it != physStreams_.end() && it->second) {
        return it->second;
    }
    if (!dbusConn_ || scSessionPath_.empty()) return nullptr;
    auto* conn = static_cast<GDBusConnection*>(dbusConn_);

    GVariantBuilder opts;
    g_variant_builder_init(&opts, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&opts, "{sv}", "cursor-mode", g_variant_new_uint32(1)); // Embedded cursor

    GError* err = nullptr;
    GVariant* stRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.ScreenCast", scSessionPath_.c_str(),
        "org.gnome.Mutter.ScreenCast.Session", "RecordMonitor",
        g_variant_new("(sa{sv})", mon.connector.c_str(), &opts),
        G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &err
    );
    if (!stRes) {
        HostLogger::shared().err(std::string("[mutter] RecordMonitor failed: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        return nullptr;
    }
    const gchar* stPathC = nullptr;
    g_variant_get(stRes, "(&o)", &stPathC);
    std::string stPath = stPathC ? stPathC : "";
    g_variant_unref(stRes);

    GVariant* startRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.ScreenCast", stPath.c_str(),
        "org.gnome.Mutter.ScreenCast.Stream", "Start",
        nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &err
    );
    if (!startRes) {
        HostLogger::shared().err(std::string("[mutter] Stream.Start failed: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        return nullptr;
    }
    g_variant_unref(startRes);

    uint32_t nodeId = 0;
    {
        std::unique_lock<std::mutex> nlk(gNodeMu);
        gNodeCv.wait_for(nlk, std::chrono::milliseconds(2500), [&]() {
            return gStreamNodes.find(stPath) != gStreamNodes.end();
        });
        if (auto it = gStreamNodes.find(stPath); it != gStreamNodes.end()) nodeId = it->second;
    }
    if (nodeId == 0) {
        HostLogger::shared().err("[mutter] Timed out waiting for PipeWire node on " + mon.connector);
        return nullptr;
    }

    auto pw = std::make_shared<PipeWireCaptureStream>();
    pw->nodeId = nodeId;
    pw->streamObjPath = stPath;
    pw->mappingId = queryStreamMappingId(conn, stPath);
    pw->reqWidth = mon.pixelWidth;
    pw->reqHeight = mon.pixelHeight;
    pw->reqHz = mon.refreshHz;
    pw->isVirtual = false;

    if (!pw->start()) {
        HostLogger::shared().err("[mutter] Failed to start PipeWire stream for " + mon.connector);
        return nullptr;
    }

    {
        std::unique_lock<std::mutex> flk(pw->frameMu);
        pw->frameCv.wait_for(flk, std::chrono::milliseconds(600), [&]() { return !pw->latestFrame.pixels.empty(); });
    }
    physStreams_[mon.connector] = pw;
    HostLogger::shared().info("[mutter] Started PipeWire capture for " + mon.connector + " node=" + std::to_string(nodeId));
    return pw;
}

std::shared_ptr<PipeWireCaptureStream> MutterDisplayManager::createVirtualStreamLocked(uint32_t serial, const std::string& name, int width, int height, int hz) {
    if (!dbusConn_ || scSessionPath_.empty()) return nullptr;
    auto* conn = static_cast<GDBusConnection*>(dbusConn_);

    GVariantBuilder opts;
    g_variant_builder_init(&opts, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&opts, "{sv}", "cursor-mode", g_variant_new_uint32(1));
    g_variant_builder_add(&opts, "{sv}", "is-platform", g_variant_new_boolean(TRUE));

    GError* err = nullptr;
    GVariant* stRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.ScreenCast", scSessionPath_.c_str(),
        "org.gnome.Mutter.ScreenCast.Session", "RecordVirtual",
        g_variant_new("(a{sv})", &opts),
        G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &err
    );
    if (!stRes) {
        HostLogger::shared().err(std::string("[mutter] RecordVirtual failed: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        return nullptr;
    }
    const gchar* stPathC = nullptr;
    g_variant_get(stRes, "(&o)", &stPathC);
    std::string stPath = stPathC ? stPathC : "";
    g_variant_unref(stRes);

    GVariant* startRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.ScreenCast", stPath.c_str(),
        "org.gnome.Mutter.ScreenCast.Stream", "Start",
        nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &err
    );
    if (!startRes) {
        if (err) g_error_free(err);
        return nullptr;
    }
    g_variant_unref(startRes);

    uint32_t nodeId = 0;
    {
        std::unique_lock<std::mutex> nlk(gNodeMu);
        gNodeCv.wait_for(nlk, std::chrono::milliseconds(2500), [&]() {
            return gStreamNodes.find(stPath) != gStreamNodes.end();
        });
        if (auto it = gStreamNodes.find(stPath); it != gStreamNodes.end()) nodeId = it->second;
    }
    if (nodeId == 0) return nullptr;

    auto pw = std::make_shared<PipeWireCaptureStream>();
    pw->nodeId = nodeId;
    pw->streamObjPath = stPath;
    pw->mappingId = queryStreamMappingId(conn, stPath);
    pw->reqWidth = width;
    pw->reqHeight = height;
    pw->reqHz = hz;
    pw->isVirtual = true;

    if (!pw->start()) return nullptr;
    {
        std::unique_lock<std::mutex> flk(pw->frameMu);
        pw->frameCv.wait_for(flk, std::chrono::milliseconds(800), [&]() { return !pw->latestFrame.pixels.empty(); });
    }
    if (pw->mappingId.empty()) {
        pw->mappingId = queryStreamMappingId(conn, stPath);
    }
    HostLogger::shared().info("[vdd] Created Mutter virtual display " + name + " (" + std::to_string(width) + "x" + std::to_string(height) + "@" + std::to_string(hz) + "Hz, node=" + std::to_string(nodeId) + ")");
    return pw;
}

uint64_t MutterDisplayManager::subscribeMonitorFrames(const std::string& monitorId, FrameCallback cb, int* outW, int* outH) {
    auto monOpt = resolveDisplay(monitorId);
    if (!monOpt) return 0;

    std::shared_ptr<PipeWireCaptureStream> pw;
    {
        std::lock_guard<std::mutex> lk(mu_);
        pw = ensureMonitorStreamLocked(*monOpt);
    }
    if (!pw) return 0;

    uint64_t subId = 0;
    RawFrame initial;
    {
        std::lock_guard<std::mutex> flk(pw->frameMu);
        subId = pw->nextSubId++;
        pw->subscribers[subId] = cb;
        initial = pw->latestFrame;
        if (outW) *outW = initial.width > 0 ? initial.width : monOpt->pixelWidth;
        if (outH) *outH = initial.height > 0 ? initial.height : monOpt->pixelHeight;
    }
    if (!initial.pixels.empty() && cb) {
        cb(initial);
    }
    return subId;
}

void MutterDisplayManager::unsubscribeMonitorFrames(const std::string& monitorId, uint64_t subId) {
    if (subId == 0) return;
    auto monOpt = resolveDisplay(monitorId);
    if (!monOpt) return;
    std::shared_ptr<PipeWireCaptureStream> pw;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (monOpt->isVirtual) {
            for (auto& s : virtualSlots_) if (s.id == monOpt->id) pw = s.stream;
        } else if (auto it = physStreams_.find(monOpt->connector); it != physStreams_.end()) {
            pw = it->second;
        }
    }
    if (pw) {
        std::lock_guard<std::mutex> flk(pw->frameMu);
        pw->subscribers.erase(subId);
    }
}

std::vector<uint8_t> MutterDisplayManager::captureThumbnailJpeg(const std::string& monitorId, int maxW) {
    auto monOpt = resolveDisplay(monitorId);
    if (!monOpt) return {};
    std::shared_ptr<PipeWireCaptureStream> pw;
    {
        std::lock_guard<std::mutex> lk(mu_);
        pw = ensureMonitorStreamLocked(*monOpt);
    }
    if (!pw) return {};
    RawFrame snap;
    {
        std::unique_lock<std::mutex> flk(pw->frameMu);
        if (pw->latestFrame.pixels.empty()) {
            pw->frameCv.wait_for(flk, std::chrono::milliseconds(500), [&]() { return !pw->latestFrame.pixels.empty(); });
        }
        snap = pw->latestFrame;
    }
    return encodeFrameToJpeg(snap, maxW);
}

std::pair<std::string, std::string> MutterDisplayManager::addVirtualMonitor(int width, int height, int hz) {
    if (!initialized_.load() && !init()) return {"", "vdd_unavailable"};
    std::lock_guard<std::mutex> lk(mu_);
    if (virtualSlots_.size() >= 4) return {"", "max_virtual_monitors_reached"};
    int w = std::clamp((width > 0 ? width : 1920) & ~1, 640, 4096);
    int h = std::clamp((height > 0 ? height : 1080) & ~1, 480, 2560);
    int rate = std::clamp(hz > 0 ? hz : 60, 15, 120);
    uint32_t serial = nextVirtualSerial_++;
    std::string id = "vdisplay_" + std::to_string(serial);
    std::string name = "Desk2XR Virtual " + std::to_string(virtualSlots_.size() + 1);

    auto pw = createVirtualStreamLocked(serial, name, w, h, rate);
    if (!pw) return {"", "virtual_display_create_failed"};

    VirtualDisplaySlot slot;
    slot.id = id;
    slot.name = name;
    slot.serial = serial;
    slot.width = w;
    slot.height = h;
    slot.hz = rate;
    slot.stream = pw;
    virtualSlots_.push_back(std::move(slot));
    return {id, ""};
}

bool MutterDisplayManager::removeVirtualMonitor(const std::string& id) {
    std::shared_ptr<PipeWireCaptureStream> removedStream;
    std::string streamPath;
    GDBusConnection* conn = nullptr;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (virtualSlots_.empty()) return false;
        size_t idx = virtualSlots_.size() - 1;
        if (!id.empty()) {
            bool found = false;
            for (size_t i = 0; i < virtualSlots_.size(); ++i) {
                if (virtualSlots_[i].id == id) { idx = i; found = true; break; }
            }
            if (!found) return false;
        }
        removedStream = virtualSlots_[idx].stream;
        streamPath = removedStream ? removedStream->streamObjPath : "";
        conn = static_cast<GDBusConnection*>(dbusConn_);
        virtualSlots_.erase(virtualSlots_.begin() + static_cast<ptrdiff_t>(idx));
    }
    if (removedStream) removedStream->stop();
    if (conn && !streamPath.empty()) {
        GVariant* r = g_dbus_connection_call_sync(
            conn, "org.gnome.Mutter.ScreenCast", streamPath.c_str(),
            "org.gnome.Mutter.ScreenCast.Stream", "Stop",
            nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr
        );
        if (r) g_variant_unref(r);
    }
    return true;
}

void MutterDisplayManager::setVirtualCount(int count, int width, int height, int hz) {
    int target = std::clamp(count, 0, 4);
    while (true) {
        size_t cur = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            cur = virtualSlots_.size();
        }
        if (static_cast<int>(cur) < target) {
            auto [addedId, err] = addVirtualMonitor(width, height, hz);
            if (addedId.empty()) break;
        } else if (static_cast<int>(cur) > target) {
            if (!removeVirtualMonitor("")) break;
        } else {
            break;
        }
    }
}

bool MutterDisplayManager::updateVirtualResolution(const std::string& id, int width, int height, int hz) {
    int w = std::clamp(width & ~1, 640, 4096);
    int h = std::clamp(height & ~1, 480, 2560);
    std::shared_ptr<PipeWireCaptureStream> oldStream;
    std::string oldPath;
    GDBusConnection* conn = nullptr;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& slot : virtualSlots_) {
            if (slot.id == id) {
                int rate = hz > 0 ? std::clamp(hz, 15, 120) : slot.hz;
                if (slot.width == w && slot.height == h && slot.hz == rate) return true;
                auto newPw = createVirtualStreamLocked(slot.serial, slot.name, w, h, rate);
                if (!newPw) return false;
                if (slot.stream) {
                    std::lock_guard<std::mutex> flk(slot.stream->frameMu);
                    newPw->subscribers = slot.stream->subscribers;
                    newPw->nextSubId = slot.stream->nextSubId;
                }
                oldStream = slot.stream;
                oldPath = oldStream ? oldStream->streamObjPath : "";
                conn = static_cast<GDBusConnection*>(dbusConn_);
                slot.stream = newPw;
                slot.width = w;
                slot.height = h;
                slot.hz = rate;
                break;
            }
        }
    }
    if (!oldStream) return false;
    oldStream->stop();
    if (conn && !oldPath.empty()) {
        GVariant* r = g_dbus_connection_call_sync(
            conn, "org.gnome.Mutter.ScreenCast", oldPath.c_str(),
            "org.gnome.Mutter.ScreenCast.Stream", "Stop",
            nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr
        );
        if (r) g_variant_unref(r);
    }
    return true;
}

bool MutterDisplayManager::setDpi(const std::string& id, int dpi) {
    std::lock_guard<std::mutex> lk(mu_);
    for (auto& slot : virtualSlots_) {
        if (slot.id == id) {
            slot.dpiPercent = (dpi >= 150) ? 200 : 100;
            return true;
        }
    }
    return false;
}

MutterDisplayManager::AdaptResult MutterDisplayManager::adaptAspect(const std::string& id, int ratioMilli, int areaKpix) {
    int curW = 0, curH = 0, hz = 60;
    {
        std::lock_guard<std::mutex> lk(mu_);
        bool found = false;
        for (const auto& slot : virtualSlots_) {
            if (slot.id == id) {
                curW = slot.width;
                curH = slot.height;
                hz = slot.hz;
                found = true;
                break;
            }
        }
        if (!found) return {};
    }
    double ratio = std::clamp(ratioMilli / 1000.0, 0.35, 3.65);
    double area = std::clamp(areaKpix * 1000.0, 480000.0, 8847360.0);
    int targetW = static_cast<int>(std::round(std::sqrt(area * ratio)));
    int targetH = static_cast<int>(std::round(std::sqrt(area / ratio)));
    if (targetW > 4096) {
        double s = 4096.0 / targetW;
        targetW = 4096;
        targetH = static_cast<int>(std::round(targetH * s));
    }
    if (targetH > 2560) {
        double s = 2560.0 / targetH;
        targetH = 2560;
        targetW = static_cast<int>(std::round(targetW * s));
    }
    targetW = std::max(640, (targetW + 1) & ~1);
    targetH = std::max(480, (targetH + 1) & ~1);
    if (std::abs(targetW - curW) <= 16 && std::abs(targetH - curH) <= 16) {
        return {true, curW, curH, hz, false};
    }
    bool ok = updateVirtualResolution(id, targetW, targetH, hz);
    return {ok, targetW, targetH, hz, ok};
}

bool MutterDisplayManager::setLayout(const std::vector<LayoutEntry>& entries) {
    std::lock_guard<std::mutex> lk(mu_);
    bool any = false;
    for (const auto& e : entries) {
        for (auto& slot : virtualSlots_) {
            if (slot.id == e.id) {
                slot.x = e.x;
                slot.y = e.y;
                any = true;
            }
        }
    }
    return any || !entries.empty();
}

std::pair<bool, std::string> MutterDisplayManager::setBlackout(bool enabled) {
    std::lock_guard<std::mutex> lk(mu_);
    blackoutEnabled_ = enabled;
    return {true, ""};
}

std::pair<bool, std::string> MutterDisplayManager::setArOnlyMode(bool arOnly, int virtualCount, int width, int height, int hz, int dpi) {
    if (arOnly) {
        if (!isVddAvailable() && !init()) return {false, "vdd_unavailable"};
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!arOnlyMode_) virtualCountBeforeAr_ = static_cast<int>(virtualSlots_.size());
        }
        int want = std::clamp(virtualCount > 0 ? virtualCount : 1, 1, 4);
        setVirtualCount(want, width > 0 ? width : 1920, height > 0 ? height : 1080, hz > 0 ? hz : 60);
        if (dpi > 0) {
            std::vector<std::string> ids;
            {
                std::lock_guard<std::mutex> lk(mu_);
                for (const auto& s : virtualSlots_) ids.push_back(s.id);
            }
            for (const auto& vid : ids) setDpi(vid, dpi);
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            arOnlyMode_ = true;
        }
        return {true, ""};
    } else {
        int prevCount = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            prevCount = virtualCountBeforeAr_;
            arOnlyMode_ = false;
        }
        if (prevCount == 0) setVirtualCount(0, 1920, 1080, 60);
        return {true, ""};
    }
}

void MutterDisplayManager::restoreOnExit() {
    releaseAllInputs();
    if (isArOnlyMode()) {
        setArOnlyMode(false, 0, 0, 0, 0, 0);
    }
}

static void callRdVoid(GDBusConnection* conn, const std::string& rdPath, const char* method, GVariant* params) {
    if (!conn || rdPath.empty()) {
        if (params) {
            g_variant_ref_sink(params);
            g_variant_unref(params);
        }
        return;
    }
    g_dbus_connection_call(
        conn, "org.gnome.Mutter.RemoteDesktop", rdPath.c_str(),
        "org.gnome.Mutter.RemoteDesktop.Session", method,
        params, nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr, nullptr
    );
}

void MutterDisplayManager::injectMouseMove(const std::string& monitorId, float normX, float normY) {
    auto monOpt = resolveDisplay(monitorId);
    if (!monOpt) return;
    GDBusConnection* conn = nullptr;
    std::string rdPath, mappingId;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
        auto pw = ensureMonitorStreamLocked(*monOpt);
        mappingId = pw ? pw->mappingId : monOpt->mappingId;
    }
    if (!conn || mappingId.empty()) return;
    double nx = std::clamp(static_cast<double>(normX), 0.0, 1.0);
    double ny = std::clamp(static_cast<double>(normY), 0.0, 1.0);
    double x = nx * std::max(1, monOpt->width - 1);
    double y = ny * std::max(1, monOpt->height - 1);
    callRdVoid(conn, rdPath, "NotifyPointerMotionAbsolute", g_variant_new("(sdd)", mappingId.c_str(), x, y));
}

void MutterDisplayManager::injectMouseButton(const std::string& monitorId, int16_t button, bool isDown, float normX, float normY) {
    injectMouseMove(monitorId, normX, normY);
    int evBtn = BTN_LEFT;
    {
        std::lock_guard<std::mutex> ilk(inputMu_);
        if (button == 2) { evBtn = BTN_RIGHT; rightDown_ = isDown; }
        else if (button == 3) { evBtn = BTN_MIDDLE; middleDown_ = isDown; }
        else { evBtn = BTN_LEFT; leftDown_ = isDown; }
    }
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    callRdVoid(conn, rdPath, "NotifyPointerButton", g_variant_new("(ib)", evBtn, isDown ? TRUE : FALSE));
}

void MutterDisplayManager::injectWheel(const std::string& monitorId, int32_t delta, bool horizontal, float normX, float normY) {
    injectMouseMove(monitorId, normX, normY);
    int32_t steps = static_cast<int32_t>(std::round(-static_cast<double>(delta) / 120.0));
    if (steps == 0) steps = (delta > 0) ? -1 : 1;
    uint32_t axis = horizontal ? 1 : 0;
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    callRdVoid(conn, rdPath, "NotifyPointerAxisDiscrete", g_variant_new("(ui)", axis, steps));
}

void MutterDisplayManager::injectTouch(const std::string& monitorId, uint16_t cmd, float normX, float normY) {
    if (cmd == KdiCmd::TOUCH_DOWN) {
        bool already = false;
        {
            std::lock_guard<std::mutex> ilk(inputMu_);
            already = touchActive_;
            touchActive_ = true;
        }
        if (!already) injectMouseButton(monitorId, 1, true, normX, normY);
    } else if (cmd == KdiCmd::TOUCH_MOVE) {
        injectMouseMove(monitorId, normX, normY);
    } else {
        bool was = false;
        {
            std::lock_guard<std::mutex> ilk(inputMu_);
            was = touchActive_;
            touchActive_ = false;
        }
        if (was) injectMouseButton(monitorId, 1, false, normX, normY);
    }
}

void MutterDisplayManager::injectKeyVk(uint16_t winVk, bool isDown) {
    int evKey = mapWindowsVkToEvdev(winVk);
    if (evKey < 0) return;
    {
        std::lock_guard<std::mutex> ilk(inputMu_);
        auto it = std::find(heldKeycodes_.begin(), heldKeycodes_.end(), evKey);
        if (isDown && it == heldKeycodes_.end()) heldKeycodes_.push_back(evKey);
        else if (!isDown && it != heldKeycodes_.end()) heldKeycodes_.erase(it);
    }
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(evKey), isDown ? TRUE : FALSE));
}

void MutterDisplayManager::injectUnicodeUnit(uint16_t utf16Unit) {
    if (utf16Unit == 0) return;
    uint32_t keysym = (utf16Unit >= 0x20 && utf16Unit <= 0xFF) ? utf16Unit : (0x01000000U | utf16Unit);
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    callRdVoid(conn, rdPath, "NotifyKeyboardKeysym", g_variant_new("(ub)", keysym, TRUE));
    callRdVoid(conn, rdPath, "NotifyKeyboardKeysym", g_variant_new("(ub)", keysym, FALSE));
}

void MutterDisplayManager::executeDeckAction(uint8_t actionId) {
    auto tap = [this](int mod1, int mod2, int key) {
        GDBusConnection* conn = nullptr;
        std::string rdPath;
        {
            std::lock_guard<std::mutex> lk(mu_);
            conn = static_cast<GDBusConnection*>(dbusConn_);
            rdPath = rdSessionPath_;
        }
        if (mod1 > 0) callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(mod1), TRUE));
        if (mod2 > 0) callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(mod2), TRUE));
        callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(key), TRUE));
        callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(key), FALSE));
        if (mod2 > 0) callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(mod2), FALSE));
        if (mod1 > 0) callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(mod1), FALSE));
    };
    switch (actionId) {
        case ProtoV2::ACT_ESC:          tap(0, 0, KEY_ESC); break;
        case ProtoV2::ACT_TAB:          tap(0, 0, KEY_TAB); break;
        case ProtoV2::ACT_COPY:         tap(KEY_LEFTCTRL, 0, KEY_C); break;
        case ProtoV2::ACT_PASTE:        tap(KEY_LEFTCTRL, 0, KEY_V); break;
        case ProtoV2::ACT_CUT:          tap(KEY_LEFTCTRL, 0, KEY_X); break;
        case ProtoV2::ACT_UNDO:         tap(KEY_LEFTCTRL, 0, KEY_Z); break;
        case ProtoV2::ACT_REDO:         tap(KEY_LEFTCTRL, KEY_LEFTSHIFT, KEY_Z); break;
        case ProtoV2::ACT_SELECT_ALL:   tap(KEY_LEFTCTRL, 0, KEY_A); break;
        case ProtoV2::ACT_ALT_TAB_STEP: tap(KEY_LEFTALT, 0, KEY_TAB); break;
        case ProtoV2::ACT_SNIP:         tap(0, 0, KEY_SYSRQ); break;
        case ProtoV2::ACT_TASK_VIEW:    tap(0, 0, KEY_LEFTMETA); break;
        case ProtoV2::ACT_ENTER:        tap(0, 0, KEY_ENTER); break;
        case ProtoV2::ACT_BACKSPACE:    tap(0, 0, KEY_BACKSPACE); break;
        default: break;
    }
}

void MutterDisplayManager::releaseAllInputs() {
    bool l = false, r = false, m = false;
    std::vector<int> keys;
    {
        std::lock_guard<std::mutex> ilk(inputMu_);
        l = leftDown_; r = rightDown_; m = middleDown_;
        leftDown_ = rightDown_ = middleDown_ = touchActive_ = false;
        keys.swap(heldKeycodes_);
    }
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn || rdPath.empty()) return;
    if (l) callRdVoid(conn, rdPath, "NotifyPointerButton", g_variant_new("(ib)", BTN_LEFT, FALSE));
    if (r) callRdVoid(conn, rdPath, "NotifyPointerButton", g_variant_new("(ib)", BTN_RIGHT, FALSE));
    if (m) callRdVoid(conn, rdPath, "NotifyPointerButton", g_variant_new("(ib)", BTN_MIDDLE, FALSE));
    for (int k : keys) {
        callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(k), FALSE));
    }
}

} // namespace d2x
