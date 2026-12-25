#include "mutter_backend.hpp"
#include "clipboard_sync.hpp"
#include "vk_keymap.hpp"
#include "pw_stream_helper.hpp"
#include "watchdog.hpp"
#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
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

void onScreenCastStreamClosed(
    GDBusConnection*, const gchar*, const gchar* objectPath,
    const gchar*, const gchar*, GVariant*, gpointer
) {
    MutterDisplayManager::shared().handleScreenCastStreamClosed(objectPath ? objectPath : "");
}

struct PointerAsyncCtx {
    std::string monitorId;
    std::string streamPath;
    double scale = 1.0;
    bool usedLogical = false;
};

void onPointerMotionDone(GObject* source, GAsyncResult* res, gpointer userData) {
    auto* ctx = static_cast<PointerAsyncCtx*>(userData);
    GError* err = nullptr;
    GVariant* r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &err);
    if (r) {
        g_variant_unref(r);
    } else if (err) {
        MutterDisplayManager::shared().handlePointerMotionAsyncError(
            ctx->monitorId, ctx->streamPath, ctx->scale, ctx->usedLogical,
            err->message ? err->message : ""
        );
        g_error_free(err);
    }
    delete ctx;
}

void onSelectionOwnerChanged(
    GDBusConnection*, const gchar*, const gchar*,
    const gchar*, const gchar*, GVariant* parameters, gpointer
) {
    bool isOwner = false;
    std::vector<std::string> mimes;
    if (parameters && g_variant_n_children(parameters) >= 1) {
        GVariant* dict = g_variant_get_child_value(parameters, 0);
        if (dict) {
            GVariant* ownVar = g_variant_lookup_value(dict, "session-is-owner", G_VARIANT_TYPE_BOOLEAN);
            if (ownVar) {
                isOwner = (g_variant_get_boolean(ownVar) != FALSE);
                g_variant_unref(ownVar);
            }
            GVariant* mv = g_variant_lookup_value(dict, "mime-types", nullptr);
            if (mv) {
                GVariant* arr = nullptr;
                if (g_variant_is_of_type(mv, G_VARIANT_TYPE("(as)"))) {
                    arr = g_variant_get_child_value(mv, 0);
                } else if (g_variant_is_of_type(mv, G_VARIANT_TYPE("as"))) {
                    arr = g_variant_ref(mv);
                }
                if (arr) {
                    GVariantIter iter;
                    const gchar* s = nullptr;
                    g_variant_iter_init(&iter, arr);
                    while (g_variant_iter_next(&iter, "&s", &s)) {
                        if (s && *s) mimes.emplace_back(s);
                    }
                    g_variant_unref(arr);
                }
                g_variant_unref(mv);
            }
            g_variant_unref(dict);
        }
    }
    if (isOwner) {
        return;
    }
    MutterDisplayManager::shared().updateRemoteClipboardMimes(mimes, false);
    ClipboardSyncManager::shared().onMutterSelectionChanged(mimes);
}

void onSelectionTransfer(
    GDBusConnection*, const gchar*, const gchar*,
    const gchar*, const gchar*, GVariant* parameters, gpointer
) {
    if (!parameters) return;
    const gchar* mime = nullptr;
    guint32 serial = 0;
    g_variant_get(parameters, "(&su)", &mime, &serial);
    MutterDisplayManager::shared().handleSelectionTransfer(mime ? mime : "", serial);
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
    bool isActive = false;
};

bool fetchDisplayConfigState(
    GDBusConnection* conn, uint32_t* outSerial, std::vector<DcMonitorState>& outMons, uint32_t* outLayoutMode = nullptr
) {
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
    if (outLayoutMode) {
        uint32_t lm = 2;
        if (g_variant_n_children(res) >= 4) {
            GVariant* propsVar = g_variant_get_child_value(res, 3);
            if (propsVar) {
                g_variant_lookup(propsVar, "layout-mode", "u", &lm);
                g_variant_unref(propsVar);
            }
        }
        *outLayoutMode = lm;
    }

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
                st.isActive = true;
            }
            GVariantIter modeIter;
            g_variant_iter_init(&modeIter, modes);
            GVariant* modeItem = nullptr;
            bool gotCurrent = false;
            bool gotPreferred = false;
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
                gboolean isPref = FALSE;
                if (props) {
                    g_variant_lookup(props, "is-current", "b", &isCur);
                    g_variant_lookup(props, "is-preferred", "b", &isPref);
                    g_variant_unref(props);
                }
                const bool take = isCur || (!gotCurrent && (isPref || (!gotPreferred && st.currentModeId.empty())));
                if (take) {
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
                        std::sort(st.supportedScales.begin(), st.supportedScales.end());
                        if (st.supportedScales.empty()) st.supportedScales.push_back(1.0);
                    }
                    if (isCur) gotCurrent = true;
                    if (isPref) gotPreferred = true;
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

int layoutStepWidth(int width, double scale, uint32_t layoutMode) {
    if (layoutMode == 1 && scale > 0.1) {
        return std::max(1, static_cast<int>(std::lround(width / scale)));
    }
    return std::max(1, width);
}

int getDisplayBrightness(GDBusConnection* conn) {
    if (!conn) return -1;
    GError* err = nullptr;
    GVariant* r = g_dbus_connection_call_sync(
        conn, "org.gnome.SettingsDaemon.Power", "/org/gnome/SettingsDaemon/Power",
        "org.freedesktop.DBus.Properties", "Get",
        g_variant_new("(ss)", "org.gnome.SettingsDaemon.Power.Screen", "Brightness"),
        G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 1200, nullptr, &err
    );
    if (!r) {
        if (err) g_error_free(err);
        return -1;
    }
    GVariant* inner = nullptr;
    g_variant_get(r, "(v)", &inner);
    int val = -1;
    if (inner) {
        val = g_variant_get_int32(inner);
        g_variant_unref(inner);
    }
    g_variant_unref(r);
    return val;
}

bool setDisplayBrightness(GDBusConnection* conn, int pct) {
    if (!conn) return false;
    GError* err = nullptr;
    GVariant* r = g_dbus_connection_call_sync(
        conn, "org.gnome.SettingsDaemon.Power", "/org/gnome/SettingsDaemon/Power",
        "org.freedesktop.DBus.Properties", "Set",
        g_variant_new("(ssv)", "org.gnome.SettingsDaemon.Power.Screen", "Brightness", g_variant_new_int32(pct)),
        nullptr, G_DBUS_CALL_FLAGS_NONE, 1200, nullptr, &err
    );
    if (!r) {
        if (err) g_error_free(err);
        return false;
    }
    g_variant_unref(r);
    return true;
}

