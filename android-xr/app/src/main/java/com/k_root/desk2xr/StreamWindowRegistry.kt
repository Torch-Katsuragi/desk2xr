package com.k_root.desk2xr

import android.app.ActivityManager
import android.app.KeyguardManager
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.os.SystemClock
import android.view.InputDevice
import android.view.KeyEvent
import java.lang.ref.WeakReference
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.atomic.AtomicLong

object StreamWindowRegistry {
    data class HostDeckState(
        val latched: Int = 0,
        val locked: Int = 0,
        val altTab: Boolean = false,
    )

    private data class PendingLaunch(val seq: Long, val timeMs: Long)

    private val active = ConcurrentHashMap<String, WeakReference<StreamPanelSession>>()
    private val pendingLaunches = ConcurrentHashMap<String, PendingLaunch>()
    private val hostDeckStates = ConcurrentHashMap<String, HostDeckState>()
    private val deckListeners = CopyOnWriteArraySet<(String, HostDeckState) -> Unit>()
    private val nextLaunchSeq = AtomicLong(1L)
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val mainHandler = Handler(Looper.getMainLooper())
    private const val LAUNCH_GRACE_MS = 6500L

    @Volatile
    private var lastInteractedUri: String = ""

    @Volatile
    private var activeMouseDragRef: WeakReference<StreamPanelSession>? = null

    private val startedLaunchers = CopyOnWriteArraySet<Int>()

    @Volatile
    var isLauncherStarted: Boolean = false
        private set

    fun setLauncherStarted(started: Boolean, context: Context? = null) {
        val launcherAct = context as? LauncherActivity
        if (launcherAct != null) {
            val id = System.identityHashCode(launcherAct)
            if (started) {
                startedLaunchers.add(id)
            } else {
                startedLaunchers.remove(id)
            }
            isLauncherStarted = startedLaunchers.isNotEmpty()
        } else {
            if (!started) {
                startedLaunchers.clear()
            }
            isLauncherStarted = started
        }
        if (started && context != null) {
            val appContext = context.applicationContext
            mainHandler.postDelayed({
                if (isLauncherStarted) {
                    purgeEvictedStreams(appContext)
                }
            }, 320L)
        }
    }

    fun isDeviceInteractiveAndUnlocked(context: Context): Boolean {
        val pm = context.getSystemService(PowerManager::class.java)
        val km = context.getSystemService(KeyguardManager::class.java)
        val interactive = pm == null || pm.isInteractive
        val unlocked = km == null || !km.isKeyguardLocked
        return interactive && unlocked
    }

