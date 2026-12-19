#include "mutter_backend.hpp"
#include "vk_keymap.hpp"
#include "pw_stream_helper.hpp"
#include <gio/gio.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <set>
#include <thread>

namespace d2x {

namespace {
GMainLoop* gMainLoop = nullptr;
std::mutex gNodeMu;
std::condition_variable gNodeCv;
std::unordered_map<std::string, uint32_t> gStreamNodes;
bool gSignalsSubscribed = false;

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

void onRemoteDesktopClosed(
    GDBusConnection*, const gchar*, const gchar*,
    const gchar*, const gchar*, GVariant*, gpointer
) {
    MutterDisplayManager::shared().handleSessionClosed();
}

struct DcMonitorState {
    std::string connector;
    std::string currentModeId;
    int width = 1920;
    int height = 1080;
    int hz = 60;
    std::vector<double> supportedScales = {1.0};
    int logicalX = 0;
    int logicalY = 0;
    double scale = 1.0;
    bool isPrimary = false;
};

bool fetchDisplayConfigState(GDBusConnection* conn, uint32_t* outSerial, std::vector<DcMonitorState>& outMons) {
    outMons.clear();
    if (!conn) return false;
    GError* err = nullptr;
    GVariant* res = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.DisplayConfig", "/org/gnome/Mutter/DisplayConfig",
        "org.gnome.Mutter.DisplayConfig", "GetCurrentState",
        nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 2500, nullptr, &err
    );
    if (!res) {
        if (err) g_error_free(err);
        return false;
    }

    uint32_t serial = 0;
    g_variant_get_child(res, 0, "u", &serial);
    if (outSerial) *outSerial = serial;

    GVariant* monitorsVar = g_variant_get_child_value(res, 1);
    GVariant* logicalVar = g_variant_get_child_value(res, 2);