void callRdVoid(GDBusConnection* conn, const std::string& rdPath, const char* method, GVariant* params) {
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

int deckModToEvdev(uint8_t bit) {
    switch (bit) {
        case ProtoV2::MOD_CTRL:  return KEY_LEFTCTRL;
        case ProtoV2::MOD_SHIFT: return KEY_LEFTSHIFT;
        case ProtoV2::MOD_ALT:   return KEY_LEFTALT;
        case ProtoV2::MOD_WIN:   return KEY_LEFTMETA;
        default: return -1;
    }
}

pid_t spawnBlackoutOverlay(int x, int y, int w, int h) {
    std::string script =
        "import gi, signal\n"
        "gi.require_version('Gtk', '4.0')\n"
        "from gi.repository import Gtk, Gdk\n"
        "def on_act(app):\n"
        "  win = Gtk.ApplicationWindow(application=app)\n"
        "  win.set_decorated(False)\n"
        "  win.set_default_size(" + std::to_string(w) + ", " + std::to_string(h) + ")\n"
        "  css = Gtk.CssProvider()\n"
        "  css.load_from_data(b'window { background-color: #000000; }')\n"
        "  Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)\n"
        "  kc = Gtk.EventControllerKey()\n"
        "  kc.connect('key-pressed', lambda _c, kv, _k, _s: app.quit() if kv == Gdk.KEY_Escape else False)\n"
        "  win.add_controller(kc)\n"
        "  win.fullscreen()\n"
        "  win.present()\n"
        "app = Gtk.Application(application_id=None)\n"
        "app.connect('activate', on_act)\n"
        "signal.signal(signal.SIGTERM, lambda *_: app.quit())\n"
        "app.run(None)\n";
    (void)x;
    (void)y;
    pid_t pid = ::fork();
    if (pid == 0) {
        execlp("python3", "python3", "-c", script.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    return pid;
}

} // namespace

// On midpoint ties (e.g. dpi=150 between 1.0 and 2.0), prefer the higher readable HiDPI scale.
double MutterDisplayManager::pickBestSupportedScale(int dpiPercent, const std::vector<double>& supported) {
    double want = std::clamp(dpiPercent, 100, 300) / 100.0;
    std::vector<double> sorted = supported;
    if (sorted.empty()) sorted.push_back(1.0);
    std::sort(sorted.begin(), sorted.end());
    double best = sorted.front();
    double bestDiff = 999.0;
    for (double s : sorted) {
        double d = std::abs(s - want);
        if (d <= bestDiff + 1e-6) {
            bestDiff = d;
            best = s;
        }
    }
    return best;
}

MutterDisplayManager& MutterDisplayManager::shared() {
    static MutterDisplayManager inst;
    return inst;
}

int MutterDisplayManager::mapWindowsVkToEvdev(uint16_t vk, uint16_t rawScanCode) {
    return mapWinVkToLinuxKey(vk, rawScanCode);
}

void MutterDisplayManager::ensureEnvVars() {
    uid_t uid = getuid();
    std::string runDir = "/run/user/" + std::to_string(uid);
    if (!std::getenv("XDG_RUNTIME_DIR")) setenv("XDG_RUNTIME_DIR", runDir.c_str(), 0);
    if (!std::getenv("DBUS_SESSION_BUS_ADDRESS")) {
        std::string busAddr = "unix:path=" + runDir + "/bus";
        setenv("DBUS_SESSION_BUS_ADDRESS", busAddr.c_str(), 0);
    }
    if (!std::getenv("WAYLAND_DISPLAY")) {
        std::string wlPath = runDir + "/wayland-0";
        if (::access(wlPath.c_str(), F_OK) == 0) setenv("WAYLAND_DISPLAY", "wayland-0", 0);
    }
}

void MutterDisplayManager::handleSessionClosed() {
    invalidateInputCache();
    bool wasArOnly = false;
    std::vector<VirtualDisplaySlot> savedSlots;
    bool shouldRecover = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!initialized_.load()) return;
        HostLogger::shared().warn("[mutter] Mutter RemoteDesktop session closed; resetting state for auto-reinit");
        wasArOnly = arOnlyMode_;
        savedSlots = virtualSlots_;
        shouldRecover = !shuttingDown_.load() && (!savedSlots.empty() || wasArOnly);
        virtualSlots_.clear();
        physStreams_.clear();
        rdSessionPath_.clear();
        scSessionPath_.clear();
        rdSessionId_.clear();
        arOnlyMode_ = false;
        WatchdogClient::shared().setArOnly(false);
        clipboardEnabled_.store(false);
        initialized_.store(false);
    }
    if (!shouldRecover) return;

    std::thread([this, wasArOnly, savedSlots = std::move(savedSlots)]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        if (shuttingDown_.load()) return;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (shuttingDown_.load()) return;
            if (!initialized_.load() && !initLocked()) {
                HostLogger::shared().warn("[mutter] Auto-reinit failed during virtual display recovery");
                return;
            }
            if (!virtualSlots_.empty()) return;

            arOnlyMode_ = wasArOnly;
            WatchdogClient::shared().setArOnly(wasArOnly);
            for (const auto& oldSlot : savedSlots) {
                std::string newMeta;
                auto newPw = createVirtualStreamLocked(oldSlot.name, oldSlot.width, oldSlot.height, oldSlot.hz, &newMeta);
                if (!newPw) {
                    HostLogger::shared().warn("[mutter] Failed to recreate virtual display " + oldSlot.id + " after session reset");
                    continue;
                }
                if (oldSlot.stream) {
                    std::lock_guard<std::mutex> flk(oldSlot.stream->frameMu);
                    newPw->subscribers = oldSlot.stream->subscribers;
                    newPw->nextSubId = oldSlot.stream->nextSubId;
                }
                VirtualDisplaySlot restored = oldSlot;
                restored.metaConnector = newMeta;
                restored.stream = newPw;
                virtualSlots_.push_back(std::move(restored));
                HostLogger::shared().info("[mutter] Restored virtual display " + oldSlot.id + " (" + newMeta + ") after session reset");
            }
            applyMutterLayoutLocked(false);
            refreshPhysicalStreamsLocked();
        }
        invalidateInputCache();
    }).detach();
}

void MutterDisplayManager::updateRemoteClipboardMimes(const std::vector<std::string>& mimes, bool isOwner) {
    std::lock_guard<std::mutex> lk(clipMu_);
    sessionIsOwner_ = isOwner;
    if (!isOwner) {
        remoteClipMimes_ = mimes;
    }
}

std::vector<std::string> MutterDisplayManager::currentMutterMimeTypes() const {
    std::lock_guard<std::mutex> lk(clipMu_);
    return sessionIsOwner_ ? ownedClipMimes_ : remoteClipMimes_;
}

bool MutterDisplayManager::isMutterClipboardOwner() const {
    std::lock_guard<std::mutex> lk(clipMu_);
    return sessionIsOwner_;
}

std::optional<std::vector<uint8_t>> MutterDisplayManager::readMutterClipboard(const std::string& mime, size_t maxBytes) {
    if (mime.empty()) return std::nullopt;
    {
        std::lock_guard<std::mutex> lk(clipMu_);
        if (sessionIsOwner_) {
            auto it = ownedClipByMime_.find(mime);
            if (it == ownedClipByMime_.end() && !ownedClipMimes_.empty()) {
                it = ownedClipByMime_.find(ownedClipMimes_.front());
            }
            if (it == ownedClipByMime_.end() || it->second.size() > maxBytes) return std::nullopt;
            return it->second;
        }
    }

    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!initialized_.load() || !clipboardEnabled_.load()) return std::nullopt;
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn || rdPath.empty()) return std::nullopt;

    GUnixFDList* fdList = nullptr;
    GError* err = nullptr;
    GVariant* res = g_dbus_connection_call_with_unix_fd_list_sync(
        conn, "org.gnome.Mutter.RemoteDesktop", rdPath.c_str(),
        "org.gnome.Mutter.RemoteDesktop.Session", "SelectionRead",
        g_variant_new("(s)", mime.c_str()),
        G_VARIANT_TYPE("(h)"), G_DBUS_CALL_FLAGS_NONE, 2000,
        nullptr, &fdList, nullptr, &err
    );
    if (!res) {
        if (err) g_error_free(err);
        if (fdList) g_object_unref(fdList);
        return std::nullopt;
    }
    gint32 fdIdx = -1;
    g_variant_get(res, "(h)", &fdIdx);
    g_variant_unref(res);
    if (!fdList || fdIdx < 0) {
        if (fdList) g_object_unref(fdList);
        return std::nullopt;
    }
    int fd = g_unix_fd_list_get(fdList, fdIdx, &err);
    g_object_unref(fdList);
    if (fd < 0) {
        if (err) g_error_free(err);
        return std::nullopt;
    }

    std::vector<uint8_t> out;
    uint8_t buf[8192];
    while (out.size() < maxBytes) {
        ssize_t n = ::read(fd, buf, std::min(sizeof(buf), maxBytes - out.size()));
        if (n > 0) {
            out.insert(out.end(), buf, buf + n);
        } else if (n == 0) {
            break;
        } else if (errno == EINTR) {
            continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            struct pollfd pfd{fd, POLLIN, 0};
            int prc = ::poll(&pfd, 1, 2500);
            if (prc < 0 && errno == EINTR) continue;
            if (prc <= 0) break;
        } else {
            break;
        }
    }
    ::close(fd);
    return out;
}

