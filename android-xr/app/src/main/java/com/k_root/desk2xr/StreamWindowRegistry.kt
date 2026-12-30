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
    private val secureAutoOpenInFlightUntilMs = ConcurrentHashMap<String, Long>()
    private val lastSecureTriggerUptimeByHost = ConcurrentHashMap<String, Long>()
    private val lastKnownSecureActiveByHost = ConcurrentHashMap<String, Boolean>()
    private val userDismissedSecureByHost = ConcurrentHashMap.newKeySet<String>()
    private val lastWindowsEpochByHost = ConcurrentHashMap<String, Long>()
    private val pendingEpochNotifyByHost = ConcurrentHashMap<String, Runnable>()
    private val hostDeckStates = ConcurrentHashMap<String, HostDeckState>()
    private val deckListeners = CopyOnWriteArraySet<(String, HostDeckState) -> Unit>()
    private val nextLaunchSeq = AtomicLong(1L)
    private val nextOpenOrder = AtomicLong(1L)
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val mainHandler = Handler(Looper.getMainLooper())
    private const val LAUNCH_GRACE_MS = 6500L

    var onRemoteWindowsEpochChanged: ((String, Long) -> Unit)? = null

    fun notifyRemoteWindowsEpoch(hostKey: String, epoch: Long) {
        if (hostKey.isEmpty() || epoch == 0L) return
        val prev = lastWindowsEpochByHost.put(hostKey, epoch)
        if (prev == epoch) return
        // Skip first initial seed push on cold connect so we only react to real subsequent changes
        if (prev == null) return
        val prevRun = pendingEpochNotifyByHost.remove(hostKey)
        if (prevRun != null) {
            mainHandler.removeCallbacks(prevRun)
        }
        val r = Runnable {
            pendingEpochNotifyByHost.remove(hostKey)
            onRemoteWindowsEpochChanged?.invoke(hostKey, epoch)
        }
        pendingEpochNotifyByHost[hostKey] = r
        mainHandler.postDelayed(r, 90L)
    }

    fun seedRemoteWindowsEpoch(hostKey: String, epoch: Long) {
        if (hostKey.isEmpty() || epoch == 0L) return
        lastWindowsEpochByHost.putIfAbsent(hostKey, epoch)
    }

    @Volatile
    private var lastInteractedUri: String = ""
    private val recentlyClosedByUserUptimeMs = ConcurrentHashMap<String, Long>()
    private val lastInteractedAtUptimeMsByUri = ConcurrentHashMap<String, Long>()

    @Volatile
    private var activeMouseDragRef: WeakReference<StreamPanelSession>? = null

    private val startedLaunchers = CopyOnWriteArraySet<Int>()
    private var activeLauncherRef: WeakReference<LauncherActivity>? = null

    @Volatile
    var isLauncherStarted: Boolean = false
        private set

    fun setLauncherStarted(started: Boolean, context: Context? = null) {
        val launcherAct = context as? LauncherActivity
        if (launcherAct != null) {
            val id = System.identityHashCode(launcherAct)
            if (started) {
                startedLaunchers.add(id)
                activeLauncherRef = WeakReference(launcherAct)
            } else {
                startedLaunchers.remove(id)
                if (activeLauncherRef?.get() === launcherAct) {
                    activeLauncherRef = null
                }
            }
            isLauncherStarted = startedLaunchers.isNotEmpty()
        } else {
            if (!started) {
                startedLaunchers.clear()
                activeLauncherRef = null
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

    @Volatile
    var onHostStreamFocused: ((String) -> Unit)? = null

    @Volatile
    var onShellUserLaunchInteraction: ((String) -> Unit)? = null

    @Volatile
    var onSecureDesktopWindowClosed: ((String) -> Unit)? = null

    @Volatile
    var onHostSecureDesktopStateChanged: ((String, Boolean) -> Unit)? = null

    fun clearSecureDesktopUserDismissal(hostKey: String) {
        if (hostKey.isNotEmpty()) {
            userDismissedSecureByHost.remove(hostKey)
            secureAutoOpenInFlightUntilMs.remove(hostKey)
        }
    }

    fun isHostSecureDesktopActive(hostKey: String): Boolean =
        hostKey.isNotEmpty() && lastKnownSecureActiveByHost[hostKey] == true

    fun clearHostSecureDesktopState(hostKey: String) {
        if (hostKey.isNotEmpty()) {
            lastKnownSecureActiveByHost.remove(hostKey)
            lastSecureTriggerUptimeByHost.remove(hostKey)
            userDismissedSecureByHost.remove(hostKey)
            secureAutoOpenInFlightUntilMs.remove(hostKey)
        }
    }

    @Volatile
    private var embeddedShellSessionRef: WeakReference<StreamPanelSession>? = null

    @Volatile
    var isEmbeddedShellKeyboardActive: Boolean = false
        private set

    fun setEmbeddedShellSession(session: StreamPanelSession?) {
        embeddedShellSessionRef = session?.let { WeakReference(it) }
        if (session == null) {
            isEmbeddedShellKeyboardActive = false
        }
    }

    fun setEmbeddedShellKeyboardFocused(session: StreamPanelSession, focused: Boolean) {
        if (focused && isAlive(session)) {
            embeddedShellSessionRef = WeakReference(session)
            isEmbeddedShellKeyboardActive = true
            lastInteractedUri = ""
            for (ref in active.values) {
                val act = ref.get() ?: continue
                if (isAlive(act) && act.isEffectiveWindowFocused) {
                    mainHandler.post {
                        if (isAlive(act)) {
                            act.pushWindowFocusState(forceUnfocused = true)
                        }
                    }
                }
            }
            PcKeyboardBridge.refreshRemoteStreamFocusState()
        } else if (!focused) {
            isEmbeddedShellKeyboardActive = false
            PcKeyboardBridge.refreshRemoteStreamFocusState()
        }
    }

    fun sendEmbeddedShellEscape(hostKey: String) {
        val emb = embeddedShellSessionRef?.get() ?: return
        if (isAlive(emb) && (hostKey.isEmpty() || emb.matchesHostKey(hostKey))) {
            emb.sendEscapeTap()
        }
    }

    @Volatile
    var lastShellFlyoutTriggerUptimeMs: Long = 0L

    @Volatile
    private var suppressFlyoutAutoOpenUntilUptimeMs: Long = 0L

    fun markShellFlyoutTriggerInteraction() {
        lastShellFlyoutTriggerUptimeMs = SystemClock.uptimeMillis()
        suppressFlyoutAutoOpenUntilUptimeMs = 0L
    }

    fun armFlyoutAutoOpenSuppression(durationMs: Long = 1200L) {
        val target = SystemClock.uptimeMillis() + durationMs.coerceAtLeast(0L)
        if (target > suppressFlyoutAutoOpenUntilUptimeMs) {
            suppressFlyoutAutoOpenUntilUptimeMs = target
        }
    }

    fun isFlyoutAutoOpenSuppressed(): Boolean =
        SystemClock.uptimeMillis() < suppressFlyoutAutoOpenUntilUptimeMs

    fun requestHostShellFlyoutDismiss(ip: String, port: Int, token: String) {
        if (ip.isEmpty() || token.isEmpty()) return
        Thread {
            try {
                Desk2XRProtocol.triggerShellTaskbarAction(
                    ip = ip,
                    port = port,
                    token = token,
                    kind = "dismiss",
                    appId = "",
                    cx = 0,
                    cy = 0,
                )
            } catch (_: Exception) {
            }
        }.start()
    }

    fun hasFocusedShellFlyoutWindow(): Boolean {
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act) && act.isEphemeralFlyoutStream && act.hasHostWindowFocusNow()) {
                return true
            }
        }
        return false
    }

    fun dismissOpenShellFlyoutsOnUserInteraction(
        context: Context,
        exceptUriStr: String = "",
        respectTaskbarTriggerGrace: Boolean = false,
    ) {
        val now = SystemClock.uptimeMillis()
        if (respectTaskbarTriggerGrace && (now - lastShellFlyoutTriggerUptimeMs) < 900L) {
            return
        }
        val toClose = ArrayList<StreamPanelSession>()
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (!isAlive(act) || !act.isEphemeralFlyoutStream || act.streamUriStr == exceptUriStr) continue
            toClose.add(act)
        }
        if (toClose.isEmpty()) {
            return
        }
        // Arm suppression BEFORE closing so synchronous registryListener -> renderSources callbacks
        // cannot immediately re-open shell:flyout from stale cached SourcesResponse.
        armFlyoutAutoOpenSuppression(1200L)
        for (act in toClose) {
            if (!close(context, Uri.parse(act.streamUriStr), closedRemotely = false)) {
                act.closeSelfWindowFromRegistry()
            }
        }
    }

    fun notifyShellUserLaunchInteraction(hostKey: String) {
        if (hostKey.isEmpty()) return
        val cb = onShellUserLaunchInteraction ?: return
        if (Looper.myLooper() == Looper.getMainLooper()) {
            cb.invoke(hostKey)
        } else {
            mainHandler.post { cb.invoke(hostKey) }
        }
    }

    fun notifySourceInvalidated(hostKey: String) {
        val cb = onSourceInvalidated ?: return
        mainHandler.post { cb.invoke(hostKey) }
    }

    fun notifyHostStreamFocused(hostKey: String) {
        if (hostKey.isEmpty()) return
        val cb = onHostStreamFocused ?: return
        if (Looper.myLooper() == Looper.getMainLooper()) {
            cb.invoke(hostKey)
        } else {
            mainHandler.post { cb.invoke(hostKey) }
        }
    }

    fun findDiscoveredHostForActiveStream(hostKey: String): DiscoveredHost? {
        if (hostKey.isEmpty()) return null
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act) && act.matchesHostKey(hostKey)) {
                act.toDiscoveredHostSnapshot()?.let { return it }
            }
        }
        return null
    }

    fun clearInteractedStreamFocus() {
        notifyNonStreamWindowFocused()
    }

    fun notifyNonStreamWindowFocused() {
        lastInteractedUri = ""
        isEmbeddedShellKeyboardActive = false
        val onMain = Looper.myLooper() == Looper.getMainLooper()
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act)) {
                if (onMain) {
                    act.pushWindowFocusState(forceUnfocused = true)
                } else {
                    mainHandler.post {
                        if (isAlive(act)) {
                            act.pushWindowFocusState(forceUnfocused = true)
                        }
                    }
                }
            }
        }
    }

    fun currentLastInteractedUri(): String = lastInteractedUri

    fun wasRecentlyClosedByUser(uriStr: String, withinMs: Long = 3500L): Boolean {
        if (uriStr.isEmpty()) return false
        val closedAt = recentlyClosedByUserUptimeMs[uriStr] ?: return false
        val dt = SystemClock.uptimeMillis() - closedAt
        return dt in 0L..withinMs
    }

    fun wasRecentlyInteractedInXr(uriStr: String, withinMs: Long = 1600L): Boolean {
        if (uriStr.isEmpty()) return false
        val at = lastInteractedAtUptimeMsByUri[uriStr] ?: return false
        val dt = SystemClock.uptimeMillis() - at
        return dt in 0L..withinMs
    }

    fun emergencyReleaseAllCodecs() {
        val seen = HashSet<StreamPanelSession>()
        for (ref in active.values) {
            val s = ref.get() ?: continue
            if (seen.add(s)) {
                runCatching { s.releaseCodec() }
            }
        }
        embeddedShellSessionRef?.get()?.let { emb ->
            if (seen.add(emb)) {
                runCatching { emb.releaseCodec() }
            }
        }
    }

    fun hasFocusedStreamForHost(hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        if (isEmbeddedShellKeyboardActive) {
            val emb = embeddedShellSessionRef?.get()
            if (isAlive(emb) && emb!!.matchesHostKey(hostKey) && emb.isEffectiveWindowFocused) {
                return true
            }
        }
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act) && act.matchesHostKey(hostKey) && act.isEffectiveWindowFocused) {
                return true
            }
        }
        return false
    }

    fun notifyStreamWindowInteracted(target: StreamPanelSession, uriStr: String, fromRemoteOs: Boolean = false) {
        isEmbeddedShellKeyboardActive = false
        val prevUri = lastInteractedUri
        if (uriStr.isNotEmpty()) {
            lastInteractedUri = uriStr
            if (!fromRemoteOs) {
                lastInteractedAtUptimeMsByUri[uriStr] = SystemClock.uptimeMillis()
            }
        }
        if (uriStr.isNotEmpty() && prevUri.isNotEmpty() && prevUri != uriStr) {
            FullSpaceSessionController.onStreamFocusChanged(prevUri, uriStr, animate = fromRemoteOs)
        } else if (!fromRemoteOs) {
            FullSpaceSessionController.cancelFocusFrameAnimation()
        }
        val targetHostKey = target.hostKeyForRegistry()
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (act !== target && isAlive(act) && act.isEffectiveWindowFocused) {
                val sameHost = targetHostKey.isNotEmpty() && act.matchesHostKey(targetHostKey)
                mainHandler.post {
                    if (isAlive(act) && act !== active[lastInteractedUri]?.get()) {
                        act.pushWindowFocusState(forceUnfocused = true, skipHostUnfocusPacket = sameHost)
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

    private fun uriStreamType(keyStr: String): String {
        val uri = try { Uri.parse(keyStr) } catch (_: Exception) { null }
        if (uri?.scheme != "desk2xr" || uri.authority != "stream") return ""
        return uri.pathSegments.getOrNull(1).orEmpty()
    }

    private fun isMonitorUri(keyStr: String, act: StreamPanelSession?): Boolean {
        val t = uriStreamType(keyStr)
        if (t.isNotEmpty()) return t == "monitor"
        return act?.isMonitorStream() == true
    }

    private fun isAppOrShellUri(keyStr: String, act: StreamPanelSession?): Boolean {
        val t = uriStreamType(keyStr)
        if (t.isNotEmpty()) return t == "window" || t == "shell"
        return act != null && !act.isMonitorStream() && !act.isEphemeralSecureStream && !act.isEmbeddedDockSession
    }

    private fun isAppWindowCountableUri(keyStr: String): Boolean {
        val uri = try { Uri.parse(keyStr) } catch (_: Exception) { null }
        if (uri?.scheme != "desk2xr" || uri.authority != "stream") return false
        val segs = uri.pathSegments
        val type = segs.getOrNull(1).orEmpty()
        if (type == "window") return true
        return type == "shell" && segs.getOrNull(2) == "taskbar"
    }

    fun openAppWindowCountForHost(hostKey: String): Int {
        if (hostKey.isEmpty()) return 0
        val keys = HashSet<String>()
        val now = System.currentTimeMillis()
        for ((k, ref) in active.entries) {
            val act = ref.get()
            if (isAlive(act) && matchesUriOrAct(k, act, hostKey) && isAppWindowCountableUri(k)) {
                keys.add(k)
            }
        }
        for ((k, p) in pendingLaunches.entries) {
            if (now - p.timeMs <= LAUNCH_GRACE_MS && matchesUriOrAct(k, null, hostKey) && isAppWindowCountableUri(k)) {
                keys.add(k)
            }
        }
        return keys.size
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

    fun findPrimaryOpenMonitorUriForHost(hostKey: String): String? {
        if (hostKey.isEmpty()) return null
        var firstMonUri: String? = null
        for ((k, ref) in active.entries) {
            val act = ref.get()
            if (isAlive(act) && matchesUriOrAct(k, act, hostKey) && act != null && act.isMonitorStream()) {
                if (act.isPrimaryMonitor()) return k
                if (firstMonUri == null) firstMonUri = k
            }
        }
        if (firstMonUri != null) return firstMonUri
        val fallbackId = openMonitorIdsForHost(hostKey).firstOrNull() ?: return null
        return buildUri(hostKey, "monitor", fallbackId).toString()
    }

    fun openWindowIdsForHost(hostKey: String): List<String> {
        if (hostKey.isEmpty()) return emptyList()
        val ids = LinkedHashSet<String>()
        val now = System.currentTimeMillis()
        for ((k, ref) in active.entries) {
            val act = ref.get()
            if (isAlive(act) && matchesUriOrAct(k, act, hostKey)) {
                val u = try { Uri.parse(k) } catch (_: Exception) { null }
                val segs = u?.pathSegments.orEmpty()
                if (segs.size >= 3 && segs[1] == "window" && segs[2].isNotEmpty()) {
                    ids.add(segs[2])
                }
            }
        }
        for ((k, p) in pendingLaunches.entries) {
            if (now - p.timeMs <= LAUNCH_GRACE_MS && matchesUriOrAct(k, null, hostKey)) {
                val u = try { Uri.parse(k) } catch (_: Exception) { null }
                val segs = u?.pathSegments.orEmpty()
                if (segs.size >= 3 && segs[1] == "window" && segs[2].isNotEmpty()) {
                    ids.add(segs[2])
                }
            }
        }
        return ids.toList()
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

    fun isAnySoftKbPinnedOpen(): Boolean =
        active.values.any { ref ->
            val s = ref.get()
            isAlive(s) && s?.softKbPinnedOpen == true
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

    fun applyHostOpacity(hostKey: String, alpha: Float) {
        if (hostKey.isEmpty()) return
        val clamped = alpha.coerceIn(0.05f, 1.0f)
        for (ref in active.values) {
            val s = ref.get() ?: continue
            if (isAlive(s) && !s.isFullSpacePanel && s.hostKeyForRegistry() == hostKey) {
                mainHandler.post {
                    if (isAlive(s)) s.applyHomeWindowOpacity(clamped)
                }
            }
        }
    }

    fun setHostHidden(hostKey: String, hidden: Boolean, showAlpha: Float) {
        if (hostKey.isEmpty()) return
        val clamped = showAlpha.coerceIn(0.05f, 1.0f)
        for (ref in active.values) {
            val s = ref.get() ?: continue
            if (isAlive(s) && !s.isFullSpacePanel && s.hostKeyForRegistry() == hostKey) {
                mainHandler.post {
                    if (isAlive(s)) s.applyHomeWindowHidden(hidden, clamped)
                }
            }
        }
    }

    fun currentFocusedHostPair(): Pair<String, String>? {
        val last = active[lastInteractedUri]?.get()
        if (last != null && isAlive(last)) {
            val hk = last.hostKeyForRegistry()
            if (hk.isNotEmpty()) return hk to last.params.hostName.ifBlank { last.params.ip }
        }
        for (ref in active.values) {
            val s = ref.get() ?: continue
            if (isAlive(s) && s.isEffectiveWindowFocused) {
                val hk = s.hostKeyForRegistry()
                if (hk.isNotEmpty()) return hk to s.params.hostName.ifBlank { s.params.ip }
            }
        }
        return null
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
        if (activity.registeredOpenOrder == 0L) {
            activity.registeredOpenOrder = nextOpenOrder.getAndIncrement()
        }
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

    fun isRecentlyCreatedEphemeral(uri: Uri, graceMs: Long): Boolean {
        val now = SystemClock.uptimeMillis()
        val act = active[uri.toString()]?.get()
        if (act != null && isAlive(act) &&
            (act.isEphemeralFlyoutStream || act.isEphemeralSecureStream) &&
            (now - act.sessionCreatedAtUptimeMs) < graceMs
        ) {
            return true
        }
        return false
    }

    internal fun topVisibleActivityForLaunch(): android.app.Activity? {
        val prefUri = lastInteractedUri
        if (prefUri.isNotEmpty()) {
            val prefAct = active[prefUri]?.get()
            if (isAlive(prefAct) && prefAct != null && !prefAct.isFullSpacePanel && prefAct.isActivityStarted) {
                val home = prefAct.ownerHomeActivity
                if (home != null && !home.isFinishing && !home.isDestroyed) return home
            }
        }
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act) && !act.isFullSpacePanel && act.isActivityStarted) {
                val home = act.ownerHomeActivity
                if (home != null && !home.isFinishing && !home.isDestroyed) return home
            }
        }
        val launcher = activeLauncherRef?.get()
        if (launcher != null && !launcher.isFinishing && !launcher.isDestroyed && isLauncherStarted) {
            return launcher
        }
        return null
    }

    fun unregister(uriStr: String, activity: StreamPanelSession) {
        if (uriStr.isEmpty()) return
        clearActiveMouseDragStream(activity)
        if (lastInteractedUri == uriStr) {
            lastInteractedUri = ""
        }
        var closedSecureHostKey = ""
        if (uriStreamType(uriStr) == "secure") {
            val hk = extractHostKey(try { Uri.parse(uriStr) } catch (_: Exception) { null })
            if (hk.isNotEmpty()) {
                secureAutoOpenInFlightUntilMs.remove(hk)
                if (!activity.ephemeralClosedRemotely && lastKnownSecureActiveByHost[hk] == true) {
                    userDismissedSecureByHost.add(hk)
                }
                closedSecureHostKey = hk
            }
        }
        val cur = active[uriStr]?.get()
        if (cur == null || cur === activity) {
            active.remove(uriStr)
        }
        notifyListeners()
        if (closedSecureHostKey.isNotEmpty()) {
            val cb = onSecureDesktopWindowClosed
            if (cb != null) {
                mainHandler.post { cb.invoke(closedSecureHostKey) }
            }
        }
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

    data class OpenAppWindowOrder(
        val windowId: String,
        val openOrder: Long,
    )

    fun openAppWindowsOrderedForHost(hostKey: String): List<OpenAppWindowOrder> {
        if (hostKey.isEmpty()) return emptyList()
        val byId = HashMap<String, Long>()
        for ((uri, ref) in active.entries) {
            val act = ref.get() ?: continue
            if (!isAlive(act)) continue
            if (!matchesUriOrAct(uri, act, hostKey)) continue
            if (act.sourceTypeForRegistry() != "window") continue
            val winId = act.sourceIdForRegistry()
            if (winId.isEmpty()) continue
            val ord = act.registeredOpenOrder
            val prev = byId[winId]
            if (prev == null || ord > prev) {
                byId[winId] = ord
            }
        }
        return byId.entries
            .map { OpenAppWindowOrder(it.key, it.value) }
            .sortedWith(compareBy<OpenAppWindowOrder> { it.openOrder }.thenBy { it.windowId })
    }

    fun preferredAudioActivityForHost(
        hostKey: String,
        primaryMonitorId: String = "",
        preferredWindowId: String = "",
        preferLauncherWhenNoMonitor: Boolean = false,
    ): android.app.Activity? {
        if (hostKey.isEmpty()) return null
        val hostActs = active.entries.asSequence()
            .mapNotNull { (uri, ref) ->
                val act = ref.get()
                if (isAlive(act) && act != null && !act.isFullSpacePanel && act.matchesHostKey(hostKey)) uri to act else null
            }
            .toList()

        if (preferredWindowId.isNotEmpty()) {
            hostActs.firstOrNull {
                it.second.sourceTypeForRegistry() == "window" &&
                    it.second.sourceIdForRegistry() == preferredWindowId
            }?.let { return it.second.ownerHomeActivity }
        }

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
        if (preferLauncherWhenNoMonitor) {
            val launcher = activeLauncherRef?.get()?.takeUnless { it.isFinishing || it.isDestroyed }
            if (launcher != null) return launcher
        }
        return hostActs.maxByOrNull { it.second.registeredOpenOrder }?.second?.ownerHomeActivity
    }

    fun hasAnyFocusedStreamSession(): Boolean {
        if (isEmbeddedShellKeyboardActive) {
            val emb = embeddedShellSessionRef?.get()
            if (isAlive(emb) && emb!!.isEligibleForKeyboardInput()) return true
        }
        val prefUri = lastInteractedUri
        if (prefUri.isNotEmpty()) {
            val preferred = active[prefUri]?.get()
            if (isAlive(preferred) && preferred!!.isEligibleForKeyboardInput()) return true
        }
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act) && act.isEffectiveWindowFocused) return true
        }
        return false
    }

    fun findPrimaryMonitorSessionForHost(hostKey: String): StreamPanelSession? {
        if (hostKey.isEmpty()) return null
        val monitors = active.values.asSequence()
            .mapNotNull { it.get() }
            .filter { isAlive(it) && it.matchesHostKey(hostKey) && it.isMonitorStream() }
            .toList()
        if (monitors.isEmpty()) return null
        return monitors.firstOrNull { it.isPrimaryMonitor() } ?: monitors.first()
    }

    fun findFocusedRemoteStream(excludeHostKey: String): StreamPanelSession? {
        if (PcKeyboardBridge.isExternalEditorActiveNow()) return null
        if (isEmbeddedShellKeyboardActive) {
            val emb = embeddedShellSessionRef?.get()
            if (isAlive(emb) && emb!!.isEligibleForKeyboardInput()) {
                return if (excludeHostKey.isNotEmpty() && emb.matchesHostKey(excludeHostKey)) {
                    null
                } else {
                    emb
                }
            } else {
                isEmbeddedShellKeyboardActive = false
            }
        }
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

    fun bringWindowToFront(context: Context, uriStr: String): Boolean {
        if (uriStr.isEmpty()) return false
        val hk = extractHostKey(runCatching { Uri.parse(uriStr) }.getOrNull())
        if (hk.isNotEmpty() && FullSpaceSessionController.isHostHidden(hk)) {
            FullSpaceSessionController.setHostHidden(
                hostKey = hk,
                hidden = false,
                context = context,
                zeroedBySlider = false,
                restoreOpacityIfZeroed = true,
            )
        }
        if (FullSpaceSessionController.isFullSpaceActive && FullSpaceSessionController.hasPanel(uriStr)) {
            return FullSpaceSessionController.bringPanelInFrontOfUser(uriStr)
        }
        val sess = active[uriStr]?.get()?.takeIf { isAlive(it) }
        val am = context.getSystemService(ActivityManager::class.java) ?: return false
        for (task in am.appTasks) {
            val info = runCatching { task.taskInfo }.getOrNull() ?: continue
            if (info.baseIntent?.component?.className == LauncherActivity::class.java.name) continue
            val taskUri = info.baseIntent?.data?.buildUpon()?.clearQuery()?.build()?.toString()
            val matches = (sess != null && sess.taskId > 0 && info.taskId == sess.taskId) || taskUri == uriStr
            if (matches) {
                runCatching { task.moveToFront() }
                lastInteractedUri = uriStr
                return true
            }
        }
        return false
    }

    fun close(context: Context, uri: Uri, closedRemotely: Boolean = false): Boolean {
        val key = uri.toString()
        pendingLaunches.remove(key)
        if (!closedRemotely && uriStreamType(key) == "window") {
            recentlyClosedByUserUptimeMs[key] = SystemClock.uptimeMillis()
        }
        if (uriStreamType(key) == "secure") {
            val hk = extractHostKey(uri)
            if (hk.isNotEmpty()) {
                secureAutoOpenInFlightUntilMs.remove(hk)
                if (closedRemotely) {
                    userDismissedSecureByHost.remove(hk)
                } else if (lastKnownSecureActiveByHost[hk] == true) {
                    userDismissedSecureByHost.add(hk)
                }
            }
        }
        if (closedRemotely) {
            active[key]?.get()?.ephemeralClosedRemotely = true
        }
        active[key]?.get()?.suppressRemoteCloseOnFinish = true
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
                    active[uriStr]?.get()?.suppressRemoteCloseOnFinish = true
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

    fun notifyHostSecureDesktopState(
        context: Context,
        hostKey: String,
        hostId: String,
        hostName: String,
        hostIp: String,
        hostPort: Int,
        token: String,
        isUsbWired: Boolean,
        codec: String,
        bitrateMbps: Int,
        secureActive: Boolean,
        primaryW: Int = 1920,
        primaryH: Int = 1080,
        fromLivePush: Boolean = true,
        forceReopen: Boolean = false,
    ) {
        if (hostKey.isEmpty()) return
        val appCtx = context.applicationContext
        val runBlock = {
            val secureUri = buildUri(hostKey, "secure", "desktop")
            val now = SystemClock.uptimeMillis()
            if (!secureActive) {
                if (fromLivePush || (now - (lastSecureTriggerUptimeByHost[hostKey] ?: 0L)) >= 2200L) {
                    val prev = lastKnownSecureActiveByHost.put(hostKey, false)
                    userDismissedSecureByHost.remove(hostKey)
                    secureAutoOpenInFlightUntilMs.remove(hostKey)
                    if (isOpen(appCtx, secureUri)) {
                        close(appCtx, secureUri, closedRemotely = true)
                    }
                    if (prev == true) {
                        onHostSecureDesktopStateChanged?.invoke(hostKey, false)
                    }
                }
            } else {
                val prev = lastKnownSecureActiveByHost.put(hostKey, true)
                lastSecureTriggerUptimeByHost[hostKey] = now
                if (prev == false || forceReopen) {
                    userDismissedSecureByHost.remove(hostKey)
                }
                if (forceReopen) {
                    secureAutoOpenInFlightUntilMs.remove(hostKey)
                }
                if (prev != true) {
                    onHostSecureDesktopStateChanged?.invoke(hostKey, true)
                }
                val flyoutUri = buildUri(hostKey, "shell", "flyout")
                if (isOpen(appCtx, flyoutUri)) {
                    close(appCtx, flyoutUri, closedRemotely = true)
                }
                val allowOpen = forceReopen ||
                    (!userDismissedSecureByHost.contains(hostKey) && openMonitorCountForHost(hostKey) == 0)
                if (allowOpen &&
                    !isOpen(appCtx, secureUri) &&
                    hostIp.isNotEmpty() && token.isNotEmpty()
                ) {
                    val cooldownUntil = secureAutoOpenInFlightUntilMs[hostKey] ?: 0L
                    if (now >= cooldownUntil) {
                        secureAutoOpenInFlightUntilMs[hostKey] = now + 650L
                        val effW = primaryW.coerceIn(1024, 3840)
                        val effH = primaryH.coerceIn(640, 2160)
                        val fastSecureCodec = "h264"
                        val label = AppI18n.s(appCtx).secureDesktopWindowTitle
                        val spec = FullSpaceStreamSpec(
                            uriStr = secureUri.toString(),
                            hostKey = hostKey,
                            ip = hostIp,
                            hostId = hostId,
                            hostName = hostName,
                            isUsbWired = isUsbWired || hostIp == "127.0.0.1",
                            port = hostPort,
                            token = token,
                            type = "secure",
                            id = "desktop",
                            label = label,
                            fps = 60,
                            bitrate = bitrateMbps.coerceIn(10, 80) * 1_000_000,
                            codec = fastSecureCodec,
                            srcWidth = effW,
                            srcHeight = effH,
                            isPrimary = true,
                            showPlacementOverlay = false,
                            overlayMonitorsJson = null,
                            isResizable = true,
                        )
                        val openedInFull = FullSpaceSessionController.isFullSpaceActive &&
                            FullSpaceSessionController.openStreamPanel(spec)
                        if (!openedInFull) {
                            var bw = effW
                            var bh = effH
                            val maxW = 2400
                            val maxH = 1500
                            if (bw > maxW || bh > maxH) {
                                val sc = minOf(maxW.toFloat() / bw.toFloat(), maxH.toFloat() / bh.toFloat())
                                bw = (bw * sc).toInt().coerceAtLeast(640)
                                bh = (bh * sc).toInt().coerceAtLeast(480)
                            }
                            val seq = markLaunching(secureUri)
                            val intent = android.content.Intent(appCtx, StreamWindowActivity::class.java).apply {
                                data = secureUri
                                addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK or android.content.Intent.FLAG_ACTIVITY_MULTIPLE_TASK)
                                putExtra("launchSeq", seq)
                                putExtra("ip", hostIp)
                                putExtra("hostId", hostId)
                                putExtra("hostName", hostName)
                                putExtra("isUsbWired", isUsbWired || hostIp == "127.0.0.1")
                                putExtra("port", hostPort)
                                putExtra("token", token)
                                putExtra("type", "secure")
                                putExtra("id", "desktop")
                                putExtra("label", label)
                                putExtra("fps", 60)
                                putExtra("bitrate", bitrateMbps.coerceIn(10, 80) * 1_000_000)
                                putExtra("codec", fastSecureCodec)
                                putExtra("srcWidth", effW)
                                putExtra("srcHeight", effH)
                                putExtra("is_primary", true)
                                putExtra("isResizable", true)
                                putExtra("showPlacementOverlay", false)
                            }
                            val opts = android.app.ActivityOptions.makeBasic().apply {
                                launchBounds = android.graphics.Rect(0, 0, bw, bh)
                                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                                    try {
                                        setSplashScreenStyle(android.window.SplashScreen.SPLASH_SCREEN_STYLE_SOLID_COLOR)
                                    } catch (_: Throwable) {}
                                }
                            }
                            val launchCtx: Context = topVisibleActivityForLaunch() ?: appCtx
                            try {
                                launchCtx.startActivity(intent, opts.toBundle())
                            } catch (t: Throwable) {
                                val key = secureUri.toString()
                                val curPend = pendingLaunches[key]
                                if (curPend != null && curPend.seq == seq) {
                                    pendingLaunches.remove(key, curPend)
                                }
                                secureAutoOpenInFlightUntilMs[hostKey] = SystemClock.uptimeMillis() + 250L
                                android.util.Log.w("Desk2XR", "Failed to auto-open secure desktop window: ${t.message}")
                            }
                        }
                    }
                }
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            runBlock()
        } else {
            mainHandler.post(runBlock)
        }
    }

    fun requestTerminateRemoteAppWindow(
        hostKey: String,
        ip: String,
        port: Int,
        token: String,
        windowId: String,
    ) {
        if (ip.isEmpty() || token.isEmpty() || windowId.isEmpty()) return
        Thread {
            try {
                Desk2XRProtocol.closeAppWindows(ip, port, token, listOf(windowId))
            } catch (_: Throwable) {
            }
            notifySourceInvalidated(hostKey)
            mainHandler.postDelayed({ notifySourceInvalidated(hostKey) }, 200L)
            mainHandler.postDelayed({ notifySourceInvalidated(hostKey) }, 520L)
        }.apply { isDaemon = true; start() }
    }

    fun closeAndTerminateRemoteAppWindow(
        context: Context,
        uri: Uri,
        hostKey: String,
        ip: String,
        port: Int,
        token: String,
        windowId: String,
    ): Boolean {
        val closed = close(context, uri)
        requestTerminateRemoteAppWindow(hostKey, ip, port, token, windowId)
        return closed
    }

    fun reconcileWithSources(context: Context, currentHostKey: String, res: SourcesResult) {
        purgeZombieTasks(context)
        if (currentHostKey.isEmpty()) return
        if (SpatialAudioPrefs.updateFromSources(context, currentHostKey, res)) {
            AudioBridge.onFullSpaceRoutingChanged()
        }
        val validUris = HashSet<String>()
        for (m in res.monitors) {
            validUris.add(buildUri(currentHostKey, "monitor", m.id).toString())
        }
        for (w in res.windows) {
            validUris.add(buildUri(currentHostKey, "window", w.id).toString())
        }
        if (res.shellTaskbar?.available == true) {
            validUris.add(buildUri(currentHostKey, "shell", "taskbar").toString())
            if (res.shellTaskbar.flyoutOpen) {
                validUris.add(buildUri(currentHostKey, "shell", "flyout").toString())
            }
        }
        if (res.secureDesktopActive) {
            validUris.add(buildUri(currentHostKey, "secure", "desktop").toString())
        }

        val toClose = HashSet<String>()
        val nowUptime = SystemClock.uptimeMillis()
        for ((uriStr, ref) in active.entries) {
            val act = ref.get()
            if (act != null && (act.isEphemeralFlyoutStream || act.isEphemeralSecureStream) &&
                (nowUptime - act.sessionCreatedAtUptimeMs) < 2200L
            ) {
                continue
            }
            if (matchesUriOrAct(uriStr, act, currentHostKey) && uriStr !in validUris) {
                toClose.add(uriStr)
            }
        }
        for (uriStr in toClose) {
            val t = uriStreamType(uriStr)
            close(context, Uri.parse(uriStr), closedRemotely = (t == "secure" || t == "shell"))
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
                if (uriStr.endsWith("/shell/flyout") &&
                    (nowUptime - lastShellFlyoutTriggerUptimeMs) < 1800L
                ) {
                    continue
                }
                if (uriStr.endsWith("/secure/desktop") &&
                    (nowUptime - (lastSecureTriggerUptimeByHost[currentHostKey] ?: 0L)) < 2200L
                ) {
                    continue
                }
                try {
                    val actRef = active[uriStr]?.get()
                    if (uriStr.endsWith("/secure/desktop") || uriStr.endsWith("/shell/flyout")) {
                        actRef?.ephemeralClosedRemotely = true
                    }
                    actRef?.suppressRemoteCloseOnFinish = true
                    task.finishAndRemoveTask()
                } catch (_: Exception) {
                }
            }
        }
    }

    fun closeMonitorsForHost(context: Context, targetHostKey: String): Int {
        if (targetHostKey.isEmpty()) return 0
        val toClose = LinkedHashSet<String>()
        for ((k, ref) in active.entries) {
            val act = ref.get()
            if (matchesUriOrAct(k, act, targetHostKey) && isMonitorUri(k, act)) {
                toClose.add(k)
            }
        }
        for ((k, _) in pendingLaunches.entries) {
            if (matchesUriOrAct(k, null, targetHostKey) && isMonitorUri(k, null)) {
                toClose.add(k)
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
                val data = info.baseIntent?.data ?: continue
                val raw = data.toString()
                if (extractHostKey(data) == targetHostKey && uriStreamType(raw) == "monitor") {
                    toClose.add(data.buildUpon().clearQuery().build().toString())
                }
            }
        }
        for (u in toClose) {
            close(context, Uri.parse(u))
        }
        return toClose.size
    }

    fun closeAppAndShellWindowsForHost(context: Context, targetHostKey: String): Int {
        if (targetHostKey.isEmpty()) return 0
        armFlyoutAutoOpenSuppression(1200L)
        val toClose = LinkedHashSet<String>()
        for ((k, ref) in active.entries) {
            val act = ref.get()
            if (matchesUriOrAct(k, act, targetHostKey) && isAppOrShellUri(k, act)) {
                toClose.add(k)
            }
        }
        for ((k, _) in pendingLaunches.entries) {
            if (matchesUriOrAct(k, null, targetHostKey) && isAppOrShellUri(k, null)) {
                toClose.add(k)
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
                val data = info.baseIntent?.data ?: continue
                val raw = data.toString()
                val t = uriStreamType(raw)
                if (extractHostKey(data) == targetHostKey && (t == "window" || t == "shell")) {
                    toClose.add(data.buildUpon().clearQuery().build().toString())
                }
            }
        }
        for (u in toClose) {
            close(context, Uri.parse(u))
        }
        return toClose.size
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
            act.suppressRemoteCloseOnFinish = true
            mainHandler.post {
                try {
                    finishStreamSession(act)
                } catch (_: Exception) {
                }
            }
        }
        mainHandler.post {
            try {
                FullSpaceSessionController.disposePanelsForHost(targetHostKey)
            } catch (_: Throwable) {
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
                act.suppressRemoteCloseOnFinish = true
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

        if (dev.name.contains("Desk2XR Spatial Keyboard", ignoreCase = true)) {
            val lastUriCheck = lastInteractedUri
            val streamTarget = (if (lastUriCheck.isNotEmpty()) active[lastUriCheck]?.get() else null)
                ?.takeIf { isAlive(it) && it.isTouchEnabled() }
                ?: active.values.asSequence()
                    .mapNotNull { it.get() }
                    .firstOrNull { isAlive(it) && it.isTouchEnabled() && it.isActivityStarted }
            if (streamTarget != null &&
                PcKeyboardBridge.currentHostId.isNotEmpty() &&
                streamTarget.matchesHostKey(PcKeyboardBridge.currentHostId)
            ) {
                if (streamTarget.softKbPinnedOpen) {
                    streamTarget.dismissSoftKeyboardFromControl(markUserDismissed = false)
                }
                streamTarget.markThisStreamInteracted(switchLauncherTab = false)
                return true
            }
            return false
        }

        var target: StreamPanelSession? = null
        if (isEmbeddedShellKeyboardActive) {
            val emb = embeddedShellSessionRef?.get()
            if (isAlive(emb) && emb!!.isTouchEnabled()) {
                target = emb
            }
        }
        val lastUri = lastInteractedUri
        if (target == null && lastUri.isNotEmpty()) {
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
