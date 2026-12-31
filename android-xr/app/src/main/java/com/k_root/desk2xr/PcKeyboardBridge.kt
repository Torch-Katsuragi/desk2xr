package com.k_root.desk2xr

import android.content.ClipData
import android.content.ClipboardManager
import android.content.ComponentName
import android.content.Context
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.util.Log
import android.view.inputmethod.InputMethodManager
import android.widget.Toast
import java.io.BufferedInputStream
import java.io.OutputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean

object PcKeyboardBridge {
    private const val TAG = "Desk2XR-KB"
    private const val KDK1_MAGIC = 0x4B444B31
    private const val PREF_PREV_DEFAULT_IME = "prev_non_desk2xr_ime"

    const val CMD_HEARTBEAT = 1
    const val CMD_COMMIT_TEXT = 2
    const val CMD_COMPOSING_TEXT = 3
    const val CMD_KEY_ACTION = 4
    const val CMD_HOST_STOPPED = 5
    const val CMD_CLIENT_STOP = 6
    const val CMD_SET_PC_CLIPBOARD = 7
    const val CMD_EDITOR_STATE = 8
    const val CMD_BRIDGE_CAPS = 9
    const val CMD_RAW_KEY = 10
    const val CMD_RAW_MOUSE_DELTA = 11
    const val CMD_CLIPBOARD_CHANGED = 12
    const val CMD_SUMMON_LAUNCHER = 13
    const val CMD_SET_SENSITIVITY = 14
    const val CMD_OPEN_AURA_VOICE = 15
    const val CMD_SET_WIN_H_HOOK = 16
    const val CMD_REMOTE_MOUSE_REL = 17

    private const val PREF_MOUSE_SPEED_PCT = "pc_kb_mouse_speed_pct"
    private const val PREF_WHEEL_SPEED_PCT = "pc_kb_wheel_speed_pct"

    const val EDITOR_FLAG_ACTIVE = 0x0001
    const val EDITOR_FLAG_EXTERNAL_WINDOW = 0x0002
    const val EDITOR_FLAG_REMOTE_STREAM = 0x0004
    const val EDITOR_FLAG_REMOTE_CURSOR_LOCKED = 0x0008
    const val EDITOR_FLAG_LAUNCHER_LOCAL_PASS = 0x0010
    const val EDITOR_FLAG_LAUNCHER_PARK_SHELL = 0x0020
    const val EDITOR_FLAG_VR_LOCAL_MOUSE_PASSTHROUGH = 0x0040

    enum class LauncherDefaultFocusMode {
        NONE,
        LOCAL_MONITOR,
        LOCAL_SHELL_PARK,
        REMOTE_MONITOR,
        REMOTE_SHELL_PARK,
    }

    data class LauncherDefaultFocus(
        val hostKey: String = "",
        val mode: LauncherDefaultFocusMode = LauncherDefaultFocusMode.NONE,
        val targetSessionRef: java.lang.ref.WeakReference<StreamPanelSession>? = null,
    ) {
        fun targetSession(): StreamPanelSession? = targetSessionRef?.get()?.takeIf { it.isAlive }
    }

    const val MOD_SHIFT = 0x0100
    const val MOD_CTRL = 0x0200
    const val MOD_ALT = 0x0400

    const val ACT_BACKSPACE = 1
    const val ACT_DELETE = 2
    const val ACT_ENTER = 3
    const val ACT_TAB = 4
    const val ACT_ESCAPE = 5
    const val ACT_LEFT = 6
    const val ACT_RIGHT = 7
    const val ACT_UP = 8
    const val ACT_DOWN = 9
    const val ACT_HOME = 10
    const val ACT_END = 11
    const val ACT_PAGE_UP = 12
    const val ACT_PAGE_DOWN = 13
    const val ACT_SELECT_ALL = 20
    const val ACT_CUT = 21
    const val ACT_COPY = 22
    const val ACT_PASTE = 23
    const val ACT_UNDO = 24
    const val ACT_REDO = 25

    @Volatile
    var isRunning: Boolean = false
        private set

    @Volatile
    var mouseActive: Boolean = false
        private set

    @Volatile
    var capsReceived: Boolean = false
        private set

    @Volatile
    var clipboardOnly: Boolean = false
        private set

    @Volatile
    private var lastEditorActive: Boolean = false

    @Volatile
    private var lastEffectiveEditorActive: Boolean = false

    @Volatile
    private var lastExternalWindowFocused: Boolean = false

    @Volatile
    private var lastRemoteStreamFocused: Boolean = false
    @Volatile
    private var lastRemoteCursorLocked: Boolean = false
    @Volatile
    private var lastVrLocalMousePassthrough: Boolean = false
    @Volatile
    private var lastVrMouseBtnMask: Int = 0
    @Volatile
    private var lastLauncherLocalPass: Boolean = false
    @Volatile
    private var lastLauncherParkShell: Boolean = false
    @Volatile
    private var lastForwardedRelBtnMask: Int = 0
    @Volatile
    private var lastRemoteStreamRef: java.lang.ref.WeakReference<StreamPanelSession>? = null

    @Volatile
    var launcherDefaultFocus: LauncherDefaultFocus = LauncherDefaultFocus()
        private set

    fun setLauncherDefaultFocus(focus: LauncherDefaultFocus) {
        val prev = launcherDefaultFocus
        val sameTarget = prev.targetSession() === focus.targetSession()
        if (prev.hostKey == focus.hostKey && prev.mode == focus.mode && sameTarget) {
            return
        }
        launcherDefaultFocus = focus
        refreshRemoteStreamFocusState()
    }

    private fun resolveEffectiveRemoteStreamTarget(active: Boolean, externalWindowFocused: Boolean): Pair<StreamPanelSession?, Boolean> {
        if (active && externalWindowFocused) return null to false
        val explicit = StreamWindowRegistry.findFocusedRemoteStream(currentHostId)
        if (explicit != null) return explicit to false
        val ldf = launcherDefaultFocus
        if (!active && !vrKeyboardFocused &&
            (ldf.mode == LauncherDefaultFocusMode.REMOTE_MONITOR || ldf.mode == LauncherDefaultFocusMode.REMOTE_SHELL_PARK) &&
            (currentHostId.isEmpty() || ldf.hostKey != currentHostId)
        ) {
            val sess = ldf.targetSession()
            if (sess != null) return sess to true
        }
        return null to false
    }

    private fun computeLauncherLocalFlags(active: Boolean, remoteFocused: Boolean, vrActiveTarget: Boolean): Pair<Boolean, Boolean> {
        if (active || remoteFocused || vrActiveTarget || isExternalEditorActiveNow()) {
            return false to false
        }
        val ldf = launcherDefaultFocus
        if (currentHostId.isEmpty() || ldf.hostKey != currentHostId) {
            return false to false
        }
        return when (ldf.mode) {
            LauncherDefaultFocusMode.LOCAL_MONITOR -> true to false
            LauncherDefaultFocusMode.LOCAL_SHELL_PARK -> true to true
            else -> false to false
        }
    }