bool MutterDisplayManager::setMutterClipboardMulti(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries) {
    if (entries.empty()) return false;
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!initialized_.load() || !clipboardEnabled_.load()) return false;
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn || rdPath.empty()) return false;

    std::vector<std::string> mimes;
    mimes.reserve(entries.size());
    {
        std::lock_guard<std::mutex> clk(clipMu_);
        ownedClipMimes_.clear();
        ownedClipByMime_.clear();
        for (const auto& [m, bytes] : entries) {
            if (m.empty()) continue;
            if (ownedClipByMime_.find(m) == ownedClipByMime_.end()) {
                ownedClipMimes_.push_back(m);
            }
            ownedClipByMime_[m] = bytes;
        }
        mimes = ownedClipMimes_;
        if (mimes.empty()) return false;
        sessionIsOwner_ = true;
    }

    std::vector<const gchar*> strv;
    strv.reserve(mimes.size() + 1);
    for (const auto& m : mimes) strv.push_back(m.c_str());
    strv.push_back(nullptr);

    GVariantBuilder opts;
    g_variant_builder_init(&opts, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&opts, "{sv}", "mime-types", g_variant_new_strv(strv.data(), -1));

    GError* err = nullptr;
    GVariant* res = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.RemoteDesktop", rdPath.c_str(),
        "org.gnome.Mutter.RemoteDesktop.Session", "SetSelection",
        g_variant_new("(a{sv})", &opts),
        nullptr, G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, &err
    );
    if (!res) {
        HostLogger::shared().warn(std::string("[clip] Mutter SetSelection failed: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        std::lock_guard<std::mutex> clk(clipMu_);
        sessionIsOwner_ = false;
        return false;
    }
    g_variant_unref(res);
    return true;
}

bool MutterDisplayManager::setMutterClipboard(const std::vector<std::string>& mimes, std::vector<uint8_t> data) {
    if (mimes.empty()) return false;
    std::vector<std::pair<std::string, std::vector<uint8_t>>> entries;
    entries.reserve(mimes.size());
    for (size_t i = 0; i < mimes.size(); ++i) {
        if (i + 1 == mimes.size()) entries.emplace_back(mimes[i], std::move(data));
        else entries.emplace_back(mimes[i], data);
    }
    return setMutterClipboardMulti(entries);
}

void MutterDisplayManager::handleSelectionTransfer(const std::string& mime, uint32_t serial) {
    std::vector<uint8_t> bytes;
    {
        std::lock_guard<std::mutex> clk(clipMu_);
        auto it = ownedClipByMime_.find(mime);
        if (it == ownedClipByMime_.end() && !ownedClipMimes_.empty()) {
            it = ownedClipByMime_.find(ownedClipMimes_.front());
        }
        if (it != ownedClipByMime_.end()) bytes = it->second;
    }
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!initialized_.load() || !clipboardEnabled_.load()) return;
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn || rdPath.empty()) return;

    g_object_ref(conn);
    std::thread([conn, rdPath, serial, bytes = std::move(bytes)]() {
        bool ok = false;
        GUnixFDList* fdList = nullptr;
        GError* err = nullptr;
        GVariant* res = g_dbus_connection_call_with_unix_fd_list_sync(
            conn, "org.gnome.Mutter.RemoteDesktop", rdPath.c_str(),
            "org.gnome.Mutter.RemoteDesktop.Session", "SelectionWrite",
            g_variant_new("(u)", serial),
            G_VARIANT_TYPE("(h)"), G_DBUS_CALL_FLAGS_NONE, 2000,
            nullptr, &fdList, nullptr, &err
        );
        if (res) {
            gint32 fdIdx = -1;
            g_variant_get(res, "(h)", &fdIdx);
            g_variant_unref(res);
            if (fdList && fdIdx >= 0) {
                int fd = g_unix_fd_list_get(fdList, fdIdx, &err);
                if (fd >= 0) {
                    size_t written = 0;
                    ok = true;
                    while (written < bytes.size()) {
                        ssize_t n = ::write(fd, bytes.data() + written, bytes.size() - written);
                        if (n > 0) {
                            written += static_cast<size_t>(n);
                        } else if (n < 0 && errno == EINTR) {
                            continue;
                        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                            struct pollfd pfd{fd, POLLOUT, 0};
                            int prc = ::poll(&pfd, 1, 2500);
                            if (prc < 0 && errno == EINTR) continue;
                            if (prc <= 0) {
                                ok = false;
                                break;
                            }
                        } else {
                            ok = false;
                            break;
                        }
                    }
                    ::close(fd);
                }
            }
        }
        if (err) g_error_free(err);
        if (fdList) g_object_unref(fdList);

        GVariant* doneRes = g_dbus_connection_call_sync(
            conn, "org.gnome.Mutter.RemoteDesktop", rdPath.c_str(),
            "org.gnome.Mutter.RemoteDesktop.Session", "SelectionWriteDone",
            g_variant_new("(ub)", serial, ok ? TRUE : FALSE),
            nullptr, G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr
        );
        if (doneRes) g_variant_unref(doneRes);
        g_object_unref(conn);
    }).detach();
}

bool MutterDisplayManager::isScreenLocked() const {
    GDBusConnection* conn = nullptr;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
    }
    if (!conn) return false;
    GError* err = nullptr;
    GVariant* r = g_dbus_connection_call_sync(
        conn, "org.gnome.ScreenSaver", "/org/gnome/ScreenSaver",
        "org.gnome.ScreenSaver", "GetActive",
        nullptr, G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 800, nullptr, &err
    );
    if (!r) {
        if (err) g_error_free(err);
        return false;
    }
    gboolean active = FALSE;
    g_variant_get(r, "(b)", &active);
    g_variant_unref(r);
    return active != FALSE;
}

bool MutterDisplayManager::lockWorkstation() {
    ensureEnvVars();
    GDBusConnection* conn = nullptr;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
    }
    auto tryDbusLock = [&](GDBusConnection* c, const char* busName, const char* objPath, const char* iface) -> bool {
        if (!c) return false;
        GError* err = nullptr;
        GVariant* r = g_dbus_connection_call_sync(
            c, busName, objPath, iface, "Lock",
            nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, &err
        );
        if (r) {
            g_variant_unref(r);
            return true;
        }
        if (err) g_error_free(err);
        return false;
    };
    GDBusConnection* tempConn = nullptr;
    if (!conn) {
        GError* err = nullptr;
        tempConn = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
        if (err) g_error_free(err);
        conn = tempConn;
    }
    bool ok = tryDbusLock(conn, "org.gnome.ScreenSaver", "/org/gnome/ScreenSaver", "org.gnome.ScreenSaver");
    if (!ok) {
        ok = tryDbusLock(conn, "org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver");
    }
    if (tempConn) {
        g_object_unref(tempConn);
    }
    if (!ok) {
        pid_t pid = ::fork();
        if (pid == 0) {
            int devnull = ::open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                dup2(devnull, STDIN_FILENO);
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                if (devnull > 2) ::close(devnull);
            }
            ::execlp("loginctl", "loginctl", "lock-session", nullptr);
            _exit(127);
        }
        if (pid > 0) {
            int st = 0;
            while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
            ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
        }
    }
    HostLogger::shared().info(ok ? "[security] Locked Linux session" : "[security] Failed to lock Linux session");
    return ok;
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
            conn, nullptr, "org.gnome.Mutter.ScreenCast.Stream", "Closed",
            nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, &onScreenCastStreamClosed, nullptr, nullptr
        );
        g_dbus_connection_signal_subscribe(
            conn, nullptr, "org.gnome.Mutter.RemoteDesktop.Session", "Closed",
            nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, &onRemoteDesktopClosed, nullptr, nullptr
        );
        g_dbus_connection_signal_subscribe(
            conn, nullptr, "org.gnome.Mutter.RemoteDesktop.Session", "SelectionOwnerChanged",
            nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, &onSelectionOwnerChanged, nullptr, nullptr
        );
        g_dbus_connection_signal_subscribe(
            conn, nullptr, "org.gnome.Mutter.RemoteDesktop.Session", "SelectionTransfer",
            nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, &onSelectionTransfer, nullptr, nullptr
        );
        gSignalsSubscribed = true;
    }

    // Check SupportedDeviceTypes (bit 2 = 0x4 indicates touch support)
    supportsTouch_ = false;
    GVariant* dtRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.RemoteDesktop", "/org/gnome/Mutter/RemoteDesktop",
        "org.freedesktop.DBus.Properties", "Get",
        g_variant_new("(ss)", "org.gnome.Mutter.RemoteDesktop", "SupportedDeviceTypes"),
        G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr
    );
    if (dtRes) {
        GVariant* v = nullptr;
        g_variant_get(dtRes, "(v)", &v);
        if (v) {
            uint32_t mask = g_variant_get_uint32(v);
            supportsTouch_ = (mask & 0x4U) != 0;
            g_variant_unref(v);
        }
        g_variant_unref(dtRes);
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

    // Enable clipboard signals for windowless native Mutter clipboard sync (zero wl-paste/wl-copy popups)
    GVariantBuilder clipOpts;
    g_variant_builder_init(&clipOpts, G_VARIANT_TYPE("a{sv}"));
    GVariant* clipRes = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.RemoteDesktop", rdSessionPath_.c_str(),
        "org.gnome.Mutter.RemoteDesktop.Session", "EnableClipboard",
        g_variant_new("(a{sv})", &clipOpts), nullptr, G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr
    );
    bool clipOk = (clipRes != nullptr);
    if (clipRes) g_variant_unref(clipRes);
    clipboardEnabled_.store(clipOk);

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
    HostLogger::shared().info(std::string("[mutter] GNOME Mutter ScreenCast + RemoteDesktop session initialized (touch=") +
                              (supportsTouch_ ? "1" : "0") + ")");
    return true;
}

