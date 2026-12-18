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

    private val active = ConcurrentHashMap<String, WeakReference<StreamWindowActivity>>()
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
    private var activeMouseDragRef: WeakReference<StreamWindowActivity>? = null

    @Volatile
    var isLauncherStarted: Boolean = false
        private set

    fun setLauncherStarted(started: Boolean, context: Context? = null) {
        isLauncherStarted = started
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

    fun hasAnyStartedDesk2XrWindow(exclude: StreamWindowActivity? = null): Boolean {
        if (isLauncherStarted) return true
        return active.values.any { ref ->
            val a = ref.get()
            a != null && a !== exclude && isAlive(a) && a.isActivityStarted
        }
    }

    fun shouldAutoCloseStoppedStream(activity: StreamWindowActivity): Boolean {
        if (!isAlive(activity) || activity.isActivityStarted || activity.isChangingConfigurations) {
            return false
        }
        if (!isDeviceInteractiveAndUnlocked(activity)) return false
        if (isAppTaskVisible(activity, activity.taskId)) return false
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
                act.runOnUiThread {
                    if (!act.isFinishing && !act.isDestroyed) {
                        act.pushWindowFocusState(forceUnfocused = true)
                    }
                }
            }
        }
    }

    fun notifyStreamWindowInteracted(target: StreamWindowActivity, uriStr: String) {
        if (uriStr.isNotEmpty()) {
            lastInteractedUri = uriStr
        }
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (act !== target && isAlive(act) && act.isEffectiveWindowFocused) {
                act.runOnUiThread {
                    if (!act.isFinishing && !act.isDestroyed) {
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

    private fun matchesUriOrAct(keyStr: String, act: StreamWindowActivity?, targetHostKey: String): Boolean {
        if (targetHostKey.isEmpty()) return false
        val hKey = extractHostKey(try { Uri.parse(keyStr) } catch (_: Exception) { null })
        if (hKey.isNotEmpty()) return hKey == targetHostKey
        return act != null && act.matchesHostKey(targetHostKey)
    }

    private fun isMonitorUri(keyStr: String, act: StreamWindowActivity?): Boolean {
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
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act) && act.matchesHostKey(hostKey) && act.isMonitorStream()) {
                act.runOnUiThread {
                    if (!act.isFinishing && !act.isDestroyed) {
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
                act.runOnUiThread {
                    if (!act.isFinishing && !act.isDestroyed) {
                        act.onStreamQualityUpdated(newCodec, newBitrateMbps)
                    }
                }
            }
        }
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
                act.runOnUiThread {
                    if (!act.isFinishing && !act.isDestroyed) {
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

    fun register(uriStr: String, activity: StreamWindowActivity, launchSeq: Long = 0L) {
        if (uriStr.isEmpty()) return
        val curPend = pendingLaunches[uriStr]
        if (curPend != null && (launchSeq == 0L || curPend.seq <= launchSeq)) {
            pendingLaunches.remove(uriStr, curPend)
        }
        val prev = active.put(uriStr, WeakReference(activity))?.get()
        if (prev != null && prev !== activity && !prev.isFinishing && !prev.isDestroyed) {
            prev.runOnUiThread {
                try {
                    prev.finishAndRemoveTask()
                } catch (_: Exception) {
                }
            }
        }
        notifyListeners()
    }

    fun setActiveMouseDragStream(activity: StreamWindowActivity) {
        activeMouseDragRef = WeakReference(activity)
    }

    fun clearActiveMouseDragStream(activity: StreamWindowActivity) {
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

    fun unregister(uriStr: String, activity: StreamWindowActivity) {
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

    private fun isAlive(activity: StreamWindowActivity?): Boolean {
        return activity != null && !activity.isFinishing && !activity.isDestroyed
    }

    private fun isPendingLaunch(key: String, now: Long = System.currentTimeMillis()): Boolean {
        val p = pendingLaunches[key] ?: return false
        if (now - p.timeMs <= LAUNCH_GRACE_MS) return true
        pendingLaunches.remove(key, p)
        return false
    }

    private fun isStreamTask(info: ActivityManager.RecentTaskInfo): Boolean {
        val cls = StreamWindowActivity::class.java.name
        if (info.baseIntent?.component?.className == cls) return true
        if (info.topActivity?.className == cls) return true
        if (info.baseIntent?.data?.scheme == "desk2xr") return true
        return false
    }

    fun getActivity(uri: Uri): StreamWindowActivity? {
        val act = active[uri.toString()]?.get()
        return if (isAlive(act)) act else null
    }

    fun firstAliveActivity(): StreamWindowActivity? =
        active.values.asSequence().mapNotNull { it.get() }.firstOrNull { isAlive(it) }

    fun preferredAudioActivityForHost(hostKey: String, primaryMonitorId: String = ""): StreamWindowActivity? {
        if (hostKey.isEmpty()) return null
        val hostActs = active.entries.asSequence()
            .mapNotNull { (uri, ref) ->
                val act = ref.get()
                if (isAlive(act) && act != null && act.matchesHostKey(hostKey)) uri to act else null
            }
            .toList()
        if (hostActs.isEmpty()) return null

        val monitors = hostActs.filter { it.second.isMonitorStream() }
        if (monitors.isNotEmpty()) {
            if (primaryMonitorId.isNotEmpty()) {
                monitors.firstOrNull { it.second.sourceIdForRegistry() == primaryMonitorId }
                    ?.let { return it.second }
            }
            monitors.firstOrNull { it.second.isPrimaryMonitor() }
                ?.let { return it.second }
            val prefUri = lastInteractedUri
            if (prefUri.isNotEmpty()) {
                monitors.firstOrNull { it.first == prefUri }
                    ?.let { return it.second }
            }
            return monitors.first().second
        }
        return hostActs.first().second
    }

    fun findFocusedRemoteStream(excludeHostKey: String): StreamWindowActivity? {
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
                act.runOnUiThread { act.hideSettingsOverlay() }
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
        val ref = active.remove(key)?.get()
        if (isAlive(ref)) {
            closed = true
            ref?.runOnUiThread {
                try {
                    ref.finishAndRemoveTask()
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
        val toFinish = ArrayList<StreamWindowActivity>()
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
            act.runOnUiThread {
                try {
                    act.finishAndRemoveTask()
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
                act.runOnUiThread {
                    try {
                        act.finishAndRemoveTask()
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

        var target: StreamWindowActivity? = null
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

    fun findGamepadTargetWindow(): StreamWindowActivity? {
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