    private data class ForwardedRawKey(
        val vk: Int,
        val scanCode: Int,
        val isExt: Boolean,
        val targetRef: java.lang.ref.WeakReference<StreamPanelSession>,
    )
    private val activeForwardedRawKeys = java.util.concurrent.ConcurrentHashMap<Int, ForwardedRawKey>()

    private fun rawKeyTrackSlot(vk: Int, scanCode: Int, isExt: Boolean): Int {
        return if (scanCode in 1..255) {
            (scanCode and 0xFF) or (if (isExt) 0x100 else 0)
        } else {
            0x200 or (vk and 0xFF) or (if (isExt) 0x100 else 0)
        }
    }

    @Volatile
    var vrKeyboardFocused: Boolean = false
        private set

    @Volatile
    var vrHostKey: String = ""
        private set

    private val activeVrRawKeys = java.util.concurrent.ConcurrentHashMap<Int, Int>()

    private fun isVrMouseTurnActiveNow(): Boolean {
        val ctx = appCtx
        val prefOn = ctx == null || MonitorControlPrefs.isPcvrMouseTurnEnabled(ctx)
        return prefOn && !FullSpaceVrSurfaceController.isVrTextMode()
    }

    fun setVrHostKey(hostKey: String) {
        if (vrHostKey == hostKey) return
        vrHostKey = hostKey
        refreshRemoteStreamFocusState()
    }

    private fun releaseVrMouseButtonsIfHeld() {
        if (lastVrMouseBtnMask != 0) {
            lastVrMouseBtnMask = 0
            FullSpaceVrSurfaceController.sendVrMouseButtons(0)
        }
    }

    private fun releaseAllVrRawKeys() {
        if (activeVrRawKeys.isEmpty()) return
        val keys = ArrayList<Int>(activeVrRawKeys.keys)
        for (k in keys) {
            val vk = activeVrRawKeys.remove(k) ?: continue
            if (vk <= 0) continue
            FullSpaceVrSurfaceController.sendVrKeyEvent(vk, false)
        }
    }

    fun setVrKeyboardFocus(focused: Boolean) {
        val prev = vrKeyboardFocused
        vrKeyboardFocused = focused
        if (!focused) {
            releaseAllVrRawKeys()
            releaseVrMouseButtonsIfHeld()
        }
        if (prev != focused || focused) {
            refreshRemoteStreamFocusState()
        }
    }

    fun releaseAllForwardedRawKeys() {
        if (activeForwardedRawKeys.isEmpty()) return
        val keys = ArrayList<Int>(activeForwardedRawKeys.keys)
        for (k in keys) {
            val entry = activeForwardedRawKeys.remove(k) ?: continue
            val act = entry.targetRef.get()
            if (act != null && act.isAlive) {
                act.handleForwardedPcRawKey(entry.vk, entry.scanCode, false, entry.isExt, bypassFocusGuard = true)
            }
        }
    }

    private val stopFlag = AtomicBoolean(true)
    private var activeSock: Socket? = null
    private var netThread: Thread? = null
    private val sendQueue = LinkedBlockingQueue<ByteArray>()
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val mainHandler = Handler(Looper.getMainLooper())

    @Volatile
    private var appCtx: Context? = null
    @Volatile
    private var cachedMouseSpeedPct: Int = 100
    @Volatile
    private var cachedWheelSpeedPct: Int = 100
    @Volatile
    var currentHostId: String = ""
        private set
    @Volatile
    var currentHostName: String = ""
        private set
    @Volatile
    private var currentIp: String = ""
    @Volatile
    private var currentPort: Int = Desk2XRProtocol.DEFAULT_TCP_PORT
    @Volatile
    private var currentToken: String = ""
    @Volatile
    private var currentAdbPort: Int = 0

    fun addListener(l: () -> Unit) {
        listeners.add(l)
    }

    fun removeListener(l: () -> Unit) {
        listeners.remove(l)
    }

    private fun notifyListeners() {
        mainHandler.post {
            for (l in listeners) l.invoke()
        }
    }

    fun init(context: Context) {
        val ac = context.applicationContext
        appCtx = ac
        val sp = ac.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
        cachedMouseSpeedPct = sp.getInt(PREF_MOUSE_SPEED_PCT, 100).coerceIn(25, 300)
        cachedWheelSpeedPct = sp.getInt(PREF_WHEEL_SPEED_PCT, 100).coerceIn(25, 250)
    }

    fun getMouseSpeedPct(context: Context? = null): Int {
        val c = context?.applicationContext ?: appCtx
        if (c != null) {
            cachedMouseSpeedPct = c.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                .getInt(PREF_MOUSE_SPEED_PCT, 100).coerceIn(25, 300)
        }
        return cachedMouseSpeedPct
    }

    fun getWheelSpeedPct(context: Context? = null): Int {
        val c = context?.applicationContext ?: appCtx
        if (c != null) {
            cachedWheelSpeedPct = c.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                .getInt(PREF_WHEEL_SPEED_PCT, 100).coerceIn(25, 250)
        }
        return cachedWheelSpeedPct
    }

    fun setSensitivityPrefs(context: Context, mousePct: Int, wheelPct: Int, persist: Boolean = true) {
        val ac = context.applicationContext
        appCtx = ac
        val m = mousePct.coerceIn(25, 300)
        val w = wheelPct.coerceIn(25, 250)
        cachedMouseSpeedPct = m
        cachedWheelSpeedPct = w
        if (persist) {
            ac.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                .edit()
                .putInt(PREF_MOUSE_SPEED_PCT, m)
                .putInt(PREF_WHEEL_SPEED_PCT, w)
                .apply()
        }
        if (isRunning) {
            sendQueue.offer(buildSensitivityPacket(m, w))
        }
    }