void MutterDisplayManager::shutdown() {
    shuttingDown_.store(true);
    restoreOnExit();
    std::lock_guard<std::mutex> lk(mu_);
    stopBlackoutOverlayLocked();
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
    clipboardEnabled_.store(false);
    initialized_.store(false);
    shuttingDown_.store(false);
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
    uint32_t layoutMode = 2;
    std::vector<DcMonitorState> dcMons;
    if (!fetchDisplayConfigState(conn, &serial, dcMons, &layoutMode) || dcMons.empty()) return false;
    layoutMode_ = layoutMode;

    std::unordered_map<std::string, DcMonitorState> byConn;
    std::vector<std::string> physConns;
    for (const auto& m : dcMons) {
        byConn[m.connector] = m;
        if (m.connector.rfind("Meta-", 0) != 0) {
            physConns.push_back(m.connector);
            if (m.isActive && !m.currentModeId.empty()) {
                savedPhysModes_[m.connector] = SavedPhysMode{m.currentModeId, m.width, m.height, m.hz, m.scale};
            }
        }
    }

    if (!physOrder_.empty()) {
        std::stable_sort(physConns.begin(), physConns.end(), [&](const std::string& a, const std::string& b) {
            auto ia = std::find(physOrder_.begin(), physOrder_.end(), a);
            auto ib = std::find(physOrder_.begin(), physOrder_.end(), b);
            size_t da = (ia == physOrder_.end()) ? 999 : static_cast<size_t>(ia - physOrder_.begin());
            size_t db = (ib == physOrder_.end()) ? 999 : static_cast<size_t>(ib - physOrder_.begin());
            return da < db;
        });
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

    auto pushVirt = [&](VirtualDisplaySlot& s, bool isPrim) {
        auto it = byConn.find(s.metaConnector);
        if (it == byConn.end() || it->second.currentModeId.empty()) return;
        double sc = pickBestSupportedScale(s.dpiPercent, it->second.supportedScales);
        s.dpiPercent = static_cast<int>(std::round(sc * 100.0));
        s.x = curX;
        s.y = 0;
        plan.push_back(PlannedMon{s.metaConnector, it->second.currentModeId, curX, 0, it->second.width, sc, isPrim});
        curX += layoutStepWidth(it->second.width, sc, layoutMode);
    };

    auto pushPhys = [&](const std::string& pc, bool isPrim) {
        const auto& pm = byConn[pc];
        std::string modeId = pm.currentModeId;
        int width = pm.width;
        double scale = pm.scale;
        if (!pm.isActive) {
            if (auto sit = savedPhysModes_.find(pc); sit != savedPhysModes_.end() && !sit->second.modeId.empty()) {
                modeId = sit->second.modeId;
                width = sit->second.width;
                scale = sit->second.scale;
            }
        }
        if (modeId.empty()) return;
        plan.push_back(PlannedMon{pc, modeId, curX, 0, width, scale, isPrim});
        curX += layoutStepWidth(width, scale, layoutMode);
    };

    if (useVirtualPrimary) {
        // Omit physical connectors in AR-Only mode so Mutter disables them
        // and migrates existing Wayland/X11 windows onto Meta-0.
        for (size_t i = 0; i < virtualSlots_.size(); ++i) pushVirt(virtualSlots_[i], i == 0);
    } else {
        for (size_t i = 0; i < physConns.size(); ++i) pushPhys(physConns[i], i == 0);
        for (size_t i = 0; i < virtualSlots_.size(); ++i) pushVirt(virtualSlots_[i], physConns.empty() && i == 0);
    }

    // Keep any leftover virtual Meta-* connectors included; physical connectors
    // are intentionally omitted when useVirtualPrimary is true.
    for (const auto& m : dcMons) {
        if (useVirtualPrimary && m.connector.rfind("Meta-", 0) != 0) continue;
        bool included = false;
        for (const auto& p : plan) if (p.conn == m.connector) { included = true; break; }
        if (!included && !m.currentModeId.empty()) {
            plan.push_back(PlannedMon{m.connector, m.currentModeId, curX, 0, m.width, m.scale, false});
            curX += layoutStepWidth(m.width, m.scale, layoutMode);
        }
    }

    if (plan.empty()) return false;

    auto sendApply = [&](const std::vector<PlannedMon>& targetPlan, GError** outErr) -> GVariant* {
        {
            std::string dbg = "[mutter] ApplyMonitorsConfig serial=" + std::to_string(serial) +
                              " lm=" + std::to_string(layoutMode) + " | plan=";
            for (const auto& p : targetPlan) {
                dbg += p.conn + "@" + std::to_string(p.x) + "x" + std::to_string(p.scale).substr(0, 4) + (p.primary ? "*" : "") + " ";
            }
            HostLogger::shared().info(dbg);
        }

        GVariantBuilder lmBuilder;
        g_variant_builder_init(&lmBuilder, G_VARIANT_TYPE("a(iiduba(ssa{sv}))"));
        for (const auto& p : targetPlan) {
            GVariantBuilder monArr;
            g_variant_builder_init(&monArr, G_VARIANT_TYPE("a(ssa{sv})"));
            GVariantBuilder emptyProps;
            g_variant_builder_init(&emptyProps, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&monArr, "(ssa{sv})", p.conn.c_str(), p.modeId.c_str(), &emptyProps);
            g_variant_builder_add(&lmBuilder, "(iiduba(ssa{sv}))", p.x, p.y, p.scale, 0U, p.primary ? TRUE : FALSE, &monArr);
        }

        GVariantBuilder topProps;
        g_variant_builder_init(&topProps, G_VARIANT_TYPE("a{sv}"));

        return g_dbus_connection_call_sync(
            conn, "org.gnome.Mutter.DisplayConfig", "/org/gnome/Mutter/DisplayConfig",
            "org.gnome.Mutter.DisplayConfig", "ApplyMonitorsConfig",
            g_variant_new("(uua(iiduba(ssa{sv}))a{sv})", serial, 1U, &lmBuilder, &topProps),
            nullptr, G_DBUS_CALL_FLAGS_NONE, 2500, nullptr, outErr
        );
    };

    GError* err = nullptr;
    GVariant* applyRes = sendApply(plan, &err);
    if (!applyRes && useVirtualPrimary && !physConns.empty()) {
        HostLogger::shared().warn(std::string("[mutter] ApplyMonitorsConfig (AR-Only omit phys) failed: ") +
                                  (err ? err->message : "unknown") + " -> retrying with physical connectors included");
        if (err) {
            g_error_free(err);
            err = nullptr;
        }
        for (const auto& pc : physConns) pushPhys(pc, false);
        applyRes = sendApply(plan, &err);
    }
    if (!applyRes) {
        HostLogger::shared().warn(std::string("[mutter] ApplyMonitorsConfig warning: ") + (err ? err->message : "unknown"));
        if (err) g_error_free(err);
        return false;
    }
    g_variant_unref(applyRes);
    waitForSerialAdvanceLocked(serial);
    invalidateInputCache();
    refreshPhysicalStreamsLocked();
    return true;
}

uint32_t MutterDisplayManager::currentSerialLocked() {
    uint32_t serial = 0;
    std::vector<DcMonitorState> dcMons;
    if (dbusConn_) fetchDisplayConfigState(static_cast<GDBusConnection*>(dbusConn_), &serial, dcMons);
    return serial;
}

void MutterDisplayManager::waitForSerialAdvanceLocked(uint32_t oldSerial, int timeoutMs) {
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

bool MutterDisplayManager::isStreamObjectAliveLocked(const std::string& streamPath) const {
    if (!dbusConn_ || streamPath.empty()) return false;
    auto* conn = static_cast<GDBusConnection*>(dbusConn_);
    GError* err = nullptr;
    GVariant* r = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.ScreenCast", streamPath.c_str(),
        "org.freedesktop.DBus.Properties", "Get",
        g_variant_new("(ss)", "org.gnome.Mutter.ScreenCast.Stream", "Parameters"),
        G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 400, nullptr, &err
    );
    if (r) {
        g_variant_unref(r);
        return true;
    }
    if (err) g_error_free(err);
    return false;
}

void MutterDisplayManager::refreshPhysicalStreamsLocked() {
    if (!initialized_.load() || !dbusConn_) return;
    if (arOnlyMode_) {
        for (auto it = physStreams_.begin(); it != physStreams_.end(); ) {
            bool drop = !it->second;
            if (!drop && it->second->isDead()) {
                std::lock_guard<std::mutex> flk(it->second->frameMu);
                drop = it->second->subscribers.empty();
            }
            if (drop) {
                if (it->second) it->second->stop();
                it = physStreams_.erase(it);
            } else {
                ++it;
            }
        }
        return;
    }

    std::vector<DcMonitorState> dcMons;
    fetchDisplayConfigState(static_cast<GDBusConnection*>(dbusConn_), nullptr, dcMons);
    std::unordered_map<std::string, DcMonitorState> physByConn;
    for (const auto& m : dcMons) {
        if (m.connector.rfind("Meta-", 0) != 0) physByConn[m.connector] = m;
    }

    std::vector<std::string> deadConns;
    for (const auto& kv : physStreams_) {
        if (!kv.second || kv.second->isDead() || !isStreamObjectAliveLocked(kv.second->streamObjPath)) {
            deadConns.push_back(kv.first);
        }
    }
    for (const auto& connName : deadConns) {
        auto it = physStreams_.find(connName);
        if (it == physStreams_.end()) continue;
        bool hasSubs = false;
        if (it->second) {
            std::lock_guard<std::mutex> flk(it->second->frameMu);
            hasSubs = !it->second->subscribers.empty();
        }
        if (!hasSubs) {
            if (it->second) it->second->stop();
            physStreams_.erase(it);
            HostLogger::shared().info("[mutter] Evicted dead physical stream for " + connName + " (no subscribers)");
            continue;
        }
        auto mit = physByConn.find(connName);
        if (mit != physByConn.end() && mit->second.isActive) {
            LinuxMonitorInfo info;
            info.connector = mit->second.connector;
            info.pixelWidth = mit->second.width;
            info.pixelHeight = mit->second.height;
            info.refreshHz = mit->second.hz;
            info.isVirtual = false;
            HostLogger::shared().info("[mutter] Rebuilding dead physical stream for " + connName + " with active subscribers");
            ensureMonitorStreamLocked(info);
        }
    }
}

void MutterDisplayManager::handleScreenCastStreamClosed(const std::string& streamPath) {
    if (streamPath.empty()) return;
    invalidateInputCache();
    HostLogger::shared().warn("[mutter] ScreenCast stream closed: " + streamPath);
    std::thread([streamPath]() {
        usleep(80000);
        auto& dm = MutterDisplayManager::shared();
        std::lock_guard<std::mutex> lk(dm.mu_);
        for (auto& kv : dm.physStreams_) {
            if (kv.second && kv.second->streamObjPath == streamPath) {
                kv.second->markDead();
            }
        }
        dm.refreshPhysicalStreamsLocked();
    }).detach();
}

void MutterDisplayManager::handlePointerMotionAsyncError(
    const std::string& monitorId,
    const std::string& streamPath,
    double scale,
    bool usedLogical,
    const std::string& errMsg
) {
    if (scale > 1.01 && !usedLogical && errMsg.find("Invalid position") != std::string::npos) {
        std::lock_guard<std::mutex> ilk(inputMu_);
        if (auto it = inputCache_.find(monitorId); it != inputCache_.end()) {
            it->second.useLogicalCoords = true;
            it->second.calibrated = true;
        }
        return;
    }
    if (errMsg.find("Unknown stream") != std::string::npos ||
        errMsg.find("UnknownMethod") != std::string::npos ||
        errMsg.find("does not exist") != std::string::npos) {
        uint64_t now = monotonicUs();
        uint64_t prev = lastStreamRecoverUs_.load();
        if (now - prev >= 250000ULL && lastStreamRecoverUs_.compare_exchange_strong(prev, now)) {
            HostLogger::shared().warn("[input] Pointer target stream stale (" + streamPath + "): " + errMsg + " -> recovering");
            handleScreenCastStreamClosed(streamPath);
        }
    }
}

std::vector<LinuxMonitorInfo> MutterDisplayManager::enumerateMonitors() {
    std::lock_guard<std::mutex> lk(mu_);
    if (!initialized_.load() && !initLocked()) return {};
    auto* conn = static_cast<GDBusConnection*>(dbusConn_);

    std::vector<DcMonitorState> dcMons;
    fetchDisplayConfigState(conn, nullptr, dcMons, &layoutMode_);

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
        if (!m.isActive) {
            if (auto smit = savedPhysModes_.find(m.connector); smit != savedPhysModes_.end()) {
                info.width = smit->second.width;
                info.height = smit->second.height;
                info.pixelWidth = smit->second.width;
                info.pixelHeight = smit->second.height;
                info.refreshHz = smit->second.hz;
                info.dpiPercent = std::max(100, static_cast<int>(std::round(smit->second.scale * 100.0)));
            } else {
                info.width = m.width;
                info.height = m.height;
                info.pixelWidth = m.width;
                info.pixelHeight = m.height;
                info.refreshHz = m.hz;
                info.dpiPercent = std::max(100, static_cast<int>(std::round(m.scale * 100.0)));
            }
        } else {
            info.width = m.width;
            info.height = m.height;
            info.pixelWidth = m.width;
            info.pixelHeight = m.height;
            info.refreshHz = m.hz;
            info.dpiPercent = std::max(100, static_cast<int>(std::round(m.scale * 100.0)));
        }
        info.isPrimary = m.isPrimary && !arOnlyMode_;
        info.isVirtual = false;
        info.isActive = m.isActive;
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
            vinfo.x = (arOnlyMode_ && vi == 0) ? 0 : fallbackX;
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
    if (id.rfind("vdisplay_", 0) == 0) {
        for (const auto& m : mons) if (m.isVirtual) return m;
    }
    if (!id.empty() && std::isdigit(static_cast<unsigned char>(id[0]))) {
        int idx = std::atoi(id.c_str());
        if (idx >= 0 && static_cast<size_t>(idx) < mons.size()) return mons[static_cast<size_t>(idx)];
    }
    for (const auto& m : mons) if (m.isPrimary) return m;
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

std::string MutterDisplayManager::stateJson(const std::string& extraId) {
    auto mons = enumerateMonitors();
    int virt = 0, phys = 0;
    for (const auto& m : mons) {
        if (m.isVirtual) ++virt; else ++phys;
    }
    bool ar = isArOnlyMode() && virt > 0;
    int physRep = ar ? 0 : phys;
    bool bo = isBlackoutEnabled() && !ar && phys > 0;
    std::string idField = extraId.empty() ? "" : (",\"id\":\"" + jsonEscape(extraId) + "\"");
    return std::string("{\"ok\":true,\"vdd_available\":") + (isVddAvailable() ? "true" : "false") +
           ",\"ar_only_mode\":" + (ar ? "true" : "false") +
           ",\"physical_blackout\":" + (bo ? "true" : "false") +
           ",\"virtual_count\":" + std::to_string(virt) +
           ",\"physical_active_count\":" + std::to_string(physRep) + idField + "}";
}

std::shared_ptr<PipeWireCaptureStream> MutterDisplayManager::ensureMonitorStreamLocked(const LinuxMonitorInfo& mon) {
    if (!initialized_.load() && !initLocked()) return nullptr;
    if (mon.isVirtual) {
        for (auto& slot : virtualSlots_) if (slot.id == mon.id) return slot.stream;
        return nullptr;
    }
    if (!mon.isActive || arOnlyMode_) {
        return nullptr;
    }
    std::unordered_map<uint64_t, FrameCallback> oldSubs;
    uint64_t oldNextSubId = 1;
    if (auto it = physStreams_.find(mon.connector); it != physStreams_.end() && it->second) {
        if (!it->second->isDead() && isStreamObjectAliveLocked(it->second->streamObjPath)) {
            return it->second;
        }
        {
            std::lock_guard<std::mutex> flk(it->second->frameMu);
            oldSubs = it->second->subscribers;
            oldNextSubId = it->second->nextSubId;
        }
        it->second->stop();
        physStreams_.erase(it);
        invalidateInputCache();
        HostLogger::shared().info("[mutter] Replacing dead PipeWire capture stream for " + mon.connector);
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
    if (!oldSubs.empty()) {
        std::lock_guard<std::mutex> flk(pw->frameMu);
        pw->subscribers = oldSubs;
        pw->nextSubId = std::max(pw->nextSubId, oldNextSubId);
    }
    {
        std::unique_lock<std::mutex> flk(pw->frameMu);
        pw->frameCv.wait_for(flk, std::chrono::milliseconds(600), [&]() { return !pw->latestFrame.pixels.empty(); });
    }
    physStreams_[mon.connector] = pw;
    HostLogger::shared().info("[mutter] Started PipeWire capture for " + mon.connector + " node=" + std::to_string(nodeId) + " stream=" + stPath);
    if (!oldSubs.empty()) {
        RawFrame snap;
        {
            std::lock_guard<std::mutex> flk(pw->frameMu);
            snap = pw->latestFrame;
        }
        if (!snap.pixels.empty()) {
            for (const auto& kv : oldSubs) if (kv.second) kv.second(snap);
        }
    }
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
    if (!initial.pixels.empty() && cb) cb(initial);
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

std::pair<std::string, std::string> MutterDisplayManager::addVirtualMonitor(int width, int height, int hz, int dpi) {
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
    slot.dpiPercent = (dpi >= 100) ? std::clamp(dpi, 100, 300) : ((w >= 2560 && h >= 1440) ? 200 : 100);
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

    if (wasPrimary) applyMutterLayoutLocked(virtualSlots_.empty());
    stopVirtualStreamLocked(removedStream, removedMeta);
    applyMutterLayoutLocked(virtualSlots_.empty());
    return true;
}

void MutterDisplayManager::setVirtualCount(int count, int width, int height, int hz, int dpi) {
    int target = std::clamp(count, 0, 4);
    while (true) {
        size_t cur = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            cur = virtualSlots_.size();
        }
        if (static_cast<int>(cur) < target) {
            auto [addedId, err] = addVirtualMonitor(width, height, hz, dpi);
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
    if (slot->width == w && slot->height == h) {
        slot->hz = rate;
        return true;
    }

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

    for (auto& slot : virtualSlots_) {
        if (slot.id == id || slot.metaConnector == id) {
            slot.dpiPercent = std::clamp(dpi, 100, 300);
            applyMutterLayoutLocked(false);
            return true;
        }
    }

    uint32_t serial = 0;
    uint32_t layoutMode = 2;
    std::vector<DcMonitorState> dcMons;
    if (!fetchDisplayConfigState(conn, &serial, dcMons, &layoutMode)) return false;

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
        curX += layoutStepWidth(m.width, sc, layoutMode);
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
    refreshPhysicalStreamsLocked();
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
    if (entries.empty()) return false;
    std::unordered_map<std::string, int> reqX;
    for (const auto& e : entries) reqX[e.id] = e.x;

    auto mons = enumerateMonitors();
    std::lock_guard<std::mutex> lk(mu_);

    std::vector<std::pair<int, std::string>> physPairs;
    for (const auto& m : mons) {
        if (!m.isVirtual) {
            int px = reqX.count(m.id) ? reqX[m.id] : m.x;
            physPairs.push_back({px, m.connector});
        }
    }
    std::stable_sort(physPairs.begin(), physPairs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    physOrder_.clear();
    for (const auto& p : physPairs) physOrder_.push_back(p.second);

    std::stable_sort(virtualSlots_.begin(), virtualSlots_.end(), [&](const VirtualDisplaySlot& a, const VirtualDisplaySlot& b) {
        int ax = reqX.count(a.id) ? reqX[a.id] : a.x;
        int bx = reqX.count(b.id) ? reqX[b.id] : b.x;
        return ax < bx;
    });
    return applyMutterLayoutLocked(false);
}

void MutterDisplayManager::stopBlackoutOverlayLocked() {
    for (pid_t pid : blackoutPids_) {
        if (pid > 0) {
            ::kill(pid, SIGTERM);
            int st = 0;
            ::waitpid(pid, &st, 0);
        }
    }
    blackoutPids_.clear();
}

std::pair<bool, std::string> MutterDisplayManager::setBlackout(bool enabled) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!initialized_.load() && !initLocked()) return {false, "mutter_unavailable"};
    auto* conn = static_cast<GDBusConnection*>(dbusConn_);

    if (!enabled) {
        stopBlackoutOverlayLocked();
        if (savedBrightness_ >= 0) {
            setDisplayBrightness(conn, savedBrightness_);
            savedBrightness_ = -1;
            WatchdogClient::shared().clearSavedBrightness();
        }
        blackoutEnabled_ = false;
        HostLogger::shared().info("[blackout] Disabled physical screen blackout");
        return {true, ""};
    }

    std::vector<DcMonitorState> dcMons;
    fetchDisplayConfigState(conn, nullptr, dcMons);
    std::vector<DcMonitorState> phys;
    for (const auto& m : dcMons) {
        if (m.connector.rfind("Meta-", 0) != 0) phys.push_back(m);
    }
    if (phys.empty()) return {false, "no_physical_monitors"};

    // Strategy 1: Hardware backlight control (zero effect on PipeWire capture)
    int curBr = getDisplayBrightness(conn);
    if (curBr >= 0 && setDisplayBrightness(conn, 0)) {
        if (savedBrightness_ < 0) savedBrightness_ = curBr;
        WatchdogClient::shared().setSavedBrightness(savedBrightness_);
        blackoutEnabled_ = true;
        HostLogger::shared().info("[blackout] Enabled via hardware backlight=0 (saved=" + std::to_string(savedBrightness_) + ")");
        return {true, ""};
    }

    // Strategy 2: Borderless pure-black GTK4 overlay on desktop when virtual displays are active
    if (!virtualSlots_.empty()) {
        stopBlackoutOverlayLocked();
        for (const auto& pm : phys) {
            pid_t pid = spawnBlackoutOverlay(pm.logicalX, pm.logicalY, pm.width, pm.height);
            if (pid > 0) blackoutPids_.push_back(pid);
        }
        blackoutEnabled_ = !blackoutPids_.empty();
        if (blackoutEnabled_) {
            HostLogger::shared().info("[blackout] Enabled via GTK4 blackout overlay");
            return {true, ""};
        }
    }

    blackoutEnabled_ = true;
    return {true, ""};
}

std::pair<bool, std::string> MutterDisplayManager::setArOnlyMode(bool arOnly, int virtualCount, int width, int height, int hz, int dpi) {
    if (arOnly) {
        if (!isVddAvailable() && !init()) return {false, "vdd_unavailable"};
        int reqW = width > 0 ? width : 1920;
        int reqH = height > 0 ? height : 1080;
        int reqHz = hz > 0 ? hz : 60;
        int want = std::clamp(virtualCount > 0 ? virtualCount : 1, 1, 4);
        bool wasArOnly = false;
        size_t prevSlotCount = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            wasArOnly = arOnlyMode_;
            prevSlotCount = virtualSlots_.size();
            if (!arOnlyMode_) virtualCountBeforeAr_ = static_cast<int>(virtualSlots_.size());
            arOnlyMode_ = true;
            WatchdogClient::shared().setArOnly(true);
        }
        setVirtualCount(want, reqW, reqH, reqHz, dpi);

        std::vector<std::string> vids;
        bool dpiChanged = false;
        bool needsResize = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            for (auto& s : virtualSlots_) {
                if (dpi >= 100) {
                    int clampedDpi = std::clamp(dpi, 100, 300);
                    if (s.dpiPercent != clampedDpi) {
                        s.dpiPercent = clampedDpi;
                        dpiChanged = true;
                    }
                }
                vids.push_back(s.id);
            }
            if (!virtualSlots_.empty() && width > 0 && height > 0) {
                int targetW = std::clamp(reqW & ~1, 640, 4096);
                int targetH = std::clamp(reqH & ~1, 480, 2560);
                if (virtualSlots_.front().width != targetW || virtualSlots_.front().height != targetH) {
                    needsResize = true;
                }
            }
            if (dpiChanged || (!wasArOnly && prevSlotCount >= static_cast<size_t>(want))) {
                applyMutterLayoutLocked(false);
            }
        }
        if (needsResize && !vids.empty()) {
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
            WatchdogClient::shared().setArOnly(false);
            applyMutterLayoutLocked(true);
        }
        if (prevCount == 0) setVirtualCount(0, 1920, 1080, 60, 0);
        HostLogger::shared().info("[display] Exited AR-Only mode");
        return {true, ""};
    }
}

void MutterDisplayManager::restoreOnExit() {
    releaseAllInputs();
    if (isBlackoutEnabled()) setBlackout(false);
    if (isArOnlyMode()) setArOnlyMode(false, 0, 0, 0, 0, 0);
}

MutterDisplayManager::InputTargetCache MutterDisplayManager::getOrRefreshInputTarget(const std::string& monitorId) {
    InputTargetCache tgt;
    uint64_t now = monotonicUs();
    {
        std::lock_guard<std::mutex> ilk(inputMu_);
        if (auto it = inputCache_.find(monitorId); it != inputCache_.end() && (now - it->second.tsUs) < 1500000ULL) {
            return it->second;
        }
    }
    auto monOpt = resolveDisplay(monitorId);
    if (!monOpt) return tgt;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto pw = ensureMonitorStreamLocked(*monOpt);
        tgt.streamPath = pw ? pw->streamObjPath : monOpt->streamPath;
    }
    if (tgt.streamPath.empty()) return tgt;
    tgt.width = monOpt->pixelWidth;
    tgt.height = monOpt->pixelHeight;
    tgt.scale = std::max(1.0, monOpt->dpiPercent / 100.0);
    tgt.useLogicalCoords = false;
    tgt.calibrated = (tgt.scale <= 1.01);
    tgt.tsUs = now;
    {
        std::lock_guard<std::mutex> ilk(inputMu_);
        inputCache_[monitorId] = tgt;
    }
    return tgt;
}

std::pair<double, double> MutterDisplayManager::mapNormToStreamCoords(const InputTargetCache& tgt, float normX, float normY) {
    double nx = std::clamp(static_cast<double>(normX), 0.0, 1.0);
    double ny = std::clamp(static_cast<double>(normY), 0.0, 1.0);
    double maxX = tgt.useLogicalCoords ? (tgt.width / std::max(1.0, tgt.scale)) : static_cast<double>(tgt.width);
    double maxY = tgt.useLogicalCoords ? (tgt.height / std::max(1.0, tgt.scale)) : static_cast<double>(tgt.height);
    return {nx * std::max(1.0, maxX - 1.0), ny * std::max(1.0, maxY - 1.0)};
}

bool MutterDisplayManager::probePointerMotionSync(const std::string& monitorId, float normX, float normY, std::string* errOut) {
    auto tgt = getOrRefreshInputTarget(monitorId);
    if (tgt.streamPath.empty()) {
        if (errOut) *errOut = "no_stream_path";
        return false;
    }
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn || rdPath.empty()) return false;

    auto [x, y] = mapNormToStreamCoords(tgt, normX, normY);
    GError* err = nullptr;
    GVariant* r = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.RemoteDesktop", rdPath.c_str(),
        "org.gnome.Mutter.RemoteDesktop.Session", "NotifyPointerMotionAbsolute",
        g_variant_new("(sdd)", tgt.streamPath.c_str(), x, y),
        nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, &err
    );
    if (r) {
        g_variant_unref(r);
        std::lock_guard<std::mutex> ilk(inputMu_);
        inputCache_[monitorId].calibrated = true;
        return true;
    }
    std::string msg = err ? err->message : "unknown";
    if (err) g_error_free(err);

    // Auto-fallback to logical stream coordinate space on HiDPI "Invalid position"
    if (tgt.scale > 1.01 && !tgt.useLogicalCoords && msg.find("Invalid position") != std::string::npos) {
        tgt.useLogicalCoords = true;
        tgt.calibrated = true;
        auto [lx, ly] = mapNormToStreamCoords(tgt, normX, normY);
        GError* err2 = nullptr;
        GVariant* r2 = g_dbus_connection_call_sync(
            conn, "org.gnome.Mutter.RemoteDesktop", rdPath.c_str(),
            "org.gnome.Mutter.RemoteDesktop.Session", "NotifyPointerMotionAbsolute",
            g_variant_new("(sdd)", tgt.streamPath.c_str(), lx, ly),
            nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, &err2
        );
        if (r2) {
            g_variant_unref(r2);
            std::lock_guard<std::mutex> ilk(inputMu_);
            inputCache_[monitorId] = tgt;
            HostLogger::shared().info("[input] Auto-calibrated HiDPI pointer space to logical coords for " + monitorId);
            return true;
        }
        if (err2) { msg = err2->message; g_error_free(err2); }
    }
    if (errOut) *errOut = msg;
    return false;
}