    fun isAppTaskVisible(context: Context, targetTaskId: Int): Boolean {
        if (targetTaskId <= 0) return false
        val am = context.getSystemService(ActivityManager::class.java) ?: return false
        for (task in am.appTasks) {
            val info = try {
                task.taskInfo
            } catch (_: Exception) {
                null
            } ?: continue
            if (info.taskId == targetTaskId) {
                return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S_V2) {
                    info.isVisible
                } else {
                    false
                }
            }
        }
        return false
    }

    fun hasAnyStartedDesk2XrWindow(exclude: StreamPanelSession? = null): Boolean {
        if (isLauncherStarted) return true
        return active.values.any { ref ->
            val a = ref.get()
            a != null && a !== exclude && isAlive(a) && a.isActivityStarted
        }
    }

    fun shouldAutoCloseStoppedStream(activity: StreamPanelSession): Boolean {
        if (activity.isEmbeddedInFullSpacePanel) return false
        if (!isAlive(activity) || activity.isActivityStarted || activity.isChangingConfigurations) {
            return false
        }
        if (!isDeviceInteractiveAndUnlocked(activity.hostActivity)) return false
        if (isAppTaskVisible(activity.hostActivity, activity.taskId)) return false
        return hasAnyStartedDesk2XrWindow(exclude = activity)
    }

    fun purgeEvictedStreams(context: Context) {
        purgeZombieTasks(context)
        if (!isLauncherStarted || !isDeviceInteractiveAndUnlocked(context)) return
        val nowMs = System.currentTimeMillis()
        val nowUptime = SystemClock.uptimeMillis()
        val toClose = HashSet<String>()

        for ((uriStr, ref) in active.entries) {
            if (isPendingLaunch(uriStr, nowMs)) continue
            val act = ref.get()
            if (act == null || !isAlive(act)) {
                toClose.add(uriStr)
            } else if (
                !act.isEmbeddedInFullSpacePanel &&
                !act.isActivityStarted &&
                !act.isChangingConfigurations &&
                act.stoppedAtUptimeMs > 0L &&
                (nowUptime - act.stoppedAtUptimeMs) >= 250L &&
                !isAppTaskVisible(context, act.taskId)
            ) {
                toClose.add(uriStr)
            }
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S_V2) {
            val am = context.getSystemService(ActivityManager::class.java)
            if (am != null) {
                for (task in am.appTasks) {
                    val info = try {
                        task.taskInfo
                    } catch (_: Exception) {
                        null
                    } ?: continue
                    if (!isStreamTask(info) || info.isVisible) continue
                    val rawUri = info.baseIntent?.data
                    val uriStr = rawUri?.buildUpon()?.clearQuery()?.build()?.toString().orEmpty()
                    if (uriStr.isNotEmpty() && !isPendingLaunch(uriStr, nowMs)) {
                        val live = active[uriStr]?.get()
                        if (
                            live == null ||
                            !isAlive(live) ||
                            (
                                !live.isActivityStarted &&
                                    !live.isChangingConfigurations &&
                                    live.stoppedAtUptimeMs > 0L &&
                                    (nowUptime - live.stoppedAtUptimeMs) >= 250L
                                )
                        ) {
                            toClose.add(uriStr)
                        }
                    }
                }
            }
        }

        for (u in toClose) {
            android.util.Log.i("Desk2XR", "Purging evicted/minimized XR stream window: $u")
            close(context, Uri.parse(u))
        }
    }

    @Volatile
    var onSourceInvalidated: ((String) -> Unit)? = null

    fun notifySourceInvalidated(hostKey: String) {
        val cb = onSourceInvalidated ?: return
        mainHandler.post { cb.invoke(hostKey) }
    }

    fun clearInteractedStreamFocus() {
        notifyNonStreamWindowFocused()
    }

    fun notifyNonStreamWindowFocused() {
        lastInteractedUri = ""
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act)) {
                mainHandler.post {
                    if (isAlive(act)) {
                        act.pushWindowFocusState(forceUnfocused = true)
                    }
                }
            }
        }
    }

    fun notifyStreamWindowInteracted(target: StreamPanelSession, uriStr: String) {
        if (uriStr.isNotEmpty()) {
            lastInteractedUri = uriStr
        }
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (act !== target && isAlive(act) && act.isEffectiveWindowFocused) {
                mainHandler.post {
                    if (isAlive(act)) {
                        act.pushWindowFocusState(forceUnfocused = true)
                    }
                }
            }
        }
    }

    fun buildUri(hostKey: String, type: String, id: String): Uri =
        Uri.parse("desk2xr://stream/${Uri.encode(hostKey)}/$type/${Uri.encode(id)}")

    fun extractHostKey(uri: Uri?): String {
        if (uri?.scheme != "desk2xr" || uri.authority != "stream") return ""
        return uri.pathSegments.firstOrNull() ?: ""
    }

    private fun matchesUriOrAct(keyStr: String, act: StreamPanelSession?, targetHostKey: String): Boolean {
        if (targetHostKey.isEmpty()) return false
        val hKey = extractHostKey(try { Uri.parse(keyStr) } catch (_: Exception) { null })
        if (hKey.isNotEmpty()) return hKey == targetHostKey
        return act != null && act.matchesHostKey(targetHostKey)
    }

    private fun isMonitorUri(keyStr: String, act: StreamPanelSession?): Boolean {
        val uri = try { Uri.parse(keyStr) } catch (_: Exception) { null }
        if (uri?.scheme == "desk2xr" && uri.authority == "stream") {
            return uri.pathSegments.getOrNull(1) == "monitor"
        }
        return act?.isMonitorStream() == true
    }

    fun openMonitorCountForHost(hostKey: String): Int {
        if (hostKey.isEmpty()) return 0
        val keys = HashSet<String>()
        val now = System.currentTimeMillis()
        for ((k, ref) in active.entries) {
            val act = ref.get()
            if (isAlive(act) && matchesUriOrAct(k, act, hostKey) && isMonitorUri(k, act)) {
                keys.add(k)
            }
        }
        for ((k, p) in pendingLaunches.entries) {
            if (now - p.timeMs <= LAUNCH_GRACE_MS && matchesUriOrAct(k, null, hostKey) && isMonitorUri(k, null)) {
                keys.add(k)
            }
        }
        return keys.size
    }

    fun notifyHostMonitorLayoutUpdated(hostKey: String, monitors: List<MonitorItem>) {
        if (hostKey.isEmpty() || monitors.isEmpty()) return
        FullSpaceSessionController.onHostMonitorTopologyUpdated(hostKey, monitors)
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act) && act.matchesHostKey(hostKey) && act.isMonitorStream()) {
                mainHandler.post {
                    if (isAlive(act)) {
                        act.updateOverlayMonitorLayout(monitors)
                    }
                }
            }
        }
    }

    fun notifyStreamSettingsChanged(hostKey: String, newCodec: String, newBitrateMbps: Int) {
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act) && (hostKey.isEmpty() || act.matchesHostKey(hostKey))) {
                mainHandler.post {
                    if (isAlive(act)) {
                        act.onStreamQualityUpdated(newCodec, newBitrateMbps)
                    }
                }
            }
        }
    }

    fun openMonitorIdsForHost(hostKey: String): List<String> {
        if (hostKey.isEmpty()) return emptyList()
        val ids = LinkedHashSet<String>()
        val now = System.currentTimeMillis()
        for ((k, ref) in active.entries) {
            val act = ref.get()
            if (isAlive(act) && matchesUriOrAct(k, act, hostKey)) {
                val u = try { Uri.parse(k) } catch (_: Exception) { null }
                val segs = u?.pathSegments.orEmpty()
                if (segs.size >= 3 && segs[1] == "monitor" && segs[2].isNotEmpty()) {
                    ids.add(segs[2])
                }
            }
        }
        for ((k, p) in pendingLaunches.entries) {
            if (now - p.timeMs <= LAUNCH_GRACE_MS && matchesUriOrAct(k, null, hostKey)) {
                val u = try { Uri.parse(k) } catch (_: Exception) { null }
                val segs = u?.pathSegments.orEmpty()
                if (segs.size >= 3 && segs[1] == "monitor" && segs[2].isNotEmpty()) {
                    ids.add(segs[2])
                }
            }
        }
        return ids.toList().sorted()
    }

    fun openCountForHost(hostKey: String): Int {
        if (hostKey.isEmpty()) return 0
        val keys = HashSet<String>()
        val now = System.currentTimeMillis()
        for ((k, ref) in active.entries) {
            val act = ref.get()
            if (isAlive(act) && matchesUriOrAct(k, act, hostKey)) {
                keys.add(k)
            }
        }
        for ((k, p) in pendingLaunches.entries) {
            if (now - p.timeMs <= LAUNCH_GRACE_MS && matchesUriOrAct(k, null, hostKey)) {
                keys.add(k)
            }
        }
        return keys.size
    }

    fun activeHostKeys(): Set<String> {
        val result = LinkedHashSet<String>()
        val now = System.currentTimeMillis()
        for ((k, ref) in active.entries) {
            val act = ref.get()
            if (isAlive(act)) {
                val h = extractHostKey(try { Uri.parse(k) } catch (_: Exception) { null })
                    .ifEmpty { act?.hostKeyForRegistry().orEmpty() }
                if (h.isNotEmpty()) result.add(h)
            }
        }
        for ((k, p) in pendingLaunches.entries) {
            if (now - p.timeMs <= LAUNCH_GRACE_MS) {
                val h = extractHostKey(try { Uri.parse(k) } catch (_: Exception) { null })
                if (h.isNotEmpty()) result.add(h)
            }
        }
        return result
    }

    fun notifyMultiPcBorderChanged() {
        notifyListeners()
    }

    fun broadcastWinHInterceptSetting(enabled: Boolean) {
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act)) {
                act.enqueueWinHInterceptControl(enabled)
                mainHandler.post {
                    if (isAlive(act)) {
                        act.refreshQuickDeckVoiceState()
                    }
                }
            }
        }
    }

    fun activeHostEndpoints(): List<ClipboardSyncCoordinator.SyncHostEndpoint> {
        val byKey = LinkedHashMap<String, ClipboardSyncCoordinator.SyncHostEndpoint>()
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (!isAlive(act)) continue
            val ep = act.getSyncEndpointSnapshot() ?: continue
            val existing = byKey[ep.hostKey]
            if (existing == null || (ep.ip == "127.0.0.1" && existing.ip != "127.0.0.1")) {
                byKey[ep.hostKey] = ep
            }
        }
        return ArrayList(byKey.values)
    }

    fun addListener(listener: () -> Unit) {
        listeners.add(listener)
    }

    fun removeListener(listener: () -> Unit) {
        listeners.remove(listener)
    }

    private fun notifyListeners() {
        mainHandler.post {
            for (l in listeners) {
                l.invoke()
            }
        }
    }

    fun markLaunching(uri: Uri): Long {
        val seq = nextLaunchSeq.getAndIncrement()
        pendingLaunches[uri.toString()] = PendingLaunch(seq, System.currentTimeMillis())
        return seq
    }

    fun notifyTransportChanged(hostKey: String, newIp: String, newToken: String, isUsbWired: Boolean = false) {
        if (hostKey.isEmpty() || newIp.isEmpty()) return
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act) && act.matchesHostKey(hostKey)) {
                act.onTransportUpdated(newIp, newToken, isUsbWired)
            }
        }
    }

    fun register(uriStr: String, activity: StreamPanelSession, launchSeq: Long = 0L) {
        if (uriStr.isEmpty()) return
        val curPend = pendingLaunches[uriStr]
        if (curPend != null && (launchSeq == 0L || curPend.seq <= launchSeq)) {
            pendingLaunches.remove(uriStr, curPend)
        }
        val prev = active.put(uriStr, WeakReference(activity))?.get()
        if (prev != null && prev !== activity && prev.isAlive) {
            mainHandler.post {
                try {
                    finishStreamSession(prev)
                } catch (_: Exception) {
                }
            }
        }
        notifyListeners()
    }

    fun setActiveMouseDragStream(activity: StreamPanelSession) {
        activeMouseDragRef = WeakReference(activity)
    }

    fun clearActiveMouseDragStream(activity: StreamPanelSession) {
        val cur = activeMouseDragRef?.get()
        if (cur == null || cur === activity) {
            activeMouseDragRef = null
        }
    }

    fun dispatchActiveDragMouseDelta(dx: Int, dy: Int) {
        val act = activeMouseDragRef?.get() ?: return
        if (isAlive(act)) {
            act.onRawMouseDragDelta(dx, dy)
        } else {
            activeMouseDragRef = null
        }
    }

    fun unregister(uriStr: String, activity: StreamPanelSession) {
        if (uriStr.isEmpty()) return
        clearActiveMouseDragStream(activity)
        if (lastInteractedUri == uriStr) {
            lastInteractedUri = ""
        }
        val cur = active[uriStr]?.get()
        if (cur == null || cur === activity) {
            active.remove(uriStr)
        }
        notifyListeners()
    }

    private fun isAlive(activity: StreamPanelSession?): Boolean {
        return activity != null && activity.isAlive
    }

    private fun isPendingLaunch(key: String, now: Long = System.currentTimeMillis()): Boolean {
        val p = pendingLaunches[key] ?: return false
        if (now - p.timeMs <= LAUNCH_GRACE_MS) return true
        pendingLaunches.remove(key, p)
        return false
    }

    private fun finishStreamSession(act: StreamPanelSession) {
        act.closeSelfWindow()
    }

    fun listActiveActivities(): List<StreamPanelSession> {
        val out = ArrayList<StreamPanelSession>()
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act)) {
                out.add(act)
            }
        }
        return out
    }

    fun snapshotOpenStreamSpecs(): List<FullSpaceStreamSpec> {
        val out = ArrayList<FullSpaceStreamSpec>()
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act)) {
                out.add(act.buildSnapshotSpec())
            }
        }
        return out
    }

    private fun isStreamTask(info: ActivityManager.RecentTaskInfo): Boolean {
        val launcherCls = LauncherActivity::class.java.name
        val baseCls = info.baseIntent?.component?.className
        if (baseCls == launcherCls) return false
        val cls = StreamWindowActivity::class.java.name
        if (baseCls == cls) return true
        val data = info.baseIntent?.data
        if (data?.scheme == "desk2xr" && data.authority == "stream") return true
        return false
    }

    fun getSession(uri: Uri): StreamPanelSession? {
        val act = active[uri.toString()]?.get()
        return if (isAlive(act)) act else null
    }

    fun getActivity(uri: Uri): StreamPanelSession? = getSession(uri)

    fun firstAliveActivity(): StreamWindowActivity? =
        active.values.asSequence().mapNotNull { it.get() }.firstOrNull { isAlive(it) && !it.isFullSpacePanel }?.ownerHomeActivity

    fun preferredAudioActivityForHost(hostKey: String, primaryMonitorId: String = ""): StreamWindowActivity? {
        if (hostKey.isEmpty()) return null
        val hostActs = active.entries.asSequence()
            .mapNotNull { (uri, ref) ->
                val act = ref.get()
                if (isAlive(act) && act != null && !act.isFullSpacePanel && act.matchesHostKey(hostKey)) uri to act else null
            }
            .toList()
        if (hostActs.isEmpty()) return null

        val monitors = hostActs.filter { it.second.isMonitorStream() }
        if (monitors.isNotEmpty()) {
            if (primaryMonitorId.isNotEmpty()) {
                monitors.firstOrNull { it.second.sourceIdForRegistry() == primaryMonitorId }
                    ?.let { return it.second.ownerHomeActivity }
            }
            monitors.firstOrNull { it.second.isPrimaryMonitor() }
                ?.let { return it.second.ownerHomeActivity }
            val prefUri = lastInteractedUri
            if (prefUri.isNotEmpty()) {
                monitors.firstOrNull { it.first == prefUri }
                    ?.let { return it.second.ownerHomeActivity }
            }
            return monitors.first().second.ownerHomeActivity
        }
        return hostActs.first().second.ownerHomeActivity
    }

    fun findFocusedRemoteStream(excludeHostKey: String): StreamPanelSession? {
        if (PcKeyboardBridge.isExternalEditorActiveNow()) return null
        val prefUri = lastInteractedUri
        if (prefUri.isNotEmpty()) {
            val preferred = active[prefUri]?.get()
            if (isAlive(preferred) && preferred!!.isEligibleForKeyboardInput()) {
                return if (excludeHostKey.isNotEmpty() && preferred.matchesHostKey(excludeHostKey)) {
                    null
                } else {
                    preferred
                }
            }
        }
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (!isAlive(act)) continue
            if (excludeHostKey.isNotEmpty() && act.matchesHostKey(excludeHostKey)) continue
            if (act.isEffectiveWindowFocused) {
                return act
            }
        }
        return null
    }

    fun closeAllSettingsOverlays() {
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act)) {
                mainHandler.post { act.hideSettingsOverlay() }
            }
        }
    }

    fun isOpen(context: Context, uri: Uri): Boolean {
        val key = uri.toString()
        val ref = active[key]?.get()
        if (isAlive(ref)) {
            return true
        }
        return isPendingLaunch(key)
    }

    fun close(context: Context, uri: Uri): Boolean {
        val key = uri.toString()
        pendingLaunches.remove(key)
        var closed = false
        if (FullSpaceSessionController.hasPanel(key)) {
            FullSpaceSessionController.disposePanelOnly(key)
            closed = true
        }
        val ref = active.remove(key)?.get()
        if (ref != null && isAlive(ref)) {
            closed = true
            mainHandler.post {
                try {
                    finishStreamSession(ref)
                } catch (_: Exception) {
                }
            }
        }
        val am = context.getSystemService(ActivityManager::class.java)
        if (am != null) {
            for (task in am.appTasks) {
                val info = try {
                    task.taskInfo
                } catch (_: Exception) {
                    null
                } ?: continue
                if (info.baseIntent?.component?.className == LauncherActivity::class.java.name) continue
                if (info.baseIntent?.data == uri) {
                    try {
                        task.finishAndRemoveTask()
                        closed = true
                    } catch (_: Exception) {
                    }
                }
            }
        }
        notifyListeners()
        return closed
    }

    fun purgeZombieTasks(context: Context) {
        val now = System.currentTimeMillis()
        for (entry in active.entries) {
            if (!isAlive(entry.value.get())) {
                active.remove(entry.key, entry.value)
            }
        }
        for (entry in pendingLaunches.entries) {
            if (now - entry.value.timeMs > LAUNCH_GRACE_MS + 500L) {
                pendingLaunches.remove(entry.key, entry.value)
            }
        }
        val am = context.getSystemService(ActivityManager::class.java) ?: return
        var removedAny = false
        for (task in am.appTasks) {
            val info = try {
                task.taskInfo
            } catch (_: Exception) {
                null
            } ?: continue
            if (!isStreamTask(info)) continue
            val rawUri = info.baseIntent?.data
            val uriStr = rawUri?.buildUpon()?.clearQuery()?.build()?.toString() ?: ""
            val hasLive = uriStr.isNotEmpty() && isAlive(active[uriStr]?.get())
            val launching = uriStr.isNotEmpty() && isPendingLaunch(uriStr, now)
            if (!hasLive && !launching) {
                try {
                    task.finishAndRemoveTask()
                    removedAny = true
                } catch (_: Exception) {
                }
            }
        }
        if (removedAny) {
            notifyListeners()
        }
    }

    fun reconcileWithSources(context: Context, currentHostKey: String, res: SourcesResult) {
        purgeZombieTasks(context)
        if (currentHostKey.isEmpty()) return
        val validUris = HashSet<String>()
        for (m in res.monitors) {
            validUris.add(buildUri(currentHostKey, "monitor", m.id).toString())
        }
        for (w in res.windows) {
            validUris.add(buildUri(currentHostKey, "window", w.id).toString())
        }

        val toClose = HashSet<String>()
        for ((uriStr, ref) in active.entries) {
            val act = ref.get()
            if (matchesUriOrAct(uriStr, act, currentHostKey) && uriStr !in validUris) {
                toClose.add(uriStr)
            }
        }
        for (uriStr in toClose) {
            close(context, Uri.parse(uriStr))
        }

        val am = context.getSystemService(ActivityManager::class.java) ?: return
        val now = System.currentTimeMillis()
        for (task in am.appTasks) {
            val info = try {
                task.taskInfo
            } catch (_: Exception) {
                null
            } ?: continue
            if (!isStreamTask(info)) continue
            val rawUri = info.baseIntent?.data
            val taskHost = extractHostKey(rawUri)
            val uriStr = rawUri?.buildUpon()?.clearQuery()?.build()?.toString() ?: ""
            if (uriStr.isEmpty()) {
                try {
                    task.finishAndRemoveTask()
                } catch (_: Exception) {
                }
            } else if (taskHost == currentHostKey && uriStr !in validUris && !isPendingLaunch(uriStr, now)) {
                try {
                    task.finishAndRemoveTask()
                } catch (_: Exception) {
                }
            }
        }
    }

    fun closeAllForHost(context: Context, targetHostKey: String) {
        if (targetHostKey.isEmpty()) return
        for ((k, _) in pendingLaunches.entries) {
            if (matchesUriOrAct(k, null, targetHostKey)) {
                pendingLaunches.remove(k)
            }
        }
        val toFinish = ArrayList<StreamPanelSession>()
        for ((k, ref) in active.entries) {
            val act = ref.get()
            if (matchesUriOrAct(k, act, targetHostKey)) {
                active.remove(k, ref)
                if (isAlive(act) && act != null) {
                    toFinish.add(act)
                }
            }
        }
        for (act in toFinish) {
            mainHandler.post {
                try {
                    finishStreamSession(act)
                } catch (_: Exception) {
                }
            }
        }
        val am = context.getSystemService(ActivityManager::class.java)
        if (am != null) {
            for (task in am.appTasks) {
                val info = try {
                    task.taskInfo
                } catch (_: Exception) {
                    null
                } ?: continue
                if (!isStreamTask(info)) continue
                val hKey = extractHostKey(info.baseIntent?.data)
                if (hKey == targetHostKey) {
                    try {
                        task.finishAndRemoveTask()
                    } catch (_: Exception) {
                    }
                }
            }
        }
        notifyListeners()
    }

    fun closeAll(context: Context) {
        pendingLaunches.clear()
        val snapshot = active.values.mapNotNull { it.get() }
        active.clear()
        for (act in snapshot) {
            if (isAlive(act)) {
                mainHandler.post {
                    try {
                        finishStreamSession(act)
                    } catch (_: Exception) {
                    }
                }
            }
        }
        val am = context.getSystemService(ActivityManager::class.java)
        if (am != null) {
            for (task in am.appTasks) {
                val info = try {
                    task.taskInfo
                } catch (_: Exception) {
                    null
                } ?: continue
                if (isStreamTask(info)) {
                    try {
                        task.finishAndRemoveTask()
                    } catch (_: Exception) {
                    }
                }
            }
        }
        notifyListeners()
    }

    fun getHostDeckState(hostKey: String): HostDeckState =
        if (hostKey.isEmpty()) HostDeckState() else (hostDeckStates[hostKey] ?: HostDeckState())

    fun setHostDeckState(hostKey: String, state: HostDeckState) {
        if (hostKey.isEmpty()) return
        val clamped = HostDeckState(
            latched = state.latched and 0x0F,
            locked = (state.locked and state.latched) and 0x0F,
            altTab = state.altTab
        )
        hostDeckStates[hostKey] = clamped
        for (l in deckListeners) {
            mainHandler.post { l(hostKey, clamped) }
        }
    }

    fun consumeOneShotForHost(hostKey: String) {
        if (hostKey.isEmpty()) return
        val cur = hostDeckStates[hostKey] ?: return
        val nextLatched = cur.latched and cur.locked
        if (nextLatched == cur.latched && !cur.altTab) return
        setHostDeckState(hostKey, HostDeckState(nextLatched, cur.locked, false))
    }

    fun clearHostDeckStateIfNoWindows(hostKey: String) {
        if (hostKey.isEmpty()) return
        val anyLeft = active.entries.any { (uri, ref) ->
            val a = ref.get()
            a != null && isAlive(a) && (extractHostKey(android.net.Uri.parse(uri)) == hostKey || a.hostKeyForRegistry() == hostKey)
        }
        if (!anyLeft) {
            hostDeckStates.remove(hostKey)
            for (l in deckListeners) {
                mainHandler.post { l(hostKey, HostDeckState()) }
            }
        }
    }

    fun addDeckListener(listener: (String, HostDeckState) -> Unit) {
        deckListeners.add(listener)
    }

    fun removeDeckListener(listener: (String, HostDeckState) -> Unit) {
        deckListeners.remove(listener)
    }

    fun routeExternalHardwareKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_BACK ||
            event.keyCode == KeyEvent.KEYCODE_HOME ||
            event.keyCode == KeyEvent.KEYCODE_APP_SWITCH ||
            event.keyCode == KeyEvent.KEYCODE_VOLUME_UP ||
            event.keyCode == KeyEvent.KEYCODE_VOLUME_DOWN ||
            event.keyCode == KeyEvent.KEYCODE_VOLUME_MUTE
        ) {
            return false
        }
        val dev = event.device
        val isPhysKb = event.deviceId > 0 && dev != null && !dev.isVirtual &&
            dev.supportsSource(InputDevice.SOURCE_KEYBOARD) &&
            dev.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC
        if (!isPhysKb) return false

        var target: StreamPanelSession? = null
        val lastUri = lastInteractedUri
        if (lastUri.isNotEmpty()) {
            val cand = active[lastUri]?.get()
            if (cand != null && isAlive(cand) && cand.isTouchEnabled()) {
                target = cand
            }
        }
        if (target == null) {
            target = active.values.asSequence()
                .mapNotNull { it.get() }
                .filter { isAlive(it) && it.isTouchEnabled() && it.isActivityStarted }
                .firstOrNull()
        }
        if (target == null) return false
        return target.dispatchExternalHardwareKey(event)
    }

    fun findGamepadTargetWindow(): StreamPanelSession? {
        val lastUri = lastInteractedUri
        val lastCand = if (lastUri.isNotEmpty()) active[lastUri]?.get() else null
        if (lastCand != null && isAlive(lastCand) && lastCand.isTouchEnabled() && lastCand.isEffectiveWindowFocused) {
            return lastCand
        }
        val focused = active.values.asSequence()
            .mapNotNull { it.get() }
            .firstOrNull { isAlive(it) && it.isTouchEnabled() && it.isEffectiveWindowFocused }
        if (focused != null) return focused
        if (lastCand != null && isAlive(lastCand) && lastCand.isTouchEnabled() && lastCand.isActivityStarted) {
            return lastCand
        }
        return active.values.asSequence()
            .mapNotNull { it.get() }
            .firstOrNull { isAlive(it) && it.isTouchEnabled() && it.isActivityStarted }
    }

    fun activeStreamsTelemetrySummary(): String? {
        val items = active.values.asSequence()
            .mapNotNull { it.get() }
            .filter { isAlive(it) }
            .distinctBy { it }
            .toList()
        if (items.isEmpty()) return null
        if (items.size == 1) return items[0].latestStatsLine
        return items.joinToString("\n") { "${it.sourceIdForRegistry()}: ${it.latestStatsLine}" }
    }
}