    private fun buildSensitivityPacket(mousePct: Int, wheelPct: Int): ByteArray {
        val payload = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN)
            .putShort(mousePct.coerceIn(25, 300).toShort())
            .putShort(wheelPct.coerceIn(25, 250).toShort())
            .array()
        return buildPacket(CMD_SET_SENSITIVITY, 0, payload)
    }

    private fun desk2xrImeComponent(context: Context): ComponentName =
        ComponentName(context, PcKeyboardImeService::class.java)

    fun desk2xrImeId(context: Context): String =
        desk2xrImeComponent(context).flattenToShortString()

    fun hasWriteSecureSettings(context: Context): Boolean =
        context.checkSelfPermission(android.Manifest.permission.WRITE_SECURE_SETTINGS) ==
            android.content.pm.PackageManager.PERMISSION_GRANTED

    private fun isVoiceOnlyIme(id: String): Boolean =
        id.contains("VoiceInputMethodService", ignoreCase = true) ||
            id.contains("voiceime", ignoreCase = true)

    fun saveCurrentImeIfExternal(context: Context) {
        if (appCtx == null) appCtx = context.applicationContext
        val cur = Settings.Secure.getString(context.contentResolver, Settings.Secure.DEFAULT_INPUT_METHOD)
        if (!cur.isNullOrBlank() &&
            ComponentName.unflattenFromString(cur) != desk2xrImeComponent(context) &&
            !isVoiceOnlyIme(cur)
        ) {
            context.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                .edit()
                .putString(PREF_PREV_DEFAULT_IME, cur)
                .apply()
        }
    }

    fun trySelectImeSilently(context: Context): Boolean {
        if (appCtx == null) appCtx = context.applicationContext
        saveCurrentImeIfExternal(context)
        if (isImeSelected(context)) return true
        if (!hasWriteSecureSettings(context)) return false
        return try {
            val cr = context.contentResolver
            val imeComp = desk2xrImeComponent(context)
            val imeId = desk2xrImeId(context)
            val alreadyEnabled = isImeEnabled(context)
            if (!alreadyEnabled) {
                try {
                    val enabled = Settings.Secure.getString(cr, Settings.Secure.ENABLED_INPUT_METHODS) ?: ""
                    val listed = enabled.split(':').any {
                        ComponentName.unflattenFromString(it.substringBefore(';')) == imeComp
                    }
                    if (!listed) {
                        val nextEnabled = if (enabled.isBlank()) imeId else "$enabled:$imeId"
                        Settings.Secure.putString(cr, Settings.Secure.ENABLED_INPUT_METHODS, nextEnabled)
                    }
                } catch (_: Throwable) {
                }
            }
            Settings.Secure.putString(cr, Settings.Secure.DEFAULT_INPUT_METHOD, imeId)
            isImeSelected(context)
        } catch (t: Throwable) {
            Log.w(TAG, "Silent IME select failed: ${t.message}")
            false
        }
    }

    private fun pickBestVisualIme(candidates: List<String>, saved: String?): String? {
        if (!saved.isNullOrBlank()) {
            val savedComp = ComponentName.unflattenFromString(saved)
            val matches = candidates.isEmpty() || candidates.any { ComponentName.unflattenFromString(it) == savedComp }
            if (matches && !isVoiceOnlyIme(saved)) return saved
        }
        return candidates.firstOrNull {
            !isVoiceOnlyIme(it) && (it.contains("latin", ignoreCase = true) || it.contains("gboard", ignoreCase = true))
        } ?: candidates.firstOrNull { !isVoiceOnlyIme(it) }
            ?: candidates.firstOrNull()
    }

    class VisualImeSwitchResult(val ready: Boolean, val switchedNow: Boolean)

    private fun removeOwnImeFromEnabledListIfPossible(context: Context) {
        if (!hasWriteSecureSettings(context)) return
        try {
            val imeComp = desk2xrImeComponent(context)
            val imm = context.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
            if (imm != null && imm.enabledInputMethodList.none { it.component == imeComp }) {
                return
            }
            val cr = context.contentResolver
            val enabled = Settings.Secure.getString(cr, Settings.Secure.ENABLED_INPUT_METHODS).orEmpty()
            if (enabled.isBlank()) return
            val parts = enabled.split(':').filter { it.isNotBlank() }
            val filtered = parts.filter {
                ComponentName.unflattenFromString(it.substringBefore(';').trim()) != imeComp
            }
            if (filtered.isNotEmpty() && filtered.size < parts.size) {
                Settings.Secure.putString(cr, Settings.Secure.ENABLED_INPUT_METHODS, filtered.joinToString(":"))
            }
        } catch (t: Throwable) {
            Log.w(TAG, "removeOwnImeFromEnabledListIfPossible failed: ${t.message}")
        }
    }

    private fun ensureImePresentInEnabledListIfPossible(context: Context, imeId: String) {
        if (!hasWriteSecureSettings(context) || imeId.isBlank()) return
        try {
            val cr = context.contentResolver
            val targetComp = ComponentName.unflattenFromString(imeId.substringBefore(';').trim()) ?: return
            val enabled = Settings.Secure.getString(cr, Settings.Secure.ENABLED_INPUT_METHODS).orEmpty()
            val alreadyListed = enabled.split(':').any {
                ComponentName.unflattenFromString(it.substringBefore(';').trim()) == targetComp
            }
            if (!alreadyListed) {
                val nextEnabled = if (enabled.isBlank()) imeId else "$enabled:$imeId"
                Settings.Secure.putString(cr, Settings.Secure.ENABLED_INPUT_METHODS, nextEnabled)
            }
        } catch (t: Throwable) {
            Log.w(TAG, "ensureImePresentInEnabledListIfPossible failed: ${t.message}")
        }
    }

    fun ensureNativeVisualImeSelectedWithInfo(context: Context): VisualImeSwitchResult {
        if (appCtx == null) appCtx = context.applicationContext
        val cr = context.contentResolver
        val cur = Settings.Secure.getString(cr, Settings.Secure.DEFAULT_INPUT_METHOD).orEmpty()
        val hasWss = hasWriteSecureSettings(context)
        if (hasWss) {
            runCatching {
                val curShowHard = Settings.Secure.getInt(cr, "show_ime_with_hard_keyboard", 0)
                if (curShowHard != 1) {
                    Settings.Secure.putInt(cr, "show_ime_with_hard_keyboard", 1)
                }
            }
        }
        val needSwitch = isImeSelected(context) || isVoiceOnlyIme(cur) || cur.isBlank()
        if (!needSwitch) {
            if (hasWss) {
                removeOwnImeFromEnabledListIfPossible(context)
            }
            return VisualImeSwitchResult(ready = true, switchedNow = false)
        }
        var switchedNow = false
        if (hasWss) {
            try {
                val imeComp = desk2xrImeComponent(context)
                val imm = context.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
                val enabledCandidates = imm?.enabledInputMethodList
                    ?.map { it.id.trim() }
                    ?.filter { it.isNotEmpty() && ComponentName.unflattenFromString(it) != imeComp }
                    .orEmpty()
                val installedCandidates = imm?.inputMethodList
                    ?.map { it.id.trim() }
                    ?.filter { it.isNotEmpty() && ComponentName.unflattenFromString(it) != imeComp }
                    .orEmpty()
                val candidates = LinkedHashSet<String>().apply {
                    addAll(enabledCandidates)
                    addAll(installedCandidates)
                }.toList().ifEmpty {
                    runCatching {
                        (Settings.Secure.getString(cr, Settings.Secure.ENABLED_INPUT_METHODS) ?: "")
                            .split(':')
                            .map { it.substringBefore(';').trim() }
                            .filter { it.isNotEmpty() && ComponentName.unflattenFromString(it) != imeComp }
                    }.getOrDefault(emptyList())
                }
                val saved = context.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                    .getString(PREF_PREV_DEFAULT_IME, null)
                val target = pickBestVisualIme(candidates, saved)
                if (!target.isNullOrBlank()) {
                    ensureImePresentInEnabledListIfPossible(context, target)
                    if (ComponentName.unflattenFromString(cur) != ComponentName.unflattenFromString(target)) {
                        Settings.Secure.putString(cr, Settings.Secure.DEFAULT_INPUT_METHOD, target)
                        switchedNow = true
                    }
                    removeOwnImeFromEnabledListIfPossible(context)
                }
            } catch (t: Throwable) {
                Log.w(TAG, "ensureNativeVisualImeSelectedWithInfo failed: ${t.message}")
            }
        } else if (isImeSelected(context)) {
            if (PcKeyboardImeService.activeInstance?.restorePreviousKeyboardQuietly() == true) {
                switchedNow = true
            }
        }
        val after = Settings.Secure.getString(cr, Settings.Secure.DEFAULT_INPUT_METHOD).orEmpty()
        val ready = !isImeSelected(context) && !isVoiceOnlyIme(after) && after.isNotBlank()
        return VisualImeSwitchResult(ready = ready, switchedNow = switchedNow)
    }

    fun ensureNativeVisualImeSelected(context: Context): Boolean =
        ensureNativeVisualImeSelectedWithInfo(context).ready

    fun restorePreviousImeSilently(context: Context? = null): Boolean {
        if (context != null) appCtx = context.applicationContext
        val ctx = context ?: appCtx
        if (ctx == null) {
            val ime = PcKeyboardImeService.activeInstance
            return ime != null && ime.restorePreviousKeyboardQuietly()
        }
        if (!isImeSelected(ctx)) return true
        val saved = ctx.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
            .getString(PREF_PREV_DEFAULT_IME, null)
        if (hasWriteSecureSettings(ctx)) {
            try {
                val cr = ctx.contentResolver
                val imeComp = desk2xrImeComponent(ctx)
                val imm = ctx.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
                var candidates = imm?.enabledInputMethodList
                    ?.map { it.id.trim() }
                    ?.filter { it.isNotEmpty() && ComponentName.unflattenFromString(it) != imeComp }
                    .orEmpty()
                if (candidates.isEmpty()) {
                    try {
                        val enabled = Settings.Secure.getString(cr, Settings.Secure.ENABLED_INPUT_METHODS) ?: ""
                        candidates = enabled.split(':')
                            .map { it.substringBefore(';').trim() }
                            .filter { it.isNotEmpty() && ComponentName.unflattenFromString(it) != imeComp }
                    } catch (_: Throwable) {
                    }
                }
                val target = pickBestVisualIme(candidates, saved)
                if (!target.isNullOrBlank()) {
                    ensureImePresentInEnabledListIfPossible(ctx, target)
                    Settings.Secure.putString(cr, Settings.Secure.DEFAULT_INPUT_METHOD, target)
                    removeOwnImeFromEnabledListIfPossible(ctx)
                    if (!isImeSelected(ctx)) return true
                }
            } catch (t: Throwable) {
                Log.w(TAG, "Silent IME restore failed: ${t.message}")
            }
        }
        val ime = PcKeyboardImeService.activeInstance
        if (ime != null && ime.restorePreviousKeyboardQuietly()) {
            return true
        }
        return false
    }

    fun ensureRestoredIfInactive(context: Context): Boolean {
        init(context)
        if (isRunning && !clipboardOnly) return false
        if (!isImeSelected(context)) return true
        return restorePreviousImeSilently(context)
    }

    fun isImeEnabled(context: Context): Boolean {
        if (appCtx == null) appCtx = context.applicationContext
        val imm = context.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager ?: return false
        val targetPkg = context.packageName
        val targetCls = PcKeyboardImeService::class.java.name
        return imm.enabledInputMethodList.any {
            it.packageName == targetPkg && it.serviceName == targetCls
        }
    }

    fun isImeSelected(context: Context): Boolean {
        if (appCtx == null) appCtx = context.applicationContext
        val current = Settings.Secure.getString(context.contentResolver, Settings.Secure.DEFAULT_INPUT_METHOD) ?: return false
        val expected = ComponentName(context, PcKeyboardImeService::class.java)
        val parsed = ComponentName.unflattenFromString(current)
        return parsed == expected
    }

    fun isActiveForHost(hostKey: String): Boolean =
        isRunning && (currentHostId.isEmpty() || hostKey.isEmpty() || currentHostId == hostKey)

    fun isActiveForOtherHost(hostKey: String): Boolean =
        isRunning && currentHostId.isNotEmpty() && hostKey.isNotEmpty() && currentHostId != hostKey

    @Synchronized
    fun start(
        ip: String,
        port: Int,
        token: String,
        context: Context,
        hostId: String = "",
        clipOnly: Boolean = false,
        hostName: String = "",
        adbPort: Int = 0,
    ) {
        if (ip.isEmpty() || token.isEmpty()) return
        appCtx = context.applicationContext

        stopSessionLocked(sendStopPacket = true, restoreKeyboard = false)

        currentHostId = hostId.ifEmpty { ip }
        currentHostName = hostName.ifEmpty { ip }
        currentIp = ip
        currentPort = port
        currentToken = token
        currentAdbPort = adbPort
        clipboardOnly = clipOnly
        capsReceived = false

        stopFlag.set(false)
        isRunning = true
        sendQueue.clear()
        notifyListeners()

        netThread = Thread {
            runBridgeLoop()
        }.apply {
            isDaemon = true
            start()
        }
    }

    @Synchronized
    fun stop(restoreKeyboard: Boolean = false, context: Context? = null, silent: Boolean = false) {
        if (context != null) appCtx = context.applicationContext
        val ctx = context?.applicationContext ?: appCtx
        val wasRunning = isRunning
        stopSessionLocked(sendStopPacket = true, restoreKeyboard = restoreKeyboard, context = ctx)
        if (wasRunning && !silent) {
            if (ctx != null) {
                mainHandler.post {
                    Toast.makeText(ctx, AppI18n.s(ctx).pcKbStoppedToast, Toast.LENGTH_SHORT).show()
                }
            }
        }
    }

    fun notifyTransportSwitched(
        newIp: String,
        newToken: String,
        context: Context? = null,
        hostId: String = "",
    ) {
        if (currentHostId.isNotEmpty() && hostId.isNotEmpty() && currentHostId != hostId) return
        if (context != null) appCtx = context.applicationContext
        if (hostId.isNotEmpty()) currentHostId = hostId
        if (newIp.isNotEmpty() && newIp != currentIp) {
            currentIp = newIp
            if (newToken.isNotEmpty()) currentToken = newToken
            if (isRunning) {
                Thread {
                    try { activeSock?.close() } catch (_: Exception) {}
                }.start()
            }
        }
    }

    fun activeSyncEndpoint(): ClipboardSyncCoordinator.SyncHostEndpoint? {
        val ip = currentIp
        val tok = currentToken
        val key = currentHostId.ifEmpty { ip }
        if (!isRunning || key.isEmpty() || ip.isEmpty() || tok.isEmpty()) return null
        return ClipboardSyncCoordinator.SyncHostEndpoint(key, ip, currentPort, tok)
    }

    fun sendSetPcClipboard(text: String) {
        if (!isRunning || text.isEmpty()) return
        sendQueue.offer(buildPacket(CMD_SET_PC_CLIPBOARD, 0, text.toByteArray(Charsets.UTF_8)))
    }

    fun sendWinHInterceptState(enabled: Boolean) {
        if (!isRunning) return
        sendQueue.offer(buildPacket(CMD_SET_WIN_H_HOOK, if (enabled) 1 else 0, ByteArray(0)))
    }

    fun isExternalEditorActiveNow(): Boolean =
        lastEditorActive && lastExternalWindowFocused

    private fun releaseForwardedRelMouseButtons(target: StreamPanelSession?) {
        if (lastForwardedRelBtnMask == 0) return
        lastForwardedRelBtnMask = 0
        if (target != null && target.isAlive) {
            target.handleForwardedRemoteRelativeMouse(0, true, 0, 0, 0, 0)
        }
    }

    fun refreshRemoteStreamFocusState() {
        val prevEffectiveEditor = lastEffectiveEditorActive
        val prevRemote = lastRemoteStreamFocused
        val prevRemoteLocked = lastRemoteCursorLocked
        val prevVrMousePass = lastVrLocalMousePassthrough
        val prevLocalPass = lastLauncherLocalPass
        val prevParkShell = lastLauncherParkShell
        val prevTarget = lastRemoteStreamRef?.get()
        val vrTextHud = FullSpaceSessionController.isVrTextHudActive()
        val effectiveEditorActive = lastEditorActive || vrTextHud
        val (curTarget, fromLauncherDefault) = resolveEffectiveRemoteStreamTarget(
            effectiveEditorActive,
            lastExternalWindowFocused
        )
        val vrActiveTarget = vrKeyboardFocused && FullSpaceVrSurfaceController.isActive() &&
            !isExternalEditorActiveNow() && !vrTextHud && !FullSpaceSessionController.isVrTextInputFocused()
        val vrMouseTurnActive = vrActiveTarget && isVrMouseTurnActiveNow()
        val vrLocalMousePassthrough = vrActiveTarget && !vrMouseTurnActive && vrHostKey.isNotEmpty() && currentHostId == vrHostKey
        if (!vrMouseTurnActive) {
            releaseVrMouseButtonsIfHeld()
        }
        val remoteFocused = (curTarget != null) || vrActiveTarget
        val remoteLocked = (!fromLauncherDefault && (curTarget != null) && (curTarget.isHostCursorLocked == true)) || vrMouseTurnActive
        val (localPass, parkShell) = computeLauncherLocalFlags(effectiveEditorActive, remoteFocused, vrActiveTarget)
        lastEffectiveEditorActive = effectiveEditorActive
        lastRemoteStreamFocused = remoteFocused
        lastRemoteCursorLocked = remoteLocked
        lastVrLocalMousePassthrough = vrLocalMousePassthrough
        lastLauncherLocalPass = localPass
        lastLauncherParkShell = parkShell
        lastRemoteStreamRef = curTarget?.let { java.lang.ref.WeakReference(it) }
        if ((prevRemote && !remoteFocused) || (prevTarget != null && prevTarget !== curTarget)) {
            releaseAllForwardedRawKeys()
            releaseForwardedRelMouseButtons(prevTarget)
        } else if (prevRemoteLocked && !remoteLocked) {
            releaseForwardedRelMouseButtons(curTarget ?: prevTarget)
        }
        if (effectiveEditorActive != prevEffectiveEditor ||
            remoteFocused != prevRemote || remoteLocked != prevRemoteLocked ||
            vrLocalMousePassthrough != prevVrMousePass ||
            localPass != prevLocalPass || parkShell != prevParkShell
        ) {
            if (!isRunning) return
            sendEditorState(lastEditorActive, lastExternalWindowFocused)
        }
    }

    fun sendEditorState(active: Boolean, externalWindowFocused: Boolean = lastExternalWindowFocused) {
        lastEditorActive = active
        lastExternalWindowFocused = externalWindowFocused
        if (active && externalWindowFocused) {
            StreamWindowRegistry.clearInteractedStreamFocus()
        }
        val prevRemote = lastRemoteStreamFocused
        val prevRemoteLocked = lastRemoteCursorLocked
        val prevTarget = lastRemoteStreamRef?.get()
        val vrTextHud = FullSpaceSessionController.isVrTextHudActive()
        val effectiveEditorActive = active || vrTextHud
        lastEffectiveEditorActive = effectiveEditorActive
        val (curTarget, fromLauncherDefault) = resolveEffectiveRemoteStreamTarget(effectiveEditorActive, externalWindowFocused)
        val vrActiveTarget = vrKeyboardFocused && FullSpaceVrSurfaceController.isActive() &&
            !(effectiveEditorActive && externalWindowFocused) && !vrTextHud && !FullSpaceSessionController.isVrTextInputFocused()
        val vrMouseTurnActive = vrActiveTarget && isVrMouseTurnActiveNow()
        val vrLocalMousePassthrough = vrActiveTarget && !vrMouseTurnActive && vrHostKey.isNotEmpty() && currentHostId == vrHostKey
        if (!vrMouseTurnActive) {
            releaseVrMouseButtonsIfHeld()
        }
        val remoteFocused = (curTarget != null) || vrActiveTarget
        val remoteLocked = (!fromLauncherDefault && (curTarget != null) && (curTarget.isHostCursorLocked == true)) || vrMouseTurnActive
        lastRemoteStreamFocused = remoteFocused
        lastRemoteCursorLocked = remoteLocked
        lastVrLocalMousePassthrough = vrLocalMousePassthrough
        lastRemoteStreamRef = curTarget?.let { java.lang.ref.WeakReference(it) }
        if ((prevRemote && !remoteFocused) || (prevTarget != null && prevTarget !== curTarget)) {
            releaseAllForwardedRawKeys()
            releaseForwardedRelMouseButtons(prevTarget)
        } else if (prevRemoteLocked && !remoteLocked) {
            releaseForwardedRelMouseButtons(curTarget ?: prevTarget)
        }
        if (!isRunning) return
        val (localPass, parkShell) = computeLauncherLocalFlags(effectiveEditorActive, remoteFocused, vrActiveTarget)
        lastLauncherLocalPass = localPass
        lastLauncherParkShell = parkShell
        val flags = (if (effectiveEditorActive) EDITOR_FLAG_ACTIVE else 0) or
            (if (externalWindowFocused) EDITOR_FLAG_EXTERNAL_WINDOW else 0) or
            (if (remoteFocused) EDITOR_FLAG_REMOTE_STREAM else 0) or
            (if (remoteLocked) EDITOR_FLAG_REMOTE_CURSOR_LOCKED else 0) or
            (if (localPass) EDITOR_FLAG_LAUNCHER_LOCAL_PASS else 0) or
            (if (parkShell) EDITOR_FLAG_LAUNCHER_PARK_SHELL else 0) or
            (if (vrLocalMousePassthrough) EDITOR_FLAG_VR_LOCAL_MOUSE_PASSTHROUGH else 0)
        sendQueue.offer(buildPacket(CMD_EDITOR_STATE, flags, ByteArray(0)))
    }

    private fun stopSessionLocked(
        sendStopPacket: Boolean,
        restoreKeyboard: Boolean,
        context: Context? = appCtx,
    ) {
        val prevTarget = lastRemoteStreamRef?.get()
        stopFlag.set(true)
        isRunning = false
        mouseActive = false
        capsReceived = false
        lastEffectiveEditorActive = false
        lastRemoteStreamFocused = false
        lastRemoteCursorLocked = false
        lastVrLocalMousePassthrough = false
        lastLauncherLocalPass = false
        lastLauncherParkShell = false
        lastRemoteStreamRef = null
        releaseAllVrRawKeys()
        releaseVrMouseButtonsIfHeld()
        releaseAllForwardedRawKeys()
        releaseForwardedRelMouseButtons(prevTarget)
        currentHostId = ""
        currentHostName = ""
        currentAdbPort = 0
        if (sendStopPacket) {
            val s = activeSock
            if (s != null && !s.isClosed) {
                Thread {
                    try {
                        s.getOutputStream().write(buildPacket(CMD_CLIENT_STOP, 0, ByteArray(0)))
                        s.getOutputStream().flush()
                    } catch (_: Exception) {
                    } finally {
                        try { s.close() } catch (_: Exception) {}
                    }
                }.start()
            }
        } else {
            try { activeSock?.close() } catch (_: Exception) {}
        }
        activeSock = null
        sendQueue.clear()
        if (restoreKeyboard) {
            val targetCtx = context ?: appCtx
            if (Looper.myLooper() == Looper.getMainLooper()) {
                restorePreviousImeSilently(targetCtx)
            } else {
                mainHandler.post {
                    restorePreviousImeSilently(targetCtx ?: appCtx)
                }
            }
        }
        notifyListeners()
    }

    private fun runBridgeLoop() {
        val hdrBuf = ByteArray(12)
        while (!stopFlag.get()) {
            var sock: Socket? = null
            var hbThread: Thread? = null
            var wrThread: Thread? = null
            try {
                val s = Desk2XRNet.connectTcp(currentIp, currentPort, 5000) { cs ->
                    activeSock = cs
                }
                s.tcpNoDelay = true
                s.soTimeout = 7000
                sock = s
                activeSock = s

                val encTok = URLEncoder.encode(currentToken, "UTF-8")
                val adbPortQuery = if (currentAdbPort > 0) "&adb_port=$currentAdbPort" else ""
                val mPct = getMouseSpeedPct(appCtx)
                val wPct = getWheelSpeedPct(appCtx)
                val req = (
                    "GET /kb_bridge?token=$encTok$adbPortQuery&mouse_pct=$mPct&wheel_pct=$wPct HTTP/1.1\r\n" +
                        "Host: $currentIp:$currentPort\r\n\r\n"
                    ).toByteArray(Charsets.US_ASCII)
                val out: OutputStream = s.getOutputStream()
                out.write(req)
                out.flush()

                val input = BufferedInputStream(s.getInputStream(), 8192)
                val httpBuf = ByteArray(2048)
                var httpLen = 0
                var hdrDone = false
                while (!hdrDone && httpLen < httpBuf.size) {
                    val b = input.read()
                    if (b < 0) break
                    httpBuf[httpLen++] = b.toByte()
                    if (httpLen >= 4 &&
                        httpBuf[httpLen - 4] == '\r'.code.toByte() &&
                        httpBuf[httpLen - 3] == '\n'.code.toByte() &&
                        httpBuf[httpLen - 2] == '\r'.code.toByte() &&
                        httpBuf[httpLen - 1] == '\n'.code.toByte()
                    ) {
                        hdrDone = true
                    }
                }
                val httpResp = String(httpBuf, 0, httpLen, Charsets.US_ASCII)
                if (!hdrDone || !httpResp.contains("200 OK")) {
                    break
                }
                sendQueue.offer(buildSensitivityPacket(mPct, wPct))
                sendQueue.offer(
                    buildPacket(
                        CMD_SET_WIN_H_HOOK,
                        if (AuraVoiceTypingController.isInterceptWinHEnabled(appCtx)) 1 else 0,
                        ByteArray(0),
                    )
                )

                wrThread = Thread {
                    try {
                        while (!stopFlag.get() && !s.isClosed) {
                            val pkt = sendQueue.poll(300, TimeUnit.MILLISECONDS) ?: continue
                            out.write(pkt)
                            out.flush()
                        }
                    } catch (_: Exception) {}
                }.apply { isDaemon = true; start() }

                hbThread = Thread {
                    try {
                        while (!stopFlag.get() && !s.isClosed) {
                            sendQueue.offer(buildPacket(CMD_HEARTBEAT, 0, ByteArray(0)))
                            Thread.sleep(1500)
                        }
                    } catch (_: Exception) {}
                }.apply { isDaemon = true; start() }

                val initVrTextHud = FullSpaceSessionController.isVrTextHudActive()
                val initEffectiveEditorActive = lastEditorActive || initVrTextHud
                lastEffectiveEditorActive = initEffectiveEditorActive
                val (initRemoteTarget, initFromDefault) = resolveEffectiveRemoteStreamTarget(
                    initEffectiveEditorActive,
                    lastExternalWindowFocused
                )
                val vrActiveTarget = vrKeyboardFocused && FullSpaceVrSurfaceController.isActive() &&
                    !isExternalEditorActiveNow() && !initVrTextHud && !FullSpaceSessionController.isVrTextInputFocused()
                val vrMouseTurnActive = vrActiveTarget && isVrMouseTurnActiveNow()
                val vrLocalMousePassthrough = vrActiveTarget && !vrMouseTurnActive && vrHostKey.isNotEmpty() && currentHostId == vrHostKey
                val remoteFocused = (initRemoteTarget != null) || vrActiveTarget
                val remoteLocked = (!initFromDefault && (initRemoteTarget != null) && (initRemoteTarget.isHostCursorLocked == true)) || vrMouseTurnActive
                lastRemoteStreamFocused = remoteFocused
                lastRemoteCursorLocked = remoteLocked
                lastVrLocalMousePassthrough = vrLocalMousePassthrough
                lastRemoteStreamRef = initRemoteTarget?.let { java.lang.ref.WeakReference(it) }
                val (initLocalPass, initParkShell) = computeLauncherLocalFlags(initEffectiveEditorActive, remoteFocused, vrActiveTarget)
                lastLauncherLocalPass = initLocalPass
                lastLauncherParkShell = initParkShell
                val initFlags = (if (initEffectiveEditorActive) EDITOR_FLAG_ACTIVE else 0) or
                    (if (lastExternalWindowFocused) EDITOR_FLAG_EXTERNAL_WINDOW else 0) or
                    (if (remoteFocused) EDITOR_FLAG_REMOTE_STREAM else 0) or
                    (if (remoteLocked) EDITOR_FLAG_REMOTE_CURSOR_LOCKED else 0) or
                    (if (initLocalPass) EDITOR_FLAG_LAUNCHER_LOCAL_PASS else 0) or
                    (if (initParkShell) EDITOR_FLAG_LAUNCHER_PARK_SHELL else 0) or
                    (if (vrLocalMousePassthrough) EDITOR_FLAG_VR_LOCAL_MOUSE_PASSTHROUGH else 0)
                sendQueue.offer(buildPacket(CMD_EDITOR_STATE, initFlags, ByteArray(0)))

                while (!stopFlag.get()) {
                    if (!Desk2XRProtocol.readExact(input, hdrBuf, 12)) break
                    val bb = ByteBuffer.wrap(hdrBuf).order(ByteOrder.LITTLE_ENDIAN)
                    val magic = bb.getInt()
                    if (magic != KDK1_MAGIC) break
                    val cmd = bb.getShort().toInt() and 0xFFFF
                    val arg1 = bb.getShort().toInt() and 0xFFFF
                    val payloadLen = bb.getInt()
                    if (payloadLen < 0 || payloadLen > 65536) break
                    val payloadBytes = if (payloadLen > 0) {
                        ByteArray(payloadLen).also {
                            if (!Desk2XRProtocol.readExact(input, it, payloadLen)) throw IllegalStateException("eof")
                        }
                    } else {
                        ByteArray(0)
                    }

                    if (cmd == CMD_HOST_STOPPED) {
                        releaseAllVrRawKeys()
                        releaseAllForwardedRawKeys()
                        stopFlag.set(true)
                        isRunning = false
                        mouseActive = false
                        mainHandler.post {
                            val ctx = appCtx
                            if (ctx != null) {
                                Toast.makeText(ctx, AppI18n.s(ctx).pcKbStoppedToast, Toast.LENGTH_SHORT).show()
                            }
                            restorePreviousImeSilently(appCtx)
                        }
                        notifyListeners()
                        return
                    }

                    if (cmd == CMD_BRIDGE_CAPS) {
                        mouseActive = (arg1 and 0x02) != 0
                        capsReceived = true
                        if (mouseActive && !clipboardOnly) {
                            val ctx = appCtx
                            val hk = currentHostId
                            if (ctx != null && hk.isNotEmpty()) {
                                HostDisplayProfileStore.setSavedKbShareEnabled(ctx, hk, true)
                            }
                        }
                        notifyListeners()
                        continue
                    }

                    if (cmd == CMD_RAW_KEY) {
                        val vk = arg1 and 0xFF
                        val isDown = (arg1 and 0x0100) != 0
                        val isExt = (arg1 and 0x0200) != 0
                        val scanCode = if (payloadBytes.size >= 2) {
                            (payloadBytes[0].toInt() and 0xFF) or ((payloadBytes[1].toInt() and 0xFF) shl 8)
                        } else {
                            0
                        }
                        val slot = rawKeyTrackSlot(vk, scanCode, isExt)
                        if ((vrKeyboardFocused || FullSpaceSessionController.isVrTextModeOverlayOpen()) &&
                            FullSpaceVrSurfaceController.isActive()
                        ) {
                            val shiftHeld = activeVrRawKeys.values.any { it == 0x10 || it == 0xA0 || it == 0xA1 }
                            if (isDown && vk == 0x71 && !shiftHeld) { // VK_F2 (without Shift): toggle KB: Move / KB: Type (+ input bar)
                                if (!activeVrRawKeys.containsKey(slot)) {
                                    activeVrRawKeys[slot] = -vk
                                    FullSpaceSessionController.toggleVrTextModeFromInput()
                                }
                                continue
                            }
                            if (!isDown && (activeVrRawKeys[slot] ?: 0) < 0) {
                                activeVrRawKeys.remove(slot)
                                continue
                            }
                            if (vrKeyboardFocused && !FullSpaceSessionController.isVrTextHudActive() && !FullSpaceSessionController.isVrTextInputFocused()) {
                                if (isDown) {
                                    if ((activeVrRawKeys[slot] ?: 0) < 0) continue
                                    activeVrRawKeys[slot] = vk
                                    FullSpaceVrSurfaceController.sendVrKeyEvent(vk, true, isExt)
                                } else {
                                    val trackedVk = activeVrRawKeys.remove(slot) ?: vk
                                    if (trackedVk > 0) {
                                        FullSpaceVrSurfaceController.sendVrKeyEvent(trackedVk, false, isExt)
                                    }
                                }
                                continue
                            }
                        }
                        if (isDown) {
                            val (target, fromDefault) = resolveEffectiveRemoteStreamTarget(
                                lastEditorActive,
                                lastExternalWindowFocused
                            )
                            if (target != null) {
                                activeForwardedRawKeys[slot] = ForwardedRawKey(
                                    vk, scanCode, isExt, java.lang.ref.WeakReference(target)
                                )
                                target.handleForwardedPcRawKey(vk, scanCode, true, isExt, bypassFocusGuard = fromDefault)
                            }
                        } else {
                            val tracked = activeForwardedRawKeys.remove(slot)?.targetRef?.get()
                            val target = if (tracked != null && !tracked.isFinishing && !tracked.isDestroyed) {
                                tracked
                            } else {
                                resolveEffectiveRemoteStreamTarget(
                                    lastEditorActive,
                                    lastExternalWindowFocused
                                ).first
                            }
                            target?.handleForwardedPcRawKey(vk, scanCode, false, isExt, bypassFocusGuard = true)
                        }
                        continue
                    }

                    if (cmd == CMD_REMOTE_MOUSE_REL) {
                        if (payloadBytes.size >= 6) {
                            val dbb = ByteBuffer.wrap(payloadBytes, 0, 6).order(ByteOrder.LITTLE_ENDIAN)
                            val dx = dbb.short.toInt()
                            val dy = dbb.short.toInt()
                            val wSteps = dbb.get().toInt()
                            val hwSteps = dbb.get().toInt()
                            val hasBtn = (arg1 and Desk2XRProtocol.REL_MOUSE_HAS_BTN_MASK) != 0
                            val btnMask = arg1 and Desk2XRProtocol.REL_MOUSE_BTN_MASK
                            if (vrKeyboardFocused && FullSpaceVrSurfaceController.isActive()) {
                                if (isVrMouseTurnActiveNow()) {
                                    if (dx != 0) {
                                        FullSpaceVrSurfaceController.sendVrTurnDelta(dx, 0)
                                    }
                                    if (wSteps != 0) {
                                        FullSpaceVrSurfaceController.sendVrMouseWheel(wSteps)
                                    }
                                    if (hasBtn) {
                                        val vrBm = btnMask and 0x07
                                        if (vrBm != lastVrMouseBtnMask) {
                                            lastVrMouseBtnMask = vrBm
                                            FullSpaceVrSurfaceController.sendVrMouseButtons(vrBm)
                                        }
                                    }
                                } else {
                                    releaseVrMouseButtonsIfHeld()
                                }
                                continue
                            }
                            val isPureRelease = hasBtn && btnMask == 0 && dx == 0 && dy == 0 && wSteps == 0 && hwSteps == 0
                            val cachedTarget = lastRemoteStreamRef?.get()
                            if (isPureRelease) {
                                lastForwardedRelBtnMask = 0
                                if (cachedTarget != null && !cachedTarget.isFinishing && !cachedTarget.isDestroyed) {
                                    cachedTarget.handleForwardedRemoteRelativeMouse(0, true, 0, 0, 0, 0)
                                } else {
                                    StreamWindowRegistry.findFocusedRemoteStream(currentHostId)
                                        ?.handleForwardedRemoteRelativeMouse(0, true, 0, 0, 0, 0)
                                }
                            } else {
                                val target = if (cachedTarget != null && !cachedTarget.isFinishing && !cachedTarget.isDestroyed &&
                                    cachedTarget.isEligibleForKeyboardInput() && cachedTarget.isHostCursorLocked
                                ) {
                                    cachedTarget
                                } else {
                                    StreamWindowRegistry.findFocusedRemoteStream(currentHostId)
                                        ?.takeIf { it.isHostCursorLocked }
                                }
                                if (target != null) {
                                    if (hasBtn) {
                                        lastForwardedRelBtnMask = btnMask
                                    }
                                    lastRemoteStreamRef = java.lang.ref.WeakReference(target)
                                    target.handleForwardedRemoteRelativeMouse(btnMask, hasBtn, dx, dy, wSteps, hwSteps)
                                } else if (lastForwardedRelBtnMask != 0) {
                                    releaseForwardedRelMouseButtons(cachedTarget)
                                }
                            }
                        }
                        continue
                    }

                    if (cmd == CMD_RAW_MOUSE_DELTA) {
                        if (payloadBytes.size >= 4) {
                            val dbb = ByteBuffer.wrap(payloadBytes, 0, 4).order(ByteOrder.LITTLE_ENDIAN)
                            val dx = dbb.short.toInt()
                            val dy = dbb.short.toInt()
                            if (dx != 0 || dy != 0) {
                                StreamWindowRegistry.dispatchActiveDragMouseDelta(dx, dy)
                            }
                        }
                        continue
                    }

                    if (cmd == CMD_CLIPBOARD_CHANGED) {
                        val meta = String(payloadBytes, Charsets.UTF_8)
                        val sep = meta.indexOf(':')
                        if (sep > 0) {
                            val kind = meta.substring(0, sep)
                            val hash = meta.substring(sep + 1)
                            ClipboardSyncCoordinator.onInstantHostClipboardNotification(
                                hostKey = currentHostId.ifEmpty { currentIp },
                                ip = currentIp,
                                port = currentPort,
                                token = currentToken,
                                kind = kind,
                                hash = hash,
                            )
                        }
                        continue
                    }

                    if (cmd == CMD_SUMMON_LAUNCHER) {
                        releaseAllForwardedRawKeys()
                        val ctx = appCtx
                        if (ctx != null) {
                            mainHandler.post {
                                try {
                                    val launchIntent = android.content.Intent(ctx, LauncherActivity::class.java).apply {
                                        putExtra("summon_launcher", true)
                                        putExtra(
                                            LauncherActivity.EXTRA_INTERNAL_SUMMON_TOKEN,
                                            LauncherActivity.INTERNAL_SUMMON_TOKEN,
                                        )
                                        addFlags(
                                            android.content.Intent.FLAG_ACTIVITY_NEW_TASK or
                                                android.content.Intent.FLAG_ACTIVITY_REORDER_TO_FRONT or
                                                android.content.Intent.FLAG_ACTIVITY_SINGLE_TOP
                                        )
                                    }
                                    ctx.startActivity(launchIntent)
                                } catch (_: Exception) {
                                }
                            }
                        }
                        continue
                    }

                    if (cmd == CMD_OPEN_AURA_VOICE) {
                        releaseAllForwardedRawKeys()
                        val ctx = appCtx
                        if (ctx != null) {
                            val ipSnap = currentIp
                            val portSnap = currentPort
                            val tokSnap = currentToken
                            val hkSnap = currentHostId
                            mainHandler.post {
                                AuraVoiceTypingController.launch(
                                    context = ctx,
                                    hostIp = ipSnap,
                                    hostPort = portSnap,
                                    hostToken = tokSnap,
                                    hostKey = hkSnap,
                                )
                            }
                        }
                        continue
                    }

                    handleIncomingCommand(cmd, arg1, payloadBytes)
                }
            } catch (e: Exception) {
                Log.w(TAG, "Bridge loop error: ${e.message}")
            } finally {
                releaseAllForwardedRawKeys()
                releaseForwardedRelMouseButtons(lastRemoteStreamRef?.get())
                try { hbThread?.interrupt() } catch (_: Exception) {}
                try { wrThread?.interrupt() } catch (_: Exception) {}
                try { sock?.close() } catch (_: Exception) {}
                if (activeSock == sock) activeSock = null
            }

            if (!stopFlag.get()) {
                try { Thread.sleep(1000) } catch (_: InterruptedException) { break }
            }
        }

        if (isRunning || mouseActive) {
            isRunning = false
            mouseActive = false
            notifyListeners()
        }
    }

    private fun handleIncomingCommand(cmd: Int, arg1: Int, payloadBytes: ByteArray) {
        val text = if (payloadBytes.isNotEmpty()) String(payloadBytes, Charsets.UTF_8) else ""
        when (cmd) {
            CMD_COMMIT_TEXT -> {
                mainHandler.post {
                    if (!clipboardOnly && FullSpaceSessionController.handleVrTextHudCommitFromPc(text)) {
                        return@post
                    }
                    val ime = PcKeyboardImeService.activeInstance
                    if (!clipboardOnly && ime != null && ime.commitFromPc(text)) {
                        return@post
                    }
                    copyToXrClipboard(text)
                }
            }
            CMD_COMPOSING_TEXT -> {
                if (!clipboardOnly) {
                    mainHandler.post {
                        if (FullSpaceSessionController.handleVrTextHudComposingFromPc(text)) {
                            return@post
                        }
                        PcKeyboardImeService.activeInstance?.setComposingFromPc(text)
                    }
                }
            }
            CMD_KEY_ACTION -> {
                mainHandler.post {
                    if (!clipboardOnly && FullSpaceSessionController.handleVrTextHudKeyActionFromPc(arg1, text)) {
                        return@post
                    }
                    val ime = PcKeyboardImeService.activeInstance
                    if (!clipboardOnly && ime != null) {
                        ime.handleKeyActionFromPc(arg1, text)
                    } else if ((arg1 and 0xFF) == ACT_PASTE && text.isNotEmpty()) {
                        copyToXrClipboard(text)
                    }
                }
            }
        }
    }

    private fun copyToXrClipboard(text: String) {
        if (text.isEmpty()) return
        val ctx = appCtx ?: return
        ClipboardSyncCoordinator.markTextWrittenToXr(text)
        val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return
        cm.setPrimaryClip(ClipData.newPlainText("Desk2XR PC Keyboard", text))
    }

    private fun buildPacket(cmd: Int, arg1: Int, payload: ByteArray): ByteArray {
        val bb = ByteBuffer.allocate(12 + payload.size).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(KDK1_MAGIC)
        bb.putShort(cmd.toShort())
        bb.putShort(arg1.toShort())
        bb.putInt(payload.size)
        if (payload.isNotEmpty()) bb.put(payload)
        return bb.array()
    }
}