void MutterDisplayManager::injectMouseMove(const std::string& monitorId, float normX, float normY) {
    auto tgt = getOrRefreshInputTarget(monitorId);
    if (tgt.streamPath.empty()) return;
    if (!tgt.calibrated && tgt.scale > 1.01 && (normX > 0.5f || normY > 0.5f)) {
        probePointerMotionSync(monitorId, normX, normY);
        return;
    }
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn) return;
    auto [x, y] = mapNormToStreamCoords(tgt, normX, normY);
    auto* ctx = new PointerAsyncCtx{monitorId, tgt.streamPath, tgt.scale, tgt.useLogicalCoords};
    g_dbus_connection_call(
        conn, "org.gnome.Mutter.RemoteDesktop", rdPath.c_str(),
        "org.gnome.Mutter.RemoteDesktop.Session", "NotifyPointerMotionAbsolute",
        g_variant_new("(sdd)", tgt.streamPath.c_str(), x, y),
        nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, &onPointerMotionDone, ctx
    );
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
    if (!isDown) releaseDeckLatchedIfAny();
}

void MutterDisplayManager::injectMouseRelative(int16_t btnAndWheel, float dxF, float dyF) {
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn || rdPath.empty()) return;

    if (std::isfinite(dxF) && std::isfinite(dyF) && (dxF != 0.0f || dyF != 0.0f)) {
        double dx = std::clamp(static_cast<double>(dxF), -16384.0, 16384.0);
        double dy = std::clamp(static_cast<double>(dyF), -16384.0, 16384.0);
        callRdVoid(conn, rdPath, "NotifyPointerMotionRelative", g_variant_new("(dd)", dx, dy));
    }

    uint16_t raw = static_cast<uint16_t>(btnAndWheel);
    if ((raw & RelMouse::HAS_BTN_MASK) != 0) {
        uint8_t nextMask = static_cast<uint8_t>(raw & RelMouse::BTN_MASK);
        uint8_t diff = 0;
        {
            std::lock_guard<std::mutex> ilk(inputMu_);
            diff = static_cast<uint8_t>(relBtnMask_ ^ nextMask);
            relBtnMask_ = nextMask;
        }
        static constexpr std::pair<uint8_t, int> kBtns[5] = {
            {0x01, BTN_LEFT}, {0x02, BTN_RIGHT}, {0x04, BTN_MIDDLE}, {0x08, BTN_SIDE}, {0x10, BTN_EXTRA}
        };
        for (const auto& [bit, code] : kBtns) {
            if (diff & bit) {
                callRdVoid(conn, rdPath, "NotifyPointerButton", g_variant_new("(ib)", code, (nextMask & bit) ? TRUE : FALSE));
            }
        }
    }

    int8_t wheelSteps = static_cast<int8_t>((raw >> 8) & 0xFF);
    if (wheelSteps != 0) {
        uint32_t axis = (raw & RelMouse::HWHEEL_FLAG) ? 1 : 0;
        callRdVoid(conn, rdPath, "NotifyPointerAxisDiscrete", g_variant_new("(ui)", axis, static_cast<int32_t>(-wheelSteps)));
    }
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