    std::unordered_map<std::string, std::tuple<int, int, double, bool>> logicalMap;
    GVariantIter lIter;
    g_variant_iter_init(&lIter, logicalVar);
    GVariant* lChild = nullptr;
    while ((lChild = g_variant_iter_next_value(&lIter)) != nullptr) {
        int32_t lx = 0, ly = 0;
        double scale = 1.0;
        gboolean primary = FALSE;
        g_variant_get_child(lChild, 0, "i", &lx);
        g_variant_get_child(lChild, 1, "i", &ly);
        g_variant_get_child(lChild, 2, "d", &scale);
        g_variant_get_child(lChild, 4, "b", &primary);
        GVariant* monList = g_variant_get_child_value(lChild, 5);
        if (monList) {
            GVariantIter mRefIter;
            g_variant_iter_init(&mRefIter, monList);
            GVariant* mRef = nullptr;
            while ((mRef = g_variant_iter_next_value(&mRefIter)) != nullptr) {
                const gchar* connName = nullptr;
                g_variant_get_child(mRef, 0, "&s", &connName);
                if (connName) {
                    logicalMap[connName] = {lx, ly, scale > 0.1 ? scale : 1.0, primary != FALSE};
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
            DcMonitorState st;
            st.connector = connName;
            if (auto it = logicalMap.find(st.connector); it != logicalMap.end()) {
                std::tie(st.logicalX, st.logicalY, st.scale, st.isPrimary) = it->second;
            }
            GVariantIter modeIter;
            g_variant_iter_init(&modeIter, modes);
            GVariant* modeItem = nullptr;
            bool gotCurrent = false;
            while ((modeItem = g_variant_iter_next_value(&modeIter)) != nullptr) {
                const gchar* modeId = nullptr;
                int32_t mw = 0, mh = 0;
                double mhz = 60.0;
                g_variant_get_child(modeItem, 0, "&s", &modeId);
                g_variant_get_child(modeItem, 1, "i", &mw);
                g_variant_get_child(modeItem, 2, "i", &mh);
                g_variant_get_child(modeItem, 3, "d", &mhz);
                GVariant* scalesVar = g_variant_get_child_value(modeItem, 5);
                GVariant* props = g_variant_get_child_value(modeItem, 6);
                gboolean isCur = FALSE;
                if (props) {
                    g_variant_lookup(props, "is-current", "b", &isCur);
                    g_variant_unref(props);
                }
                if (isCur || !gotCurrent) {
                    st.currentModeId = modeId ? modeId : "";
                    st.width = mw > 0 ? mw : 1920;
                    st.height = mh > 0 ? mh : 1080;
                    st.hz = mhz > 1.0 ? static_cast<int>(std::round(mhz)) : 60;
                    if (scalesVar) {
                        st.supportedScales.clear();
                        GVariantIter sIter;
                        g_variant_iter_init(&sIter, scalesVar);
                        double sv = 1.0;
                        while (g_variant_iter_next(&sIter, "d", &sv)) {
                            st.supportedScales.push_back(sv);
                        }
                        if (st.supportedScales.empty()) st.supportedScales.push_back(1.0);
                    }
                    if (isCur) gotCurrent = true;
                }
                if (scalesVar) g_variant_unref(scalesVar);
                g_variant_unref(modeItem);
            }
            outMons.push_back(std::move(st));
        }
        g_variant_unref(spec);
        g_variant_unref(modes);
        g_variant_unref(mChild);
    }

    g_variant_unref(monitorsVar);
    g_variant_unref(logicalVar);
    g_variant_unref(res);
    return true;
}

double pickBestSupportedScale(int dpiPercent, const std::vector<double>& supported) {
    double want = std::clamp(dpiPercent, 100, 300) / 100.0;
    double best = 1.0;
    double bestDiff = 999.0;
    for (double s : supported) {
        double d = std::abs(s - want);
        if (d < bestDiff) {
            bestDiff = d;
            best = s;
        }
    }
    return best;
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

void MutterDisplayManager::handleSessionClosed() {
    invalidateInputCache();
    std::lock_guard<std::mutex> lk(mu_);
    if (!initialized_.load()) return;
    HostLogger::shared().warn("[mutter] Mutter RemoteDesktop session closed; resetting state for auto-reinit");
    virtualSlots_.clear();
    physStreams_.clear();
    rdSessionPath_.clear();
    scSessionPath_.clear();
    rdSessionId_.clear();
    arOnlyMode_ = false;
    initialized_.store(false);
}

bool MutterDisplayManager::init() {
    std::lock_guard<std::mutex> lk(mu_);
    return initLocked();
}

bool MutterDisplayManager::initLocked() {
    if (initialized_.load()) return true;
    ensureEnvVars();

    GError* err = nullptr;
    GDBusConnection* conn = dbusConn_ ? static_cast<GDBusConnection*>(dbusConn_)
                                      : g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (!conn) {
        HostLogger::shared().err(std::string("[mutter] Failed to connect session D-Bus: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        return false;
    }

    if (!gMainLoop) {
        gMainLoop = g_main_loop_new(nullptr, FALSE);
        std::thread([]() { g_main_loop_run(gMainLoop); }).detach();
    }

    if (!gSignalsSubscribed) {
        g_dbus_connection_signal_subscribe(
            conn, nullptr, "org.gnome.Mutter.ScreenCast.Stream", "PipeWireStreamAdded",
            nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, &onPipeWireStreamAdded, nullptr, nullptr
        );
        g_dbus_connection_signal_subscribe(
            conn, nullptr, "org.gnome.Mutter.RemoteDesktop.Session", "Closed",
            nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, &onRemoteDesktopClosed, nullptr, nullptr
        );
        gSignalsSubscribed = true;
    }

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
    if (!virtualSlots_.empty()) {
        applyMutterLayoutLocked(true);
    }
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

std::vector<std::string> MutterDisplayManager::listMetaConnectorsLocked() {
    std::vector<std::string> out;
    if (!dbusConn_) return out;
    std::vector<DcMonitorState> dcMons;
    if (!fetchDisplayConfigState(static_cast<GDBusConnection*>(dbusConn_), nullptr, dcMons)) return out;
    for (const auto& m : dcMons) {
        if (m.connector.rfind("Meta-", 0) == 0) out.push_back(m.connector);
    }
    return out;
}

bool MutterDisplayManager::applyMutterLayoutLocked(bool forcePhysicalPrimary) {
    if (!dbusConn_) return false;
    auto* conn = static_cast<GDBusConnection*>(dbusConn_);

    uint32_t serial = 0;
    std::vector<DcMonitorState> dcMons;
    if (!fetchDisplayConfigState(conn, &serial, dcMons) || dcMons.empty()) return false;

    std::unordered_map<std::string, DcMonitorState> byConn;
    std::vector<std::string> physConns;
    for (const auto& m : dcMons) {
        byConn[m.connector] = m;
        if (m.connector.rfind("Meta-", 0) != 0) physConns.push_back(m.connector);
    }

    // Reconcile any unbound virtual slot to an unclaimed Meta-* connector
    std::set<std::string> claimed;
    for (const auto& s : virtualSlots_) {
        if (!s.metaConnector.empty() && byConn.count(s.metaConnector)) claimed.insert(s.metaConnector);
    }
    for (auto& s : virtualSlots_) {
        if (s.metaConnector.empty() || !byConn.count(s.metaConnector)) {
            for (const auto& m : dcMons) {
                if (m.connector.rfind("Meta-", 0) == 0 && !claimed.count(m.connector)) {
                    s.metaConnector = m.connector;
                    claimed.insert(m.connector);
                    break;
                }
            }
        }
    }

    bool useVirtualPrimary = (!forcePhysicalPrimary && arOnlyMode_ && !virtualSlots_.empty() &&
                              !virtualSlots_.front().metaConnector.empty() &&
                              byConn.count(virtualSlots_.front().metaConnector));

    struct PlannedMon {
        std::string conn;
        std::string modeId;
        int x = 0;
        int y = 0;
        int width = 1920;
        double scale = 1.0;
        bool primary = false;
    };
    std::vector<PlannedMon> plan;
    int curX = 0;

    if (useVirtualPrimary) {
        // Place virtual displays first (vdisplay_1 at 0,0 as primary), then physical displays to the right
        for (size_t i = 0; i < virtualSlots_.size(); ++i) {
            auto& s = virtualSlots_[i];
            auto it = byConn.find(s.metaConnector);
            if (it == byConn.end() || it->second.currentModeId.empty()) continue;
            double sc = pickBestSupportedScale(s.dpiPercent, it->second.supportedScales);
            s.dpiPercent = static_cast<int>(std::round(sc * 100.0));
            s.x = curX;
            s.y = 0;
            plan.push_back(PlannedMon{s.metaConnector, it->second.currentModeId, curX, 0, it->second.width, sc, (i == 0)});
            curX += it->second.width; // layout-mode=2 uses physical pixel adjacency
        }
        for (const auto& pc : physConns) {
            const auto& pm = byConn[pc];
            if (pm.currentModeId.empty()) continue;
            plan.push_back(PlannedMon{pc, pm.currentModeId, curX, 0, pm.width, pm.scale, false});
            curX += pm.width;
        }
    } else {
        // Place physical displays first (first physical at 0,0 as primary), then virtual displays to the right
        for (size_t i = 0; i < physConns.size(); ++i) {
            const auto& pm = byConn[physConns[i]];
            if (pm.currentModeId.empty()) continue;
            plan.push_back(PlannedMon{pm.connector, pm.currentModeId, curX, 0, pm.width, pm.scale, (i == 0)});
            curX += pm.width;
        }
        for (size_t i = 0; i < virtualSlots_.size(); ++i) {
            auto& s = virtualSlots_[i];
            auto it = byConn.find(s.metaConnector);
            if (it == byConn.end() || it->second.currentModeId.empty()) continue;
            double sc = pickBestSupportedScale(s.dpiPercent, it->second.supportedScales);
            s.dpiPercent = static_cast<int>(std::round(sc * 100.0));
            s.x = curX;
            s.y = 0;
            bool prim = physConns.empty() && (i == 0);
            plan.push_back(PlannedMon{s.metaConnector, it->second.currentModeId, curX, 0, it->second.width, sc, prim});
            curX += it->second.width;
        }
    }

    // Include any leftover Meta-* connectors still transitioning out so Mutter never rejects or crashes
    for (const auto& m : dcMons) {
        bool included = false;
        for (const auto& p : plan) if (p.conn == m.connector) { included = true; break; }
        if (!included && !m.currentModeId.empty()) {
            plan.push_back(PlannedMon{m.connector, m.currentModeId, curX, 0, m.width, m.scale, false});
            curX += m.width;
        }
    }

    if (plan.empty()) return false;

    {
        std::string dbg = "[mutter] ApplyMonitorsConfig serial=" + std::to_string(serial) + " known=";
        for (const auto& m : dcMons) dbg += m.connector + (m.currentModeId.empty() ? "(nomode) " : " ");
        dbg += "| plan=";
        for (const auto& p : plan) {
            dbg += p.conn + "@" + std::to_string(p.x) + "x" + std::to_string(p.scale).substr(0, 4) + (p.primary ? "*" : "") + " ";
        }
        HostLogger::shared().info(dbg);
    }

    GVariantBuilder lmBuilder;
    g_variant_builder_init(&lmBuilder, G_VARIANT_TYPE("a(iiduba(ssa{sv}))"));
    for (const auto& p : plan) {
        GVariantBuilder monArr;
        g_variant_builder_init(&monArr, G_VARIANT_TYPE("a(ssa{sv})"));
        GVariantBuilder emptyProps;
        g_variant_builder_init(&emptyProps, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&monArr, "(ssa{sv})", p.conn.c_str(), p.modeId.c_str(), &emptyProps);
        g_variant_builder_add(&lmBuilder, "(iiduba(ssa{sv}))", p.x, p.y, p.scale, 0U, p.primary ? TRUE : FALSE, &monArr);
    }

    GVariantBuilder topProps;
    g_variant_builder_init(&topProps, G_VARIANT_TYPE("a{sv}"));

    GError* err = nullptr;
    GVariant* applyRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.DisplayConfig", "/org/gnome/Mutter/DisplayConfig",
        "org.gnome.Mutter.DisplayConfig", "ApplyMonitorsConfig",
        g_variant_new("(uua(iiduba(ssa{sv}))a{sv})", serial, 1U, &lmBuilder, &topProps),
        nullptr, G_DBUS_CALL_FLAGS_NONE, 2500, nullptr, &err
    );
    if (!applyRes) {
        HostLogger::shared().warn(std::string("[mutter] ApplyMonitorsConfig warning: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        return false;
    }
    g_variant_unref(applyRes);
    waitForSerialAdvanceLocked(serial);
    invalidateInputCache();
    return true;
}

uint32_t MutterDisplayManager::currentSerialLocked() {
    uint32_t serial = 0;
    std::vector<DcMonitorState> dcMons;
    if (dbusConn_) fetchDisplayConfigState(static_cast<GDBusConnection*>(dbusConn_), &serial, dcMons);
    return serial;
}

void MutterDisplayManager::waitForSerialAdvanceLocked(uint32_t oldSerial, int timeoutMs) {
    // Mutter applies monitor configs asynchronously; never stack another change before it lands
    uint64_t deadline = monotonicUs() + static_cast<uint64_t>(timeoutMs) * 1000ULL;
    while (monotonicUs() < deadline) {
        uint32_t s = currentSerialLocked();
        if (s != 0 && s != oldSerial) break;
        usleep(25000);
    }
    usleep(120000);
}

void MutterDisplayManager::waitForConnectorGoneLocked(const std::string& conn, int timeoutMs) {
    if (conn.empty()) {
        usleep(300000);
        return;
    }
    uint64_t deadline = monotonicUs() + static_cast<uint64_t>(timeoutMs) * 1000ULL;
    while (monotonicUs() < deadline) {
        auto metas = listMetaConnectorsLocked();
        if (std::find(metas.begin(), metas.end(), conn) == metas.end()) break;
        usleep(30000);
    }
    usleep(150000);
}

void MutterDisplayManager::stopVirtualStreamLocked(const std::shared_ptr<PipeWireCaptureStream>& pw, const std::string& metaConn) {
    if (!pw) return;
    std::string path = pw->streamObjPath;
    pw->stop();
    if (dbusConn_ && !path.empty()) {
        GVariant* r = g_dbus_connection_call_sync(
            static_cast<GDBusConnection*>(dbusConn_), "org.gnome.Mutter.ScreenCast", path.c_str(),
            "org.gnome.Mutter.ScreenCast.Stream", "Stop",
            nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr
        );
        if (r) g_variant_unref(r);
    }
    waitForConnectorGoneLocked(metaConn);
    invalidateInputCache();
}

void MutterDisplayManager::invalidateInputCache() {
    std::lock_guard<std::mutex> ilk(inputMu_);
    inputCache_.clear();
}

std::vector<LinuxMonitorInfo> MutterDisplayManager::enumerateMonitors() {
    std::lock_guard<std::mutex> lk(mu_);
    if (!initialized_.load() && !initLocked()) return {};
    auto* conn = static_cast<GDBusConnection*>(dbusConn_);

    std::vector<DcMonitorState> dcMons;
    fetchDisplayConfigState(conn, nullptr, dcMons);

    std::unordered_map<std::string, DcMonitorState> metaByConn;
    std::vector<LinuxMonitorInfo> result;
    int physIdx = 0;

    for (const auto& m : dcMons) {
        if (m.connector.rfind("Meta-", 0) == 0) {
            metaByConn[m.connector] = m;
            continue;
        }
        LinuxMonitorInfo info;
        info.id = "display_" + std::to_string(physIdx);
        info.connector = m.connector;
        info.name = "Ubuntu Display " + std::to_string(physIdx + 1) + " (" + m.connector + ")";
        info.device = m.connector;
        if (auto sit = physStreams_.find(m.connector); sit != physStreams_.end() && sit->second) {
            info.streamPath = sit->second->streamObjPath;
        }
        info.x = m.logicalX;
        info.y = m.logicalY;
        info.width = m.width;
        info.height = m.height;
        info.pixelWidth = m.width;
        info.pixelHeight = m.height;
        info.refreshHz = m.hz;
        info.dpiPercent = std::max(100, static_cast<int>(std::round(m.scale * 100.0)));
        info.isPrimary = m.isPrimary && !arOnlyMode_;
        info.isVirtual = false;
        result.push_back(std::move(info));
        ++physIdx;
    }

    int fallbackX = result.empty() ? 0 : (result.back().x + result.back().width);
    for (size_t vi = 0; vi < virtualSlots_.size(); ++vi) {
        const auto& slot = virtualSlots_[vi];
        LinuxMonitorInfo vinfo;
        vinfo.id = slot.id;
        vinfo.connector = slot.metaConnector.empty() ? slot.id : slot.metaConnector;
        vinfo.name = slot.name;
        vinfo.device = slot.metaConnector.empty() ? ("MutterVirtual-" + std::to_string(slot.slotIndex)) : slot.metaConnector;
        vinfo.streamPath = slot.stream ? slot.stream->streamObjPath : "";

        if (!slot.metaConnector.empty() && metaByConn.count(slot.metaConnector)) {
            const auto& mm = metaByConn[slot.metaConnector];
            vinfo.x = mm.logicalX;
            vinfo.y = mm.logicalY;
            vinfo.width = mm.width;
            vinfo.height = mm.height;
            vinfo.pixelWidth = mm.width;
            vinfo.pixelHeight = mm.height;
            vinfo.refreshHz = slot.hz;
            vinfo.dpiPercent = std::max(100, static_cast<int>(std::round(mm.scale * 100.0)));
            vinfo.isPrimary = mm.isPrimary || (arOnlyMode_ && vi == 0);
        } else {
            vinfo.x = arOnlyMode_ ? (vi == 0 ? 0 : fallbackX) : fallbackX;
            vinfo.y = 0;
            vinfo.width = slot.width;
            vinfo.height = slot.height;
            vinfo.pixelWidth = slot.width;
            vinfo.pixelHeight = slot.height;
            vinfo.refreshHz = slot.hz;
            vinfo.dpiPercent = slot.dpiPercent;
            vinfo.isPrimary = (arOnlyMode_ && vi == 0) || (result.empty() && vi == 0);
        }
        vinfo.isVirtual = true;
        fallbackX = vinfo.x + vinfo.width;
        result.push_back(std::move(vinfo));
    }

    return result;
}

std::optional<LinuxMonitorInfo> MutterDisplayManager::resolveDisplay(const std::string& id) {
    auto mons = enumerateMonitors();
    for (const auto& m : mons) {
        if (m.id == id || m.device == id || m.connector == id) return m;
    }
    // Fallback if client requested an older vdisplay_XXX while virtual displays exist
    if (id.rfind("vdisplay_", 0) == 0) {
        for (const auto& m : mons) {
            if (m.isVirtual) return m;
        }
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
    if (!initialized_.load() && !initLocked()) return nullptr;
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
    g_variant_builder_add(&opts, "{sv}", "cursor-mode", g_variant_new_uint32(1));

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
    pw->reqWidth = mon.pixelWidth;
    pw->reqHeight = mon.pixelHeight;
    pw->reqHz = mon.refreshHz;
    pw->isVirtual = false;

    if (!pw->start()) return nullptr;
    {
        std::unique_lock<std::mutex> flk(pw->frameMu);
        pw->frameCv.wait_for(flk, std::chrono::milliseconds(600), [&]() { return !pw->latestFrame.pixels.empty(); });
    }
    physStreams_[mon.connector] = pw;
    HostLogger::shared().info("[mutter] Started PipeWire capture for " + mon.connector + " node=" + std::to_string(nodeId) + " stream=" + stPath);
    return pw;
}

std::shared_ptr<PipeWireCaptureStream> MutterDisplayManager::createVirtualStreamLocked(
    const std::string& name, int width, int height, int hz, std::string* outMetaConn
) {
    if (!initialized_.load() && !initLocked()) return nullptr;
    if (!dbusConn_ || scSessionPath_.empty()) return nullptr;
    auto* conn = static_cast<GDBusConnection*>(dbusConn_);

    auto beforeMeta = listMetaConnectorsLocked();
    std::set<std::string> beforeSet(beforeMeta.begin(), beforeMeta.end());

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
    pw->reqWidth = width;
    pw->reqHeight = height;
    pw->reqHz = hz;
    pw->isVirtual = true;

    if (!pw->start()) return nullptr;
    {
        std::unique_lock<std::mutex> flk(pw->frameMu);
        pw->frameCv.wait_for(flk, std::chrono::milliseconds(800), [&]() { return !pw->latestFrame.pixels.empty(); });
    }

    // Detect newly materialized Meta-* connector
    std::string detectedMeta;
    for (int retry = 0; retry < 10 && detectedMeta.empty(); ++retry) {
        auto afterMeta = listMetaConnectorsLocked();
        for (const auto& mc : afterMeta) {
            if (!beforeSet.count(mc)) {
                detectedMeta = mc;
                break;
            }
        }
        if (detectedMeta.empty()) usleep(30000);
    }
    if (outMetaConn) *outMetaConn = detectedMeta;

    HostLogger::shared().info("[vdd] Created Mutter virtual display " + name + " (" +
                              std::to_string(width) + "x" + std::to_string(height) + "@" +
                              std::to_string(hz) + "Hz, conn=" + detectedMeta + ", stream=" + stPath + ")");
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
    std::lock_guard<std::mutex> lk(mu_);
    if (!initialized_.load() && !initLocked()) return {"", "vdd_unavailable"};
    if (virtualSlots_.size() >= 4) return {"", "max_virtual_monitors_reached"};

    int w = std::clamp((width > 0 ? width : 1920) & ~1, 640, 4096);
    int h = std::clamp((height > 0 ? height : 1080) & ~1, 480, 2560);
    int rate = std::clamp(hz > 0 ? hz : 60, 15, 120);

    int slotIdx = 1;
    while (slotIdx <= 4) {
        bool used = false;
        for (const auto& s : virtualSlots_) if (s.slotIndex == slotIdx) { used = true; break; }
        if (!used) break;
        ++slotIdx;
    }
    std::string id = "vdisplay_" + std::to_string(slotIdx);
    std::string name = "Desk2XR Virtual " + std::to_string(slotIdx);

    std::string metaConn;
    auto pw = createVirtualStreamLocked(name, w, h, rate, &metaConn);
    if (!pw) return {"", "virtual_display_create_failed"};

    VirtualDisplaySlot slot;
    slot.id = id;
    slot.name = name;
    slot.metaConnector = metaConn;
    slot.slotIndex = slotIdx;
    slot.width = w;
    slot.height = h;
    slot.hz = rate;
    slot.dpiPercent = (w >= 2560 && h >= 1440) ? 200 : 100;
    slot.stream = pw;
    virtualSlots_.push_back(std::move(slot));

    applyMutterLayoutLocked(false);
    return {id, ""};
}

bool MutterDisplayManager::removeVirtualMonitor(const std::string& id) {
    std::lock_guard<std::mutex> lk(mu_);
    if (virtualSlots_.empty()) return false;
    size_t idx = virtualSlots_.size() - 1;
    if (!id.empty()) {
        bool found = false;
        for (size_t i = 0; i < virtualSlots_.size(); ++i) {
            if (virtualSlots_[i].id == id || virtualSlots_[i].metaConnector == id) {
                idx = i;
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    auto removedStream = virtualSlots_[idx].stream;
    std::string removedMeta = virtualSlots_[idx].metaConnector;
    bool wasPrimary = arOnlyMode_ && idx == 0;
    virtualSlots_.erase(virtualSlots_.begin() + static_cast<ptrdiff_t>(idx));

    // 1) If it was the primary, hand primary over first while the monitor is still part of the config
    if (wasPrimary) {
        applyMutterLayoutLocked(virtualSlots_.empty());
    }
    // 2) Tear down and wait until Mutter has really dropped the connector
    stopVirtualStreamLocked(removedStream, removedMeta);
    // 3) Re-assert our layout on the settled topology
    applyMutterLayoutLocked(virtualSlots_.empty());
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
    std::lock_guard<std::mutex> lk(mu_);
    VirtualDisplaySlot* slot = nullptr;
    for (auto& s : virtualSlots_) {
        if (s.id == id || s.metaConnector == id) { slot = &s; break; }
    }
    if (!slot) return false;
    int rate = hz > 0 ? std::clamp(hz, 15, 120) : slot->hz;
    // Refresh-rate-only changes are metadata for a virtual monitor; never churn the stream for them
    if (slot->width == w && slot->height == h) {
        slot->hz = rate;
        return true;
    }

    // Preferred path: renegotiate the live PipeWire stream so Mutter resizes the same Meta-N in place
    if (slot->stream && slot->stream->renegotiate(w, h, rate)) {
        uint64_t deadline = monotonicUs() + 1500000ULL;
        bool resized = false;
        while (monotonicUs() < deadline && !resized) {
            std::vector<DcMonitorState> dcMons;
            fetchDisplayConfigState(static_cast<GDBusConnection*>(dbusConn_), nullptr, dcMons);
            for (const auto& m : dcMons) {
                if (m.connector == slot->metaConnector && m.width == w && m.height == h) { resized = true; break; }
            }
            if (!resized) usleep(40000);
        }
        if (resized) {
            slot->width = w;
            slot->height = h;
            slot->hz = rate;
            invalidateInputCache();
            usleep(120000);
            applyMutterLayoutLocked(false);
            HostLogger::shared().info("[vdd] Resized " + slot->id + " in place to " + std::to_string(w) + "x" + std::to_string(h));
            return true;
        }
        HostLogger::shared().warn("[vdd] In-place resize not honored; falling back to stream replacement");
    }

    // Fallback: create replacement, settle layout, then retire the old monitor (strictly serialized)
    std::string newMeta;
    auto newPw = createVirtualStreamLocked(slot->name, w, h, rate, &newMeta);
    if (!newPw) return false;
    auto oldStream = slot->stream;
    std::string oldMeta = slot->metaConnector;
    if (oldStream) {
        std::lock_guard<std::mutex> flk(oldStream->frameMu);
        newPw->subscribers = oldStream->subscribers;
        newPw->nextSubId = oldStream->nextSubId;
    }
    slot->stream = newPw;
    slot->metaConnector = newMeta;
    slot->width = w;
    slot->height = h;
    slot->hz = rate;
    applyMutterLayoutLocked(false);
    stopVirtualStreamLocked(oldStream, oldMeta);
    applyMutterLayoutLocked(false);
    return true;
}

bool MutterDisplayManager::setDpi(const std::string& id, int dpi) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!initialized_.load() && !initLocked()) return false;
    auto* conn = static_cast<GDBusConnection*>(dbusConn_);

    // Allow DPI change on virtual monitors
    for (auto& slot : virtualSlots_) {
        if (slot.id == id || slot.metaConnector == id) {
            slot.dpiPercent = std::clamp(dpi, 100, 300);
            applyMutterLayoutLocked(false);
            return true;
        }
    }

    // Also allow DPI change on physical primary monitor (display_0 / Virtual-1)!
    uint32_t serial = 0;
    std::vector<DcMonitorState> dcMons;
    if (!fetchDisplayConfigState(conn, &serial, dcMons)) return false;

    int physIdx = 0;
    std::string targetConn;
    for (const auto& m : dcMons) {
        if (m.connector.rfind("Meta-", 0) == 0) continue;
        std::string pid = "display_" + std::to_string(physIdx++);
        if (pid == id || m.connector == id) {
            targetConn = m.connector;
            break;
        }
    }
    if (targetConn.empty()) return false;

    GVariantBuilder lmBuilder;
    g_variant_builder_init(&lmBuilder, G_VARIANT_TYPE("a(iiduba(ssa{sv}))"));
    int curX = 0;
    for (const auto& m : dcMons) {
        if (m.currentModeId.empty()) continue;
        double sc = (m.connector == targetConn) ? pickBestSupportedScale(dpi, m.supportedScales) : m.scale;
        GVariantBuilder monArr;
        g_variant_builder_init(&monArr, G_VARIANT_TYPE("a(ssa{sv})"));
        GVariantBuilder emptyProps;
        g_variant_builder_init(&emptyProps, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&monArr, "(ssa{sv})", m.connector.c_str(), m.currentModeId.c_str(), &emptyProps);
        g_variant_builder_add(&lmBuilder, "(iiduba(ssa{sv}))", curX, 0, sc, 0U, m.isPrimary ? TRUE : FALSE, &monArr);
        curX += m.width;
    }
    GVariantBuilder topProps;
    g_variant_builder_init(&topProps, G_VARIANT_TYPE("a{sv}"));
    GVariant* res = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.DisplayConfig", "/org/gnome/Mutter/DisplayConfig",
        "org.gnome.Mutter.DisplayConfig", "ApplyMonitorsConfig",
        g_variant_new("(uua(iiduba(ssa{sv}))a{sv})", serial, 1U, &lmBuilder, &topProps),
        nullptr, G_DBUS_CALL_FLAGS_NONE, 2500, nullptr, nullptr
    );
    if (!res) return false;
    g_variant_unref(res);
    waitForSerialAdvanceLocked(serial);
    invalidateInputCache();
    return true;
}

MutterDisplayManager::AdaptResult MutterDisplayManager::adaptAspect(const std::string& id, int ratioMilli, int areaKpix) {
    int curW = 0, curH = 0, hz = 60;
    std::string resolvedId;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (const auto& slot : virtualSlots_) {
            if (slot.id == id || slot.metaConnector == id) {
                resolvedId = slot.id;
                curW = slot.width;
                curH = slot.height;
                hz = slot.hz;
                break;
            }
        }
        if (resolvedId.empty()) return {};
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
    bool ok = updateVirtualResolution(resolvedId, targetW, targetH, hz);
    return {ok, targetW, targetH, hz, ok};
}

bool MutterDisplayManager::setLayout(const std::vector<LayoutEntry>& entries) {
    std::lock_guard<std::mutex> lk(mu_);
    if (entries.empty()) return false;
    // Sort virtualSlots_ left-to-right according to requested X order and re-apply adjacent Mutter layout
    std::unordered_map<std::string, int> reqX;
    for (const auto& e : entries) reqX[e.id] = e.x;
    std::stable_sort(virtualSlots_.begin(), virtualSlots_.end(), [&](const VirtualDisplaySlot& a, const VirtualDisplaySlot& b) {
        int ax = reqX.count(a.id) ? reqX[a.id] : a.x;
        int bx = reqX.count(b.id) ? reqX[b.id] : b.x;
        return ax < bx;
    });
    applyMutterLayoutLocked(false);
    return true;
}

std::pair<bool, std::string> MutterDisplayManager::setBlackout(bool enabled) {
    std::lock_guard<std::mutex> lk(mu_);
    blackoutEnabled_ = enabled;
    return {true, ""};
}

std::pair<bool, std::string> MutterDisplayManager::setArOnlyMode(bool arOnly, int virtualCount, int width, int height, int hz, int dpi) {
    if (arOnly) {
        if (!isVddAvailable() && !init()) return {false, "vdd_unavailable"};
        int reqW = width > 0 ? width : 1920;
        int reqH = height > 0 ? height : 1080;
        int reqHz = hz > 0 ? hz : 60;
        int want = std::clamp(virtualCount > 0 ? virtualCount : 1, 1, 4);
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!arOnlyMode_) virtualCountBeforeAr_ = static_cast<int>(virtualSlots_.size());
        }
        setVirtualCount(want, reqW, reqH, reqHz);

        std::vector<std::string> vids;
        {
            std::lock_guard<std::mutex> lk(mu_);
            for (auto& s : virtualSlots_) {
                if (dpi > 0) s.dpiPercent = std::clamp(dpi, 100, 300);
                vids.push_back(s.id);
            }
            arOnlyMode_ = true;
            applyMutterLayoutLocked(false);
        }
        // If first slot resolution differs from requested AR-Only dimensions, update it cleanly
        if (width > 0 && height > 0 && !vids.empty()) {
            updateVirtualResolution(vids.front(), reqW, reqH, reqHz);
        }
        HostLogger::shared().info("[display] Entered AR-Only mode (virtual_count=" + std::to_string(vids.size()) + ")");
        return {true, ""};
    } else {
        int prevCount = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            prevCount = virtualCountBeforeAr_;
            arOnlyMode_ = false;
            // Restore physical display as primary BEFORE stopping any virtual display streams!
            applyMutterLayoutLocked(true);
        }
        if (prevCount == 0) {
            setVirtualCount(0, 1920, 1080, 60);
        }
        HostLogger::shared().info("[display] Exited AR-Only mode");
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
    InputTargetCache tgt;
    uint64_t now = monotonicUs();
    {
        std::lock_guard<std::mutex> ilk(inputMu_);
        auto it = inputCache_.find(monitorId);
        if (it != inputCache_.end() && now - it->second.tsUs < 1500000ULL) tgt = it->second;
    }
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    if (tgt.streamPath.empty()) {
        auto monOpt = resolveDisplay(monitorId);
        if (!monOpt) return;
        std::lock_guard<std::mutex> lk(mu_);
        auto pw = ensureMonitorStreamLocked(*monOpt);
        tgt.streamPath = pw ? pw->streamObjPath : monOpt->streamPath;
        tgt.width = monOpt->pixelWidth;
        tgt.height = monOpt->pixelHeight;
        tgt.tsUs = now;
        if (tgt.streamPath.empty()) return;
        std::lock_guard<std::mutex> ilk(inputMu_);
        inputCache_[monitorId] = tgt;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn) return;
    double nx = std::clamp(static_cast<double>(normX), 0.0, 1.0);
    double ny = std::clamp(static_cast<double>(normY), 0.0, 1.0);
    double x = nx * std::max(1, tgt.width - 1);
    double y = ny * std::max(1, tgt.height - 1);
    callRdVoid(conn, rdPath, "NotifyPointerMotionAbsolute", g_variant_new("(sdd)", tgt.streamPath.c_str(), x, y));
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