void MutterDisplayManager::injectTouch(uint64_t sessionId, const std::string& monitorId, uint16_t cmd, int16_t rawParam, float normX, float normY) {
    const uint16_t baseCmd = cmd & 0x00FF;
    if (!supportsTouch_) {
        if (baseCmd == KdiCmd::TOUCH_DOWN) {
            bool already = false;
            {
                std::lock_guard<std::mutex> ilk(inputMu_);
                already = touchFallbackActive_;
                touchFallbackActive_ = true;
            }
            if (!already) injectMouseButton(monitorId, 1, true, normX, normY);
        } else if (baseCmd == KdiCmd::TOUCH_MOVE) {
            injectMouseMove(monitorId, normX, normY);
        } else {
            bool was = false;
            {
                std::lock_guard<std::mutex> ilk(inputMu_);
                was = touchFallbackActive_;
                touchFallbackActive_ = false;
            }
            if (was) injectMouseButton(monitorId, 1, false, normX, normY);
        }
        return;
    }

    if (baseCmd == KdiCmd::TOUCH_CANCEL && rawParam < 0) {
        cancelTouchSession(sessionId);
        return;
    }

    uint8_t clientSlot = static_cast<uint8_t>(static_cast<uint16_t>(rawParam) & 0xFF);
    uint64_t key = (sessionId << 8) | clientSlot;

    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn || rdPath.empty()) return;

    if (baseCmd == KdiCmd::TOUCH_DOWN) {
        auto tgt = getOrRefreshInputTarget(monitorId);
        if (tgt.streamPath.empty()) return;
        if (!tgt.calibrated && tgt.scale > 1.01 && (normX > 0.5f || normY > 0.5f)) {
            probePointerMotionSync(monitorId, normX, normY);
            tgt = getOrRefreshInputTarget(monitorId);
            if (tgt.streamPath.empty()) return;
        }
        uint32_t mSlot = 0;
        {
            std::lock_guard<std::mutex> ilk(inputMu_);
            auto it = activeTouchSlots_.find(key);
            if (it != activeTouchSlots_.end()) {
                mSlot = it->second;
            } else {
                mSlot = nextTouchSlot_++;
                activeTouchSlots_[key] = mSlot;
            }
        }
        auto [x, y] = mapNormToStreamCoords(tgt, normX, normY);
        callRdVoid(conn, rdPath, "NotifyTouchDown", g_variant_new("(sudd)", tgt.streamPath.c_str(), mSlot, x, y));
    } else if (baseCmd == KdiCmd::TOUCH_MOVE) {
        uint32_t mSlot = 0;
        {
            std::lock_guard<std::mutex> ilk(inputMu_);
            auto it = activeTouchSlots_.find(key);
            if (it == activeTouchSlots_.end()) return;
            mSlot = it->second;
        }
        auto tgt = getOrRefreshInputTarget(monitorId);
        if (tgt.streamPath.empty()) return;
        auto [x, y] = mapNormToStreamCoords(tgt, normX, normY);
        callRdVoid(conn, rdPath, "NotifyTouchMotion", g_variant_new("(sudd)", tgt.streamPath.c_str(), mSlot, x, y));
    } else {
        uint32_t mSlot = 0;
        bool found = false;
        {
            std::lock_guard<std::mutex> ilk(inputMu_);
            if (auto it = activeTouchSlots_.find(key); it != activeTouchSlots_.end()) {
                mSlot = it->second;
                activeTouchSlots_.erase(it);
                found = true;
            }
        }
        if (found) callRdVoid(conn, rdPath, "NotifyTouchUp", g_variant_new("(u)", mSlot));
    }
}

void MutterDisplayManager::cancelTouchSession(uint64_t sessionId) {
    std::vector<uint32_t> slots;
    {
        std::lock_guard<std::mutex> ilk(inputMu_);
        for (auto it = activeTouchSlots_.begin(); it != activeTouchSlots_.end(); ) {
            if ((it->first >> 8) == sessionId) {
                slots.push_back(it->second);
                it = activeTouchSlots_.erase(it);
            } else {
                ++it;
            }
        }
    }
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn || rdPath.empty()) return;
    for (uint32_t s : slots) callRdVoid(conn, rdPath, "NotifyTouchUp", g_variant_new("(u)", s));
}

void MutterDisplayManager::injectKeyVk(uint16_t winVk, bool isDown, uint16_t rawScanCode) {
    if (winVk == 0xF3 || winVk == 0xF4 || winVk == 0x19 || (rawScanCode == 0x29 && winVk >= 0xF0)) {
        if (!isDown) return;
        GDBusConnection* conn = nullptr;
        std::string rdPath;
        {
            std::lock_guard<std::mutex> lk(mu_);
            conn = static_cast<GDBusConnection*>(dbusConn_);
            rdPath = rdSessionPath_;
        }
        callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(KEY_ZENKAKUHANKAKU), TRUE));
        callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(KEY_ZENKAKUHANKAKU), FALSE));
        releaseDeckLatchedIfAny();
        return;
    }
    int evKey = mapWindowsVkToEvdev(winVk, rawScanCode);
    if (evKey < 0) return;
    std::vector<int> metasToRelease;
    if (evKey == KEY_ESC && isDown) {
        std::lock_guard<std::mutex> ilk(inputMu_);
        for (int metaKey : {KEY_LEFTMETA, KEY_RIGHTMETA}) {
            auto it = std::find(heldKeycodes_.begin(), heldKeycodes_.end(), metaKey);
            if (it != heldKeycodes_.end()) {
                metasToRelease.push_back(metaKey);
                heldKeycodes_.erase(it);
            }
        }
        if (((deckLatchedMods_ | deckLockedMods_) & ProtoV2::MOD_WIN) != 0) {
            int k = deckModToEvdev(ProtoV2::MOD_WIN);
            if (k > 0 && std::find(metasToRelease.begin(), metasToRelease.end(), k) == metasToRelease.end()) {
                metasToRelease.push_back(k);
            }
            deckLatchedMods_ &= static_cast<uint8_t>(~ProtoV2::MOD_WIN);
            deckLockedMods_ &= static_cast<uint8_t>(~ProtoV2::MOD_WIN);
        }
    }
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
    if (!metasToRelease.empty()) {
        for (int metaKey : metasToRelease) {
            callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(metaKey), FALSE));
        }
        HostLogger::shared().info("[input] Released Super before Escape to prevent Mutter restore-shortcuts session termination");
    }
    callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(evKey), isDown ? TRUE : FALSE));
    if (!isDown && evKey != KEY_LEFTCTRL && evKey != KEY_RIGHTCTRL &&
        evKey != KEY_LEFTSHIFT && evKey != KEY_RIGHTSHIFT &&
        evKey != KEY_LEFTALT && evKey != KEY_RIGHTALT &&
        evKey != KEY_LEFTMETA && evKey != KEY_RIGHTMETA) {
        releaseDeckLatchedIfAny();
    }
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
    releaseDeckLatchedIfAny();
}

void MutterDisplayManager::applyDeckState(uint8_t latchedMods, uint8_t lockedMods) {
    uint8_t prevEff = 0, nextEff = 0;
    {
        std::lock_guard<std::mutex> ilk(inputMu_);
        prevEff = static_cast<uint8_t>((deckLatchedMods_ | deckLockedMods_) & 0x0F);
        deckLatchedMods_ = latchedMods & 0x0F;
        deckLockedMods_ = lockedMods & 0x0F;
        nextEff = static_cast<uint8_t>((deckLatchedMods_ | deckLockedMods_) & 0x0F);
    }
    uint8_t diff = prevEff ^ nextEff;
    if (!diff) return;
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    for (uint8_t bit : {ProtoV2::MOD_CTRL, ProtoV2::MOD_SHIFT, ProtoV2::MOD_ALT, ProtoV2::MOD_WIN}) {
        if (diff & bit) {
            int k = deckModToEvdev(bit);
            if (k > 0) callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(k), (nextEff & bit) ? TRUE : FALSE));
        }
    }
}

void MutterDisplayManager::releaseDeckLatchedIfAny() {
    uint8_t latched = 0, locked = 0;
    {
        std::lock_guard<std::mutex> ilk(inputMu_);
        if (deckLatchedMods_ == 0) return;
        latched = deckLatchedMods_;
        locked = deckLockedMods_;
        deckLatchedMods_ = 0;
    }
    uint8_t toRelease = latched & static_cast<uint8_t>(~locked);
    if (!toRelease) return;
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    for (uint8_t bit : {ProtoV2::MOD_CTRL, ProtoV2::MOD_SHIFT, ProtoV2::MOD_ALT, ProtoV2::MOD_WIN}) {
        if (toRelease & bit) {
            int k = deckModToEvdev(bit);
            if (k > 0) callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(k), FALSE));
        }
    }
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
    uint8_t relMask = 0, deckMask = 0;
    std::vector<int> keys;
    std::vector<uint32_t> tSlots;
    {
        std::lock_guard<std::mutex> ilk(inputMu_);
        l = leftDown_; r = rightDown_; m = middleDown_;
        relMask = relBtnMask_;
        deckMask = deckLatchedMods_ | deckLockedMods_;
        leftDown_ = rightDown_ = middleDown_ = touchFallbackActive_ = false;
        relBtnMask_ = deckLatchedMods_ = deckLockedMods_ = 0;
        keys.swap(heldKeycodes_);
        for (const auto& kv : activeTouchSlots_) tSlots.push_back(kv.second);
        activeTouchSlots_.clear();
    }
    GDBusConnection* conn = nullptr;
    std::string rdPath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        conn = static_cast<GDBusConnection*>(dbusConn_);
        rdPath = rdSessionPath_;
    }
    if (!conn || rdPath.empty()) return;
    if (l || (relMask & 0x01)) callRdVoid(conn, rdPath, "NotifyPointerButton", g_variant_new("(ib)", BTN_LEFT, FALSE));
    if (r || (relMask & 0x02)) callRdVoid(conn, rdPath, "NotifyPointerButton", g_variant_new("(ib)", BTN_RIGHT, FALSE));
    if (m || (relMask & 0x04)) callRdVoid(conn, rdPath, "NotifyPointerButton", g_variant_new("(ib)", BTN_MIDDLE, FALSE));
    if (relMask & 0x08) callRdVoid(conn, rdPath, "NotifyPointerButton", g_variant_new("(ib)", BTN_SIDE, FALSE));
    if (relMask & 0x10) callRdVoid(conn, rdPath, "NotifyPointerButton", g_variant_new("(ib)", BTN_EXTRA, FALSE));
    for (uint32_t s : tSlots) callRdVoid(conn, rdPath, "NotifyTouchUp", g_variant_new("(u)", s));
    for (int k : keys) callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(k), FALSE));
    for (uint8_t bit : {ProtoV2::MOD_CTRL, ProtoV2::MOD_SHIFT, ProtoV2::MOD_ALT, ProtoV2::MOD_WIN}) {
        if (deckMask & bit) {
            int k = deckModToEvdev(bit);
            if (k > 0) callRdVoid(conn, rdPath, "NotifyKeyboardKeycode", g_variant_new("(ub)", static_cast<uint32_t>(k), FALSE));
        }
    }
}

} // namespace d2x
