package com.k_root.desk2xr

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Handler
import android.os.Looper
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.TextView
import kotlin.math.abs
import kotlin.math.roundToInt

internal data class ControlCenterHostItem(
    val hostKey: String,
    val hostName: String,
    val ip: String,
    val port: Int,
    val token: String,
    val isVrHost: Boolean = false,
    val isUsbWired: Boolean = false,
)

/**
 * Embedded Control Center view rendered inside LauncherActivity (sharing the Home monitor's
 * window, aspect ratio, and QuickAdjustHudOverlay in BOTH Home Space and Full Space).
 *
 * - Centered Global Action Toolbar (Space Mode / All Stash-Restore eye / Lock All PCs)
 * - Horizontal row of vertical device strips (176x286dp, 2x2 icon tiles 68x56dp + full-width lock tile)
 * - ZERO permanent sliders: tap icon = ON/OFF toggle, hover/drag/wheel = Home's QuickAdjustHudOverlay
 * - Dedicated VR vertical strip on the right side (shown only while PCVR is active; no 5-button footer)
 */
internal class LauncherControlCenterView(
    private val act: LauncherActivity,
    private val quickAdjustHud: QuickAdjustHudOverlay,
) : LinearLayout(act) {

    private val mainHandler = Handler(Looper.getMainLooper())
    private var active = false
    private var vrLumSyncRunnable: Runnable? = null

    private val spaceModeBtn: GlobalActionIconView
    private val stashAllBtn: GlobalActionIconView
    private val lockAllBtn: GlobalActionIconView
    private val masterSpkBtn: AudioIconButtonView
    private val masterMicBtn: AudioIconButtonView
    private val perfPill: LinearLayout
    private val perfDot: View
    private val perfText: TextView
    private val stripsRow: LinearLayout

    private val perfMonitorListener: (AuraPerfSnapshot) -> Unit = { snap ->
        updatePerfPill(snap)
    }
    private val perfWindowStateListener: (Boolean) -> Unit = {
        mainHandler.post { updatePerfPill(AuraPerfMonitor.latestSnapshot) }
    }

    private var lastHosts: List<ControlCenterHostItem> = emptyList()
    private var vrStripRefs: VrStripRefs? = null
    private val hostStripRefs = LinkedHashMap<String, HostStripRefs>()
    private var lastStructureSig: String = ""

    private class VrStripRefs(
        val strip: LinearLayout,
        val subLabel: TextView,
        val micTile: AudioIconButtonView,
        val visTile: ControlIconTileView,
        val kbModeTile: ControlIconTileView,
        val readout: TextView,
    )

    private class HostStripRefs(
        val strip: LinearLayout,
        val icon: TabTransportIconView,
        val name: TextView,
        val roleLabel: TextView,
        val modeBadge: TextView,
        val spkTile: AudioIconButtonView,
        val micTile: AudioIconButtonView,
        val visTile: ControlIconTileView,
        val kbTile: ControlIconTileView,
        val lockTile: ControlIconTileView,
        val readout: TextView,
    )

    private val tickRunnable = object : Runnable {
        override fun run() {
            if (!active) return
            refresh()
            mainHandler.postDelayed(this, REFRESH_INTERVAL_MS)
        }
    }

    init {
        orientation = VERTICAL
        setPadding(act.dpPx(20), act.dpPx(12), act.dpPx(20), act.dpPx(10))
        layoutParams = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT,
        )

        // Centered Global Action Toolbar (40dp)
        val topBar = LinearLayout(act).apply {
            orientation = HORIZONTAL
            gravity = Gravity.CENTER
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(40))
        }

        spaceModeBtn = GlobalActionIconView(act, GlobalActionIconView.Kind.SPACE_MODE).apply {
            layoutParams = LayoutParams(act.dpPx(GLOBAL_BTN_W_DP), act.dpPx(GLOBAL_BTN_H_DP))
            setOnClickListener {
                FullSpaceSessionController.toggleSpaceMode()
                mainHandler.post { refresh() }
            }
        }
        stashAllBtn = GlobalActionIconView(act, GlobalActionIconView.Kind.STASH_ALL).apply {
            layoutParams = LayoutParams(act.dpPx(GLOBAL_BTN_W_DP), act.dpPx(GLOBAL_BTN_H_DP)).apply {
                marginStart = act.dpPx(GLOBAL_BTN_GAP_DP)
            }
            setOnClickListener {
                FullSpaceSessionController.toggleStashMonitorsFromControlCenter()
                mainHandler.post { refresh() }
            }
        }
        lockAllBtn = GlobalActionIconView(act, GlobalActionIconView.Kind.LOCK_ALL).apply {
            layoutParams = LayoutParams(act.dpPx(GLOBAL_BTN_W_DP), act.dpPx(GLOBAL_BTN_H_DP)).apply {
                marginStart = act.dpPx(GLOBAL_BTN_GAP_DP)
            }
            setOnClickListener {
                act.lockAllConnectedHosts(lastHosts)
            }
        }
        masterSpkBtn = AudioIconButtonView(
            context = act,
            isMic = false,
            hasActiveVolume = { AudioBridge.masterVolumePercent > 0 },
        ).apply {
            layoutParams = LayoutParams(act.dpPx(GLOBAL_BTN_W_DP), act.dpPx(GLOBAL_BTN_H_DP)).apply {
                marginStart = act.dpPx(GLOBAL_BTN_GAP_DP)
            }
            setOnClickListener {
                AudioBridge.toggleMasterSpeaker(act.prefs)
                iconActive = AudioBridge.masterSpeakerOn
                invalidate()
                refresh()
            }
        }
        masterMicBtn = AudioIconButtonView(
            context = act,
            isMic = true,
            hasActiveVolume = { AudioBridge.masterMicGainPercent > 0 },
        ).apply {
            layoutParams = LayoutParams(act.dpPx(GLOBAL_BTN_W_DP), act.dpPx(GLOBAL_BTN_H_DP)).apply {
                marginStart = act.dpPx(GLOBAL_BTN_GAP_DP)
            }
            setOnClickListener {
                AudioBridge.toggleMasterMic(act.prefs)
                iconActive = AudioBridge.masterMicOn
                invalidate()
                refresh()
            }
        }

        topBar.addView(spaceModeBtn)
        topBar.addView(stashAllBtn)
        topBar.addView(lockAllBtn)
        topBar.addView(masterSpkBtn)
        topBar.addView(masterMicBtn)
        addView(topBar)

        quickAdjustHud.bindQuickHint(
            targetView = spaceModeBtn,
            hintKey = { "cc_global_space" },
            hintProvider = {
                val ja = AppI18n.resolvedCode(act).startsWith("ja")
                if (FullSpaceSessionController.isFullSpaceActive) {
                    if (ja) "ホームスペースに戻る" else "Switch to Home Space"
                } else {
                    if (ja) "フルスペースへ切替" else "Switch to Full Space"
                }
            },
        )
        quickAdjustHud.bindQuickHint(
            targetView = stashAllBtn,
            hintKey = { "cc_global_stash" },
            hintProvider = {
                val ja = AppI18n.resolvedCode(act).startsWith("ja")
                val hasOpen = FullSpaceSessionController.hasAnyOpen2dStreams()
                val anyVisible = FullSpaceSessionController.hasAnyVisible2dHost()
                when {
                    !hasOpen -> if (ja) "表示中の2D画面なし" else "No open 2D screens"
                    anyVisible -> if (ja) "全画面を退避" else "Stash all screens"
                    else -> if (ja) "全画面を復旧" else "Restore all screens"
                }
            },
        )
        quickAdjustHud.bindQuickHint(
            targetView = lockAllBtn,
            hintKey = { "cc_global_lock" },
            hintProvider = {
                val ja = AppI18n.resolvedCode(act).startsWith("ja")
                val connected = lastHosts.filter {
                    act.isHostSessionConnected(it.hostKey, it.ip) && it.token.isNotEmpty()
                }
                when {
                    connected.isEmpty() -> if (ja) "接続中のPCなし" else "No connected PCs"
                    connected.all { StreamWindowRegistry.isHostSecureDesktopActive(it.hostKey) } ->
                        if (ja) "すべてロック中 — タップでロック画面を表示" else "All locked — tap to show lock screen"
                    else -> if (ja) "接続中の全PCをロック" else "Lock all connected PCs"
                }
            },
        )
        quickAdjustHud.bindQuickControl(
            targetView = masterSpkBtn,
            settingKey = { "cc_master_vol" },
            labelProvider = {
                if (AppI18n.resolvedCode(act).startsWith("ja")) "マスター音量" else "Master Volume"
            },
            minProvider = { 0 },
            maxProvider = { 200 },
            stepProvider = { 5 },
            refProvider = { 100 },
            meterProvider = { { AudioBridge.getMasterSpeakerMeterLevel() } },
            formatValue = { v -> if (v <= 0) "OFF" else "${v}%" },
            hintProvider = {
                val ja = AppI18n.resolvedCode(act).startsWith("ja")
                if (AudioBridge.isMasterSpeakerActive) {
                    if (ja) "タップでマスター消音（全端末）" else "Tap to mute master (all PCs)"
                } else {
                    if (ja) "タップでマスター音量 ON（全端末）" else "Tap to unmute master (all PCs)"
                }
            },
            getCurrentValue = {
                if (!AudioBridge.masterSpeakerOn) 0 else AudioBridge.masterVolumePercent
            },
            onApplyValue = { _, nextPct, persist ->
                val clamped = nextPct.coerceIn(0, 200)
                AudioBridge.setMasterVolumePercent(clamped, notify = true)
                if (persist) {
                    act.prefs.edit().putInt("audio_master_volume_pct", clamped).apply()
                }
                if (clamped == 0 && persist && AudioBridge.masterSpeakerOn) {
                    AudioBridge.setMasterSpeakerOn(false, notify = true)
                    act.prefs.edit().putBoolean("audio_master_speaker_on", false).apply()
                } else if (clamped > 0 && !AudioBridge.masterSpeakerOn) {
                    AudioBridge.setMasterSpeakerOn(true, notify = true)
                    act.prefs.edit().putBoolean("audio_master_speaker_on", true).apply()
                }
                masterSpkBtn.iconActive = AudioBridge.masterSpeakerOn
                masterSpkBtn.invalidate()
            },
        )
        quickAdjustHud.bindQuickControl(
            targetView = masterMicBtn,
            settingKey = { "cc_master_mic" },
            labelProvider = {
                if (AppI18n.resolvedCode(act).startsWith("ja")) "マスターマイク" else "Master Mic"
            },
            minProvider = { 0 },
            maxProvider = { 200 },
            stepProvider = { 5 },
            refProvider = { 100 },
            meterProvider = { { AudioBridge.getMasterMicMeterLevel() } },
            formatValue = { v -> if (v <= 0) "OFF" else "${v}%" },
            hintProvider = {
                val ja = AppI18n.resolvedCode(act).startsWith("ja")
                if (AudioBridge.isMasterMicActive) {
                    if (ja) "タップでマスターマイク OFF（全端末）" else "Tap to mute master mic (all PCs)"
                } else {
                    if (ja) "タップでマスターマイク ON（全端末）" else "Tap to unmute master mic (all PCs)"
                }
            },
            getCurrentValue = {
                if (!AudioBridge.masterMicOn) 0 else AudioBridge.masterMicGainPercent
            },
            onApplyValue = { _, nextPct, persist ->
                val clamped = nextPct.coerceIn(0, 200)
                AudioBridge.setMasterMicGainPercent(clamped, notify = true)
                if (persist) {
                    act.prefs.edit().putInt("audio_master_mic_gain_pct", clamped).apply()
                }
                if (clamped == 0 && persist && AudioBridge.masterMicOn) {
                    AudioBridge.setMasterMicOn(false, notify = true)
                    act.prefs.edit().putBoolean("audio_master_mic_on", false).apply()
                } else if (clamped > 0 && !AudioBridge.masterMicOn) {
                    AudioBridge.setMasterMicOn(true, notify = true)
                    act.prefs.edit().putBoolean("audio_master_mic_on", true).apply()
                }
                masterMicBtn.iconActive = AudioBridge.masterMicOn
                masterMicBtn.invalidate()
            },
        )

        // Hairline divider
        addView(View(act).apply {
            setBackgroundColor(Color.parseColor("#2B2E36"))
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(1)).apply {
                topMargin = act.dpPx(10)
            }
        })

        // Compact 1-line AURA performance pill (tap to pop out Task Manager-style window)
        val pillRow = LinearLayout(act).apply {
            orientation = HORIZONTAL
            gravity = Gravity.CENTER
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                topMargin = act.dpPx(8)
            }
        }
        perfPill = LinearLayout(act).apply {
            orientation = HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            isClickable = true
            isFocusable = true
            setPadding(act.dpPx(12), act.dpPx(5), act.dpPx(12), act.dpPx(5))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#1A1E28"))
                cornerRadius = act.dpPx(15).toFloat()
                setStroke(act.dpPx(1), Color.parseColor("#2F3544"))
            }
            layoutParams = LayoutParams(LayoutParams.WRAP_CONTENT, act.dpPx(30))
            setOnClickListener {
                AuraPerfWindowManager.toggle(act)
                mainHandler.post { updatePerfPill(AuraPerfMonitor.latestSnapshot) }
            }
        }
        perfDot = View(act).apply {
            background = GradientDrawable().apply {
                shape = GradientDrawable.OVAL
                setColor(Color.parseColor("#34D399"))
            }
            layoutParams = LayoutParams(act.dpPx(7), act.dpPx(7)).apply {
                marginEnd = act.dpPx(7)
            }
        }
        val perfLabel = TextView(act).apply {
            text = "AURA"
            textSize = 11f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.parseColor("#CBD5E1"))
            layoutParams = LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT).apply {
                marginEnd = act.dpPx(8)
            }
        }
        perfText = TextView(act).apply {
            text = "Heap --/--MB · --fps"
            textSize = 11f
            setTextColor(Color.parseColor("#94A3B8"))
            maxLines = 1
        }
        val perfPopIcon = TextView(act).apply {
            text = "↗"
            textSize = 11.5f
            setTextColor(Color.parseColor("#7DD3FC"))
            layoutParams = LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT).apply {
                marginStart = act.dpPx(8)
            }
        }
        perfPill.addView(perfDot)
        perfPill.addView(perfLabel)
        perfPill.addView(perfText)
        perfPill.addView(perfPopIcon)
        pillRow.addView(perfPill)
        addView(pillRow)
        quickAdjustHud.bindQuickHint(
            targetView = perfPill,
            hintKey = { "cc_aura_perf" },
            hintProvider = {
                val ja = AppI18n.resolvedCode(act).startsWith("ja")
                if (AuraPerfWindowManager.isOpen()) {
                    if (ja) "AURA パフォーマンスウィンドウを閉じる" else "Close AURA Performance window"
                } else {
                    if (ja) "タップで AURA パフォーマンスウィンドウを表示" else "Tap to pop out AURA Performance window"
                }
            },
        )

        // Channel-strip stage + open 56dp bottom air space for Home's QuickAdjustHudOverlay
        val stageCol = LinearLayout(act).apply {
            orientation = VERTICAL
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f)
        }
        val hScroll = ControlStripScrollView(act).apply {
            isHorizontalScrollBarEnabled = false
            isFillViewport = true
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f)
        }
        stripsRow = LinearLayout(act).apply {
            orientation = HORIZONTAL
            gravity = Gravity.CENTER
            setPadding(act.dpPx(4), act.dpPx(8), act.dpPx(4), act.dpPx(8))
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.MATCH_PARENT,
            )
        }
        hScroll.addView(stripsRow)
        stageCol.addView(hScroll)
        // Reserve breathing room at bottom so QuickAdjustHudOverlay floats below strips without overlap
        stageCol.addView(View(act).apply {
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(BOTTOM_HUD_SPACE_DP))
        })
        addView(stageCol)
    }

    fun isTouchInsideVrStrip(rawX: Float, rawY: Float): Boolean {
        val strip = vrStripRefs?.strip ?: return false
        if (visibility != View.VISIBLE || !strip.isShown) return false
        val loc = IntArray(2)
        strip.getLocationOnScreen(loc)
        return rawX >= loc[0] && rawX <= loc[0] + strip.width &&
            rawY >= loc[1] && rawY <= loc[1] + strip.height
    }

    fun setActive(isActive: Boolean) {
        if (active == isActive) {
            if (isActive) refresh()
            return
        }
        active = isActive
        if (isActive) {
            AuraPerfMonitor.addListener(act, perfMonitorListener)
            AuraPerfWindowManager.addStateListener(perfWindowStateListener)
            updatePerfPill(AuraPerfMonitor.latestSnapshot)
            refresh()
            mainHandler.removeCallbacks(tickRunnable)
            mainHandler.postDelayed(tickRunnable, REFRESH_INTERVAL_MS)
        } else {
            AuraPerfMonitor.removeListener(perfMonitorListener)
            AuraPerfWindowManager.removeStateListener(perfWindowStateListener)
            mainHandler.removeCallbacks(tickRunnable)
            cancelVrLumSync()
            quickAdjustHud.hideImmediately()
        }
    }

    private fun updatePerfPill(snap: AuraPerfSnapshot) {
        if (snap.timestampMs > 0L) {
            perfText.text = AuraPerfLogic.formatCompactPillText(snap)
        }
        val dotColor = when (snap.overallSeverity) {
            PerfSeverity.NORMAL -> Color.parseColor("#34D399")
            PerfSeverity.WARN -> Color.parseColor("#FBBF24")
            PerfSeverity.CRITICAL -> Color.parseColor("#F87171")
        }
        (perfDot.background as? GradientDrawable)?.setColor(dotColor)
        val open = AuraPerfWindowManager.isOpen()
        (perfPill.background as? GradientDrawable)?.setStroke(
            act.dpPx(1),
            Color.parseColor(if (open) "#38BDF8" else "#2F3544"),
        )
    }

    fun refresh() {
        if (act.isFinishing || act.isDestroyed) return
        val isJa = AppI18n.resolvedCode(act).startsWith("ja")
        val inFull = FullSpaceSessionController.isFullSpaceActive
        val vrActive = inFull && FullSpaceSessionController.isPcvrSessionActive()
        val showVrCard = vrActive || FullSpaceSessionController.hasDetectedOrActiveVrSpace()
        val vrFocused = vrActive && FullSpaceSessionController.isVrFocusedForControlCenter()
        val vrTextMode = vrActive && FullSpaceSessionController.isVrTextModeForControlCenter()
        val hasAnyOpen2d = FullSpaceSessionController.hasAnyOpen2dStreams()
        val any2dVisible = FullSpaceSessionController.hasAnyVisible2dHost()

        val hosts = collectHosts(showVrCard)
        lastHosts = hosts
        val connectedLockable = hosts.filter {
            act.isHostSessionConnected(it.hostKey, it.ip) && it.token.isNotEmpty()
        }
        val anyConnectedLockable = connectedLockable.isNotEmpty()
        val allConnectedLocked = anyConnectedLockable &&
            connectedLockable.all { StreamWindowRegistry.isHostSecureDesktopActive(it.hostKey) }

        val spaceLabel = if (isJa) "フルスペース / ホームスペース切替" else "Toggle Full Space / Home Space"
        spaceModeBtn.activeState = inFull
        spaceModeBtn.dimmedDisabled = false
        spaceModeBtn.isEnabled = true
        spaceModeBtn.contentDescription = spaceLabel

        val stashLabel = when {
            !hasAnyOpen2d -> if (isJa) "表示中の画面なし" else "No open screens"
            any2dVisible -> if (isJa) "全画面を退避" else "Stash all screens"
            else -> if (isJa) "全画面を復旧" else "Restore all screens"
        }
        stashAllBtn.activeState = hasAnyOpen2d && any2dVisible
        stashAllBtn.dimmedDisabled = !hasAnyOpen2d
        stashAllBtn.isEnabled = hasAnyOpen2d
        stashAllBtn.contentDescription = stashLabel

        val lockAllLabel = when {
            !anyConnectedLockable -> if (isJa) "接続中のPCなし" else "No connected PCs"
            allConnectedLocked -> if (isJa) "ロック画面を表示" else "Show lock screen"
            else -> if (isJa) "接続中の全PCをロック" else "Lock all connected PCs"
        }
        lockAllBtn.activeState = false
        lockAllBtn.lockedAccent = allConnectedLocked
        lockAllBtn.dimmedDisabled = !anyConnectedLockable
        lockAllBtn.isEnabled = anyConnectedLockable
        lockAllBtn.contentDescription = lockAllLabel

        val masterActive = AudioBridge.isMasterSpeakerActive
        masterSpkBtn.iconActive = AudioBridge.masterSpeakerOn
        masterSpkBtn.contentDescription = if (masterActive) {
            if (isJa) "マスター音量 ON (${AudioBridge.masterVolumePercent}%)" else "Master Volume ON (${AudioBridge.masterVolumePercent}%)"
        } else {
            if (isJa) "マスター音量 OFF (消音)" else "Master Volume OFF (Muted)"
        }
        masterSpkBtn.invalidate()

        val masterMicActive = AudioBridge.isMasterMicActive
        masterMicBtn.iconActive = AudioBridge.masterMicOn
        masterMicBtn.contentDescription = if (masterMicActive) {
            if (isJa) "マスターマイク ON (${AudioBridge.masterMicGainPercent}%)" else "Master Mic ON (${AudioBridge.masterMicGainPercent}%)"
        } else {
            if (isJa) "マスターマイク OFF (消音)" else "Master Mic OFF (Muted)"
        }
        masterMicBtn.invalidate()

        val dstHostKey = resolveFocused2dHostKey(vrActive, vrFocused)

        val sig = buildString {
            append(if (showVrCard) "vr=1;" else "vr=0;")
            append(if (isJa) "ja;" else "en;")
            for (h in hosts) {
                append(h.hostKey).append('|').append(if (h.isVrHost) '1' else '0').append(',')
            }
        }
        if (sig != lastStructureSig) {
            lastStructureSig = sig
            rebuildStrips(isJa, showVrCard, hosts)
        }

        val kbSourceHostId = if (PcKeyboardBridge.isRunning && !PcKeyboardBridge.clipboardOnly) {
            PcKeyboardBridge.currentHostId
        } else {
            ""
        }
        val devEnabled = XrDeveloperModeHelper.isDeveloperOptionsEnabled(act)
        val canToggleKb = devEnabled || PcKeyboardBridge.isRunning

        for (host in hosts) {
            val refs = hostStripRefs[host.hostKey] ?: continue
            val isConnected = act.isHostSessionConnected(host.hostKey, host.ip)
            val hasOpenStreams = FullSpaceSessionController.hasOpen2dStreamsForHost(host.hostKey)
            val assignedAccent = HostColorStore.colorIntForHost(act, host.hostKey)
            val displayIconColor = if (isConnected) {
                assignedAccent
            } else {
                Color.parseColor(LauncherTabColors.HOST_READY_ICON_HEX)
            }
            val isTarget = dstHostKey.isNotEmpty() && dstHostKey == host.hostKey
            val isSource = kbSourceHostId.isNotEmpty() && kbSourceHostId == host.hostKey
            val hostHidden = FullSpaceSessionController.isHostHidden(host.hostKey)
            val isLocked = isConnected && StreamWindowRegistry.isHostSecureDesktopActive(host.hostKey)
            refs.icon.transportKind = if (host.isUsbWired) TabTransportKind.USB else TabTransportKind.WIFI
            refs.icon.iconColor = displayIconColor
            refs.name.text = host.hostName.ifBlank { host.ip }
            refs.name.setTextColor(
                Color.parseColor(
                    if (isConnected) MonochromeTokens.TEXT_PRIMARY
                    else LauncherTabColors.HOST_READY_TEXT_HEX
                )
            )
            refs.roleLabel.text = when {
                !isConnected -> {
                    if (host.token.isEmpty()) (if (isJa) "未ペアリング" else "Unpaired")
                    else (if (isJa) "接続可能" else "Ready")
                }
                isLocked -> if (isJa) "ロック中" else "Locked"
                hasOpenStreams && hostHidden -> if (isJa) "退避中" else "Stashed"
                isSource && isTarget -> if (isJa) "KB元 / 操作先" else "KB / Active"
                isSource -> if (isJa) "KB 入力元" else "KB Source"
                isTarget -> if (isJa) "操作先" else "Active"
                else -> "2D"
            }
            refs.roleLabel.setTextColor(
                Color.parseColor(
                    when {
                        isLocked -> COLOR_LOCKED_AMBER
                        isConnected && isTarget -> MonochromeTokens.TEXT_PRIMARY
                        isConnected -> MonochromeTokens.TEXT_SECONDARY
                        else -> LauncherTabColors.HOST_READY_ICON_HEX
                    }
                )
            )
            if (!isConnected) {
                refs.modeBadge.visibility = View.GONE
            } else {
                val openMon = StreamWindowRegistry.openMonitorCountForHost(host.hostKey)
                val openApp = StreamWindowRegistry.openAppWindowCountForHost(host.hostKey)
                val stageMode = act.resolveStageModeForHost(host.hostKey)
                val badgeText = when {
                    openApp > 0 && openMon == 0 -> "App"
                    openMon > 0 && openApp == 0 -> "Monitor"
                    openMon > 0 && openApp > 0 -> "Mon+App"
                    stageMode == "apps" -> "App"
                    else -> "Monitor"
                }
                val hasActiveStream = (openMon + openApp) > 0
                refs.modeBadge.text = badgeText
                refs.modeBadge.setTextColor(Color.parseColor(if (hasActiveStream) "#D6DCE8" else "#9CA3B2"))
                (refs.modeBadge.background as? GradientDrawable)?.setStroke(
                    act.dpPx(1),
                    Color.parseColor(if (hasActiveStream) "#444B5C" else "#343946"),
                )
                refs.modeBadge.visibility = View.VISIBLE
            }
            styleStripCard(
                refs.strip,
                if (isConnected && isTarget) accentWithAlpha(assignedAccent, 0xB8) else null,
                isConnected && isTarget,
            )

            val spkOn = AudioBridge.isSpeakerOn(host.hostKey)
            val volPct = AudioBridge.getVolumePercent(host.hostKey).coerceIn(0, 200)
            refs.spkTile.iconActive = spkOn
            refs.spkTile.invalidate()
            refs.micTile.iconActive = AudioBridge.isMicOn(host.hostKey)
            refs.micTile.invalidate()

            val opa = FullSpaceSessionController.getHostOpacity(host.hostKey, act).coerceIn(0.05f, 1.0f)
            val opaPct = (((opa * 100f).roundToInt() / 5) * 5).coerceIn(5, 100)
            if (!isConnected || !hasOpenStreams) {
                refs.visTile.activeState = false
                refs.visTile.microLabel = ""
                refs.visTile.dimmedDisabled = true
                refs.visTile.isEnabled = false
            } else {
                refs.visTile.activeState = !hostHidden
                refs.visTile.microLabel = if (hostHidden || opaPct >= 95) "" else "${opaPct}%"
                refs.visTile.dimmedDisabled = false
                refs.visTile.isEnabled = true
            }

            refs.kbTile.activeState = isSource
            refs.kbTile.dimmedDisabled = !canToggleKb && !isSource
            refs.kbTile.isEnabled = canToggleKb || isSource

            val canLockHere = isConnected && host.token.isNotEmpty()
            refs.lockTile.activeState = false
            refs.lockTile.lockedAccent = isLocked
            refs.lockTile.dimmedDisabled = !canLockHere
            refs.lockTile.isEnabled = canLockHere
            refs.lockTile.contentDescription = if (isLocked) {
                if (isJa) "ロック画面を表示" else "Show lock screen"
            } else {
                AppI18n.s(act).sidebarLockPcBtn
            }

            if (!isConnected) {
                refs.readout.text = "—"
            } else {
                val spkReadout = if (spkOn && volPct > 0) "$volPct%" else if (isJa) "消音" else "Mute"
                val visReadout = when {
                    !hasOpenStreams -> "—"
                    hostHidden -> if (isJa) "退避中" else "Stashed"
                    else -> "${opaPct}%"
                }
                refs.readout.text = "$spkReadout  •  $visReadout"
            }
        }

        if (showVrCard) {
            vrStripRefs?.let { refs ->
                val vrEndpoint = FullSpaceSessionController.getVrHostEndpointForControlCenter()
                val hostTag = vrEndpoint?.hostName?.takeIf { it.isNotBlank() }
                refs.subLabel.text = if (vrActive) {
                    when {
                        !hostTag.isNullOrBlank() -> hostTag
                        vrTextMode -> if (isJa) "文字入力" else "Type"
                        else -> if (isJa) "操作" else "Move"
                    }
                } else {
                    when {
                        !hostTag.isNullOrBlank() -> if (isJa) "$hostTag • 待機中" else "$hostTag • Ready"
                        else -> if (isJa) "待機中" else "Ready"
                    }
                }
                styleStripCard(refs.strip, if (vrActive && vrFocused) Color.parseColor("#B838BDF8") else null, vrActive && vrFocused)

                val vrHk = vrEndpoint?.hostKey.orEmpty()
                val vrMicActive = vrActive && !MonitorControlPrefs.isPcvrMicMuted(act) &&
                    (vrHk.isEmpty() || AudioBridge.isMicOn(vrHk))
                refs.micTile.iconActive = vrMicActive
                refs.micTile.isEnabled = vrActive
                refs.micTile.alpha = if (vrActive) 1.0f else 0.45f
                refs.micTile.invalidate()

                val vrHidden = !vrActive || FullSpaceSessionController.isVrVisualHiddenForControlCenter()
                val lum = MonitorControlPrefs.getPcvrLuminance(act).coerceIn(0.05f, 1.0f)
                val lumPct = (((lum * 100f).roundToInt() / 5) * 5).coerceIn(5, 100)
                refs.visTile.activeState = !vrHidden
                refs.visTile.dimmedDisabled = false
                refs.visTile.isEnabled = true
                refs.visTile.microLabel = if (vrHidden || lumPct >= 95) "" else "${lumPct}%"

                if (vrActive) {
                    refs.kbModeTile.dimmedDisabled = false
                    refs.kbModeTile.isEnabled = true
                    refs.kbModeTile.activeState = vrTextMode
                    refs.kbModeTile.microLabel = if (vrTextMode) {
                        if (isJa) "文字" else "Type"
                    } else {
                        if (isJa) "操作" else "Move"
                    }
                } else {
                    refs.kbModeTile.dimmedDisabled = true
                    refs.kbModeTile.isEnabled = false
                    refs.kbModeTile.activeState = false
                    refs.kbModeTile.microLabel = if (isJa) "操作" else "Move"
                }
                refreshVrReadout(isJa)
            }
        }
    }

    private fun collectHosts(vrActive: Boolean): List<ControlCenterHostItem> {
        val out = LinkedHashMap<String, ControlCenterHostItem>()
        val vrEp = if (vrActive) FullSpaceSessionController.getVrHostEndpointForControlCenter() else null
        fun isVrKeyOrIp(hk: String, ip: String): Boolean =
            vrEp != null && (
                (vrEp.hostKey.isNotEmpty() && hk == vrEp.hostKey) ||
                    (vrEp.ip.isNotEmpty() && ip == vrEp.ip)
                )

        for (h in act.discoveredHosts) {
            val hk = h.hostId.ifEmpty { h.ip }
            if (hk.isEmpty()) continue
            val tok = HostStore.findToken(act.prefs, h).orEmpty()
            out[hk] = ControlCenterHostItem(
                hostKey = hk,
                hostName = h.name.ifBlank { h.ip },
                ip = h.ip,
                port = h.port,
                token = tok,
                isVrHost = isVrKeyOrIp(hk, h.ip),
                isUsbWired = h.isUsbWired,
            )
        }
        act.currentHost?.let { h ->
            val hk = h.hostId.ifEmpty { h.ip }
            if (hk.isNotEmpty() && !out.containsKey(hk)) {
                val tok = HostStore.findToken(act.prefs, h).orEmpty()
                out[hk] = ControlCenterHostItem(
                    hostKey = hk,
                    hostName = h.name.ifBlank { h.ip },
                    ip = h.ip,
                    port = h.port,
                    token = tok,
                    isVrHost = isVrKeyOrIp(hk, h.ip),
                    isUsbWired = h.isUsbWired,
                )
            }
        }
        for (item in FullSpaceSessionController.activePanelHostsForControlCenter()) {
            if (item.hostKey.isEmpty() || out.containsKey(item.hostKey)) continue
            out[item.hostKey] = item.copy(isVrHost = isVrKeyOrIp(item.hostKey, item.ip))
        }
        if (vrEp != null && vrEp.ip.isNotEmpty()) {
            val existing = out[vrEp.hostKey]
            if (existing != null) {
                if (!existing.isVrHost) out[vrEp.hostKey] = existing.copy(isVrHost = true)
            } else {
                out[vrEp.hostKey] = vrEp
            }
        }
        return out.values.toList()
    }

    private fun rebuildStrips(
        isJa: Boolean,
        vrActive: Boolean,
        hosts: List<ControlCenterHostItem>,
    ) {
        quickAdjustHud.hideImmediately()
        stripsRow.removeAllViews()
        vrStripRefs = null
        hostStripRefs.clear()

        val s = AppI18n.s(act)

        if (hosts.isEmpty()) {
            val emptyCard = LinearLayout(act).apply {
                orientation = VERTICAL
                gravity = Gravity.CENTER
                layoutParams = LayoutParams(act.dpPx(STRIP_W_DP), act.dpPx(STRIP_H_DP))
            }
            styleStripCard(emptyCard, null, false)
            emptyCard.addView(TextView(act).apply {
                text = if (isJa) "PC 未接続" else "No PC"
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                textSize = 12.5f
                gravity = Gravity.CENTER
            })
            stripsRow.addView(emptyCard)
        } else {
            for ((idx, host) in hosts.withIndex()) {
                val strip = LinearLayout(act).apply {
                    orientation = VERTICAL
                    setPadding(act.dpPx(14), act.dpPx(12), act.dpPx(14), act.dpPx(10))
                    layoutParams = LayoutParams(act.dpPx(STRIP_W_DP), act.dpPx(STRIP_H_DP)).apply {
                        if (idx > 0) marginStart = act.dpPx(STRIP_GAP_DP)
                    }
                }
                styleStripCard(strip, null, false)

                val topRow = LinearLayout(act).apply {
                    orientation = HORIZONTAL
                    gravity = Gravity.CENTER_VERTICAL
                    layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(20))
                }
                val icon = TabTransportIconView(
                    act,
                    if (host.isUsbWired) TabTransportKind.USB else TabTransportKind.WIFI,
                    Color.parseColor(LauncherTabColors.HOST_READY_ICON_HEX),
                ).apply {
                    layoutParams = LayoutParams(act.dpPx(15), act.dpPx(15))
                }
                val name = TextView(act).apply {
                    text = host.hostName.ifBlank { host.ip }
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
                    textSize = 14f
                    typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                    isSingleLine = true
                    ellipsize = TextUtils.TruncateAt.END
                    layoutParams = LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f).apply {
                        marginStart = act.dpPx(7)
                    }
                }
                topRow.addView(icon)
                topRow.addView(name)

                val metaRow = LinearLayout(act).apply {
                    orientation = HORIZONTAL
                    gravity = Gravity.CENTER_VERTICAL
                    layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(18)).apply {
                        topMargin = act.dpPx(3)
                    }
                }
                val roleLabel = TextView(act).apply {
                    text = "2D"
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    textSize = 11f
                    isSingleLine = true
                    ellipsize = TextUtils.TruncateAt.END
                    layoutParams = LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f)
                }
                val modeBadge = TextView(act).apply {
                    textSize = 9.5f
                    typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                    setTextColor(Color.parseColor("#9CA3B2"))
                    isSingleLine = true
                    setPadding(act.dpPx(5), act.dpPx(1), act.dpPx(5), act.dpPx(1))
                    background = GradientDrawable().apply {
                        setColor(Color.parseColor("#20232B"))
                        cornerRadius = act.dpPx(5).toFloat()
                        setStroke(act.dpPx(1), Color.parseColor("#343946"))
                    }
                    layoutParams = LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT).apply {
                        marginStart = act.dpPx(6)
                    }
                    visibility = View.GONE
                }
                metaRow.addView(roleLabel)
                metaRow.addView(modeBadge)

                // 2x2 icon tile grid (68x56dp, 10dp gap) + full-width lock tile (38dp)
                val gridRow1 = LinearLayout(act).apply {
                    orientation = HORIZONTAL
                    layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                        topMargin = act.dpPx(10)
                    }
                }
                val gridRow2 = LinearLayout(act).apply {
                    orientation = HORIZONTAL
                    layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                        topMargin = act.dpPx(TILE_GAP_DP)
                    }
                }

                val spkTile = AudioIconButtonView(
                    context = act,
                    isMic = false,
                    hasActiveVolume = { AudioBridge.getVolumePercent(host.hostKey) > 0 },
                ).apply {
                    contentDescription = s.spkVolumeShortTitle
                    layoutParams = tileLayoutParams(addStartMargin = false)
                    setOnClickListener { toggleHostSpeaker(host) }
                }
                val micTile = AudioIconButtonView(
                    context = act,
                    isMic = true,
                    hasActiveVolume = { AudioBridge.getMicGainPercent(host.hostKey) > 0 },
                ).apply {
                    contentDescription = s.micSensitivityTitle
                    layoutParams = tileLayoutParams(addStartMargin = true)
                    setOnClickListener { toggleHostMic(host) }
                }
                val visTile = ControlIconTileView(act, ControlIconTileView.GlyphKind.VISIBILITY).apply {
                    contentDescription = if (isJa) "退避 / 復旧" else "Stash / Restore"
                    layoutParams = tileLayoutParams(addStartMargin = false)
                    setOnClickListener {
                        val curHidden = FullSpaceSessionController.isHostHidden(host.hostKey)
                        FullSpaceSessionController.setHostHidden(
                            hostKey = host.hostKey,
                            hidden = !curHidden,
                            context = act,
                            zeroedBySlider = false,
                            restoreOpacityIfZeroed = true,
                        )
                        refresh()
                    }
                }
                val kbTile = ControlIconTileView(act, ControlIconTileView.GlyphKind.KEYBOARD).apply {
                    contentDescription = s.pcKbShareShortBtn
                    layoutParams = tileLayoutParams(addStartMargin = true)
                    setOnClickListener {
                        FullSpaceSessionController.togglePcKbFromControlCenter(act, host)
                        mainHandler.post { refresh() }
                    }
                }
                val lockTile = ControlIconTileView(act, ControlIconTileView.GlyphKind.LOCK).apply {
                    contentDescription = s.sidebarLockPcBtn
                    layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(38)).apply {
                        topMargin = act.dpPx(TILE_GAP_DP)
                    }
                    setOnClickListener {
                        if (StreamWindowRegistry.isHostSecureDesktopActive(host.hostKey)) {
                            act.bringOrOpenLockScreenForHost(host)
                        } else {
                            act.lockHostPc(host.hostKey, host.hostName, host.ip, host.port, host.token, host.isUsbWired)
                        }
                    }
                }

                val readout = TextView(act).apply {
                    textSize = 11f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    gravity = Gravity.CENTER
                    isSingleLine = true
                    layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                        topMargin = act.dpPx(8)
                    }
                }

                quickAdjustHud.bindQuickControl(
                    targetView = spkTile,
                    settingKey = { "cc_vol_${host.hostKey}" },
                    labelProvider = { AppI18n.s(act).spkVolumeShortTitle },
                    minProvider = { 0 },
                    maxProvider = { 200 },
                    stepProvider = { 5 },
                    refProvider = { 100 },
                    meterProvider = { { AudioBridge.getSpeakerMeterLevel(host.hostKey) } },
                    formatValue = { v -> if (v <= 0) "OFF" else "${v}%" },
                    hintProvider = {
                        val ja = AppI18n.resolvedCode(act).startsWith("ja")
                        if (AudioBridge.isSpeakerOn(host.hostKey)) {
                            if (ja) "タップでスピーカー OFF" else "Tap to mute speaker"
                        } else {
                            if (ja) "タップでスピーカー ON" else "Tap to enable speaker"
                        }
                    },
                    getCurrentValue = {
                        if (!AudioBridge.isSpeakerOn(host.hostKey)) 0 else AudioBridge.getVolumePercent(host.hostKey)
                    },
                    onApplyValue = { _, nextPct, persist ->
                        val clamped = nextPct.coerceIn(0, 200)
                        AudioBridge.setVolumePercent(clamped, host.hostKey, notify = true)
                        if (persist) {
                            act.prefs.edit().putInt("audio_volume_pct_${host.hostKey}", clamped).apply()
                        }
                        if (clamped == 0 && persist && AudioBridge.isSpeakerOn(host.hostKey)) {
                            setHostAudioEnabled(host, spk = false, mic = AudioBridge.isMicOn(host.hostKey))
                        } else if (clamped > 0 && !AudioBridge.isSpeakerOn(host.hostKey)) {
                            setHostAudioEnabled(host, spk = true, mic = AudioBridge.isMicOn(host.hostKey))
                        }
                        spkTile.invalidate()
                        refreshReadout(host)
                    },
                )
                quickAdjustHud.bindQuickControl(
                    targetView = micTile,
                    settingKey = { "cc_mic_${host.hostKey}" },
                    labelProvider = { AppI18n.s(act).micSensitivityTitle },
                    minProvider = { 0 },
                    maxProvider = { 200 },
                    stepProvider = { 5 },
                    refProvider = { 100 },
                    meterProvider = { { AudioBridge.getMicMeterLevel(host.hostKey) } },
                    formatValue = { v -> if (v <= 0) "OFF" else "${v}%" },
                    hintProvider = {
                        val ja = AppI18n.resolvedCode(act).startsWith("ja")
                        if (AudioBridge.isMicOn(host.hostKey)) {
                            if (ja) "タップでマイク OFF" else "Tap to mute mic"
                        } else {
                            if (ja) "タップでマイク ON" else "Tap to enable mic"
                        }
                    },
                    getCurrentValue = {
                        if (!AudioBridge.isMicOn(host.hostKey)) 0 else AudioBridge.getMicGainPercent(host.hostKey)
                    },
                    onApplyValue = { _, nextPct, persist ->
                        val clamped = nextPct.coerceIn(0, 200)
                        if (clamped > 0 && !AudioBridge.isMicOn(host.hostKey)) {
                            if (act.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
                                if (persist) {
                                    act.requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), 1001)
                                }
                                return@bindQuickControl
                            }
                            AudioBridge.setMicGainPercent(clamped, host.hostKey, notify = true)
                            if (persist) {
                                act.prefs.edit().putInt("audio_mic_gain_pct_${host.hostKey}", clamped).apply()
                            }
                            setHostAudioEnabled(host, spk = AudioBridge.isSpeakerOn(host.hostKey), mic = true)
                            if (host.isVrHost && FullSpaceSessionController.isPcvrSessionActive() &&
                                MonitorControlPrefs.isPcvrMicMuted(act)
                            ) {
                                MonitorControlPrefs.setPcvrMicMuted(act, false)
                                FullSpaceVrSurfaceController.setMicMuted(false)
                                pushVrMic()
                            }
                        } else {
                            AudioBridge.setMicGainPercent(clamped, host.hostKey, notify = true)
                            if (persist) {
                                act.prefs.edit().putInt("audio_mic_gain_pct_${host.hostKey}", clamped).apply()
                            }
                            if (clamped == 0 && persist && AudioBridge.isMicOn(host.hostKey)) {
                                setHostAudioEnabled(host, spk = AudioBridge.isSpeakerOn(host.hostKey), mic = false)
                            }
                        }
                        micTile.invalidate()
                    },
                )
                quickAdjustHud.bindQuickControl(
                    targetView = visTile,
                    settingKey = { "cc_opa_${host.hostKey}" },
                    labelProvider = { if (isJa) "表示 / 不透明度" else "Show / Opacity" },
                    minProvider = { 0 },
                    maxProvider = { 100 },
                    stepProvider = { 5 },
                    refProvider = { 100 },
                    formatValue = { v -> if (v <= 0) (if (isJa) "非表示" else "Hidden") else "${v}%" },
                    hintProvider = {
                        val ja = AppI18n.resolvedCode(act).startsWith("ja")
                        val conn = act.isHostSessionConnected(host.hostKey, host.ip)
                        val hasOpen = FullSpaceSessionController.hasOpen2dStreamsForHost(host.hostKey)
                        when {
                            !conn -> if (ja) "PC未接続" else "PC disconnected"
                            !hasOpen -> if (ja) "表示中の画面なし" else "No open screens"
                            FullSpaceSessionController.isHostHidden(host.hostKey) ->
                                if (ja) "タップで復旧" else "Tap to restore"
                            else -> if (ja) "タップで退避" else "Tap to stash"
                        }
                    },
                    getCurrentValue = {
                        if (FullSpaceSessionController.isHostHidden(host.hostKey)) 0
                        else (FullSpaceSessionController.getHostOpacity(host.hostKey, act) * 100f)
                            .roundToInt().coerceIn(5, 100)
                    },
                    onApplyValue = { _, nextPct, _ ->
                        val clamped = nextPct.coerceIn(0, 100)
                        if (clamped == 0) {
                            FullSpaceSessionController.setHostHidden(
                                hostKey = host.hostKey,
                                hidden = true,
                                context = act,
                                zeroedBySlider = true,
                            )
                            visTile.activeState = false
                            visTile.microLabel = ""
                        } else {
                            val alpha = clamped / 100f
                            FullSpaceSessionController.setHostOpacity(host.hostKey, alpha, act)
                            if (FullSpaceSessionController.isHostHidden(host.hostKey)) {
                                FullSpaceSessionController.setHostHidden(
                                    hostKey = host.hostKey,
                                    hidden = false,
                                    context = act,
                                    restoreOpacityIfZeroed = false,
                                )
                            }
                            visTile.activeState = true
                            visTile.microLabel = if (clamped >= 95) "" else "${clamped}%"
                        }
                        refreshReadout(host)
                    },
                )
                quickAdjustHud.bindQuickControl(
                    targetView = kbTile,
                    settingKey = { ev ->
                        if (ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0) "wheel_speed" else "mouse_speed"
                    },
                    labelProvider = { ev ->
                        val st = AppI18n.s(act)
                        if (ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0) st.pcKbWheelSpeedTitle else st.pcKbMouseSpeedTitle
                    },
                    minProvider = { 25 },
                    maxProvider = { ev ->
                        if (ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0) 250 else 300
                    },
                    stepProvider = { 5 },
                    refProvider = { 100 },
                    formatValue = { it.toString() + "%" },
                    hintProvider = { ev ->
                        val ja = AppI18n.resolvedCode(act).startsWith("ja")
                        val isSrc = PcKeyboardBridge.isRunning && !PcKeyboardBridge.clipboardOnly &&
                            PcKeyboardBridge.currentHostId == host.hostKey
                        val canToggle = XrDeveloperModeHelper.isDeveloperOptionsEnabled(act) || PcKeyboardBridge.isRunning
                        when {
                            !canToggle && !isSrc -> if (ja) "開発者向けオプションを有効にしてください" else "Enable Developer Options for KB/Mouse share"
                            isSrc -> if (ja) "タップでKB/マウス共有を停止" else "Tap to stop KB/Mouse share"
                            ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0 ->
                                if (ja) "ホイール速度を調整（Shift）" else "Adjust scroll wheel speed (Shift)"
                            else -> if (ja) "タップでKB/マウス共有を開始（Shiftでホイール速度）" else "Tap to start KB/Mouse share (Shift: wheel speed)"
                        }
                    },
                    getCurrentValue = { ev ->
                        if (ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0) {
                            PcKeyboardBridge.getWheelSpeedPct(act)
                        } else {
                            PcKeyboardBridge.getMouseSpeedPct(act)
                        }
                    },
                    onApplyValue = { ev, nextPct, persist ->
                        if (ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0) {
                            val curM = PcKeyboardBridge.getMouseSpeedPct(act)
                            PcKeyboardBridge.setSensitivityPrefs(act, curM, nextPct, persist = persist)
                        } else {
                            val curW = PcKeyboardBridge.getWheelSpeedPct(act)
                            PcKeyboardBridge.setSensitivityPrefs(act, nextPct, curW, persist = persist)
                        }
                    },
                )

                quickAdjustHud.bindQuickHint(
                    targetView = lockTile,
                    hintKey = { "cc_lock_${host.hostKey}" },
                    hintProvider = {
                        val ja = AppI18n.resolvedCode(act).startsWith("ja")
                        val conn = act.isHostSessionConnected(host.hostKey, host.ip) && host.token.isNotEmpty()
                        when {
                            !conn -> if (ja) "PC未接続" else "PC disconnected"
                            StreamWindowRegistry.isHostSecureDesktopActive(host.hostKey) ->
                                if (ja) "ロック中 — タップでロック画面を表示" else "Locked — tap to show lock screen"
                            else -> if (ja) "タップでPCをロック" else "Tap to lock PC"
                        }
                    },
                )

                gridRow1.addView(spkTile)
                gridRow1.addView(micTile)
                gridRow2.addView(visTile)
                gridRow2.addView(kbTile)

                strip.addView(topRow)
                strip.addView(metaRow)
                strip.addView(gridRow1)
                strip.addView(gridRow2)
                strip.addView(lockTile)
                strip.addView(readout)
                stripsRow.addView(strip)
                hostStripRefs[host.hostKey] = HostStripRefs(strip, icon, name, roleLabel, modeBadge, spkTile, micTile, visTile, kbTile, lockTile, readout)
            }
        }

        // Dedicated VR vertical strip on the right (shown only while PCVR is active)
        if (vrActive) {
            stripsRow.addView(View(act).apply {
                setBackgroundColor(Color.parseColor("#2E323C"))
                layoutParams = LayoutParams(act.dpPx(1), act.dpPx(200)).apply {
                    marginStart = act.dpPx(VR_DIVIDER_MARGIN_DP)
                    marginEnd = act.dpPx(VR_DIVIDER_MARGIN_DP)
                    gravity = Gravity.CENTER_VERTICAL
                }
            })

            val vrStrip = LinearLayout(act).apply {
                orientation = VERTICAL
                setPadding(act.dpPx(14), act.dpPx(12), act.dpPx(14), act.dpPx(10))
                layoutParams = LayoutParams(act.dpPx(STRIP_W_DP), act.dpPx(STRIP_H_DP))
            }
            styleStripCard(vrStrip, null, false)

            val topRow = LinearLayout(act).apply {
                orientation = HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                isClickable = true
                isFocusable = true
                layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(20))
                setOnClickListener {
                    if (FullSpaceSessionController.isPcvrSessionActive()) {
                        FullSpaceSessionController.toggleVrFocusFromUi()
                    } else {
                        FullSpaceSessionController.startDetectedPcvrSession()
                    }
                    mainHandler.post { refresh() }
                }
            }
            val vrIcon = VrVisorIconView(act, Color.parseColor(COLOR_VR_CYAN)).apply {
                layoutParams = LayoutParams(act.dpPx(16), act.dpPx(16))
            }
            val vrTitle = TextView(act).apply {
                text = if (isJa) "VR 空間" else "VR"
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
                textSize = 14f
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                isSingleLine = true
                layoutParams = LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f).apply {
                    marginStart = act.dpPx(7)
                }
            }
            topRow.addView(vrIcon)
            topRow.addView(vrTitle)

            val subLabel = TextView(act).apply {
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                textSize = 11f
                isSingleLine = true
                ellipsize = TextUtils.TruncateAt.END
                layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(16)).apply {
                    topMargin = act.dpPx(3)
                }
            }

            val gridRow1 = LinearLayout(act).apply {
                orientation = HORIZONTAL
                layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                    topMargin = act.dpPx(10)
                }
            }
            val gridRow2 = LinearLayout(act).apply {
                orientation = HORIZONTAL
                layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                    topMargin = act.dpPx(TILE_GAP_DP)
                }
            }

            val vrMicTile = AudioIconButtonView(
                context = act,
                isMic = true,
                hasActiveVolume = {
                    val hk = FullSpaceSessionController.getVrHostEndpointForControlCenter()?.hostKey.orEmpty()
                    hk.isEmpty() || AudioBridge.getMicGainPercent(hk) > 0
                },
            ).apply {
                contentDescription = if (isJa) "VR マイク" else "VR Mic"
                layoutParams = tileLayoutParams(addStartMargin = true)
                setOnClickListener {
                    if (!FullSpaceSessionController.isPcvrSessionActive()) return@setOnClickListener
                    val vrEp = FullSpaceSessionController.getVrHostEndpointForControlCenter()
                    val hk = vrEp?.hostKey.orEmpty()
                    val currentlyActive = !MonitorControlPrefs.isPcvrMicMuted(act) &&
                        (hk.isEmpty() || AudioBridge.isMicOn(hk))
                    val nextMuted = currentlyActive
                    if (!nextMuted) {
                        if (!ensureVrHostAudioMicActive(requestPermission = true)) return@setOnClickListener
                        if (hk.isNotEmpty() && AudioBridge.getMicGainPercent(hk) == 0) {
                            AudioBridge.setMicGainPercent(100, hk, notify = true)
                            act.prefs.edit().putInt("audio_mic_gain_pct_$hk", 100).apply()
                        }
                    }
                    MonitorControlPrefs.setPcvrMicMuted(act, nextMuted)
                    FullSpaceVrSurfaceController.setMicMuted(nextMuted)
                    pushVrMic()
                    refresh()
                }
            }
            val vrVisTile = ControlIconTileView(act, ControlIconTileView.GlyphKind.VISIBILITY).apply {
                contentDescription = if (isJa) "VR 開始 / 停止・明るさ" else "VR Start / Stop & Opacity"
                layoutParams = tileLayoutParams(addStartMargin = false)
                setOnClickListener {
                    if (FullSpaceSessionController.isPcvrSessionActive()) {
                        FullSpaceSessionController.stopPcvrSession(zeroedBySlider = false)
                    } else {
                        FullSpaceSessionController.startDetectedPcvrSession()
                    }
                    refresh()
                }
            }
            val vrKbModeTile = ControlIconTileView(act, ControlIconTileView.GlyphKind.VR_KB_MODE).apply {
                contentDescription = if (isJa) "VR キーボードモード" else "VR Keyboard Mode"
                layoutParams = tileLayoutParams(addStartMargin = false)
                setOnClickListener {
                    if (!FullSpaceSessionController.isPcvrSessionActive()) return@setOnClickListener
                    FullSpaceSessionController.toggleVrTextModeFromInput()
                    mainHandler.post { refresh() }
                }
            }
            val vrReadout = TextView(act).apply {
                textSize = 11f
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                gravity = Gravity.CENTER
                isSingleLine = true
                layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                    topMargin = act.dpPx(8)
                }
            }

            quickAdjustHud.bindQuickControl(
                targetView = vrMicTile,
                settingKey = { "cc_vr_mic" },
                labelProvider = { AppI18n.s(act).micSensitivityTitle },
                minProvider = { 0 },
                maxProvider = { 200 },
                stepProvider = { 5 },
                refProvider = { 100 },
                meterProvider = {
                    val hk = FullSpaceSessionController.getVrHostEndpointForControlCenter()?.hostKey.orEmpty()
                    if (hk.isNotEmpty()) { { AudioBridge.getMicMeterLevel(hk) } } else null
                },
                formatValue = { v -> if (v <= 0) "OFF" else "${v}%" },
                hintProvider = {
                    val ja = AppI18n.resolvedCode(act).startsWith("ja")
                    val hk = FullSpaceSessionController.getVrHostEndpointForControlCenter()?.hostKey.orEmpty()
                    val activeNow = !MonitorControlPrefs.isPcvrMicMuted(act) &&
                        (hk.isEmpty() || AudioBridge.isMicOn(hk))
                    if (activeNow) {
                        if (ja) "タップでVRマイク消音" else "Tap to mute VR mic"
                    } else {
                        if (ja) "タップでVRマイクON" else "Tap to unmute VR mic"
                    }
                },
                getCurrentValue = {
                    val hk = FullSpaceSessionController.getVrHostEndpointForControlCenter()?.hostKey.orEmpty()
                    val activeNow = !MonitorControlPrefs.isPcvrMicMuted(act) &&
                        (hk.isEmpty() || AudioBridge.isMicOn(hk))
                    if (!activeNow) 0
                    else if (hk.isNotEmpty()) AudioBridge.getMicGainPercent(hk) else 100
                },
                onApplyValue = { _, nextPct, persist ->
                    if (!FullSpaceSessionController.isPcvrSessionActive()) return@bindQuickControl
                    val clamped = nextPct.coerceIn(0, 200)
                    val hk = FullSpaceSessionController.getVrHostEndpointForControlCenter()?.hostKey.orEmpty()
                    if (clamped > 0) {
                        val needsUnmuteOrStart = MonitorControlPrefs.isPcvrMicMuted(act) ||
                            (hk.isNotEmpty() && !AudioBridge.isMicOn(hk))
                        if (needsUnmuteOrStart) {
                            if (!ensureVrHostAudioMicActive(requestPermission = persist)) return@bindQuickControl
                            if (hk.isNotEmpty()) {
                                AudioBridge.setMicGainPercent(clamped, hk, notify = true)
                                if (persist) {
                                    act.prefs.edit().putInt("audio_mic_gain_pct_$hk", clamped).apply()
                                }
                            }
                            MonitorControlPrefs.setPcvrMicMuted(act, false)
                            FullSpaceVrSurfaceController.setMicMuted(false)
                            pushVrMic()
                        } else if (hk.isNotEmpty()) {
                            AudioBridge.setMicGainPercent(clamped, hk, notify = true)
                            if (persist) {
                                act.prefs.edit().putInt("audio_mic_gain_pct_$hk", clamped).apply()
                            }
                        }
                    } else {
                        if (hk.isNotEmpty()) {
                            AudioBridge.setMicGainPercent(0, hk, notify = true)
                            if (persist) {
                                act.prefs.edit().putInt("audio_mic_gain_pct_$hk", 0).apply()
                            }
                        }
                        if (persist && !MonitorControlPrefs.isPcvrMicMuted(act)) {
                            MonitorControlPrefs.setPcvrMicMuted(act, true)
                            FullSpaceVrSurfaceController.setMicMuted(true)
                            pushVrMic()
                        }
                    }
                    vrMicTile.invalidate()
                    refreshVrReadout(isJa)
                },
            )
            quickAdjustHud.bindQuickControl(
                targetView = vrVisTile,
                settingKey = { "cc_vr_opa" },
                labelProvider = { if (isJa) "VR 表示 / 不透明度" else "VR Show / Opacity" },
                minProvider = { 0 },
                maxProvider = { 100 },
                stepProvider = { 5 },
                refProvider = { 100 },
                formatValue = { v -> if (v <= 0) "OFF" else "${v}%" },
                hintProvider = {
                    val ja = AppI18n.resolvedCode(act).startsWith("ja")
                    if (!FullSpaceSessionController.isPcvrSessionActive()) {
                        if (ja) "タップでVR空間を開始" else "Tap to enter VR space"
                    } else {
                        if (ja) "タップでVR空間を停止 (0%)" else "Tap to stop VR space (0%)"
                    }
                },
                getCurrentValue = {
                    if (!FullSpaceSessionController.isPcvrSessionActive() ||
                        FullSpaceSessionController.isVrVisualHiddenForControlCenter()
                    ) {
                        0
                    } else {
                        (MonitorControlPrefs.getPcvrLuminance(act) * 100f).roundToInt().coerceIn(5, 100)
                    }
                },
                onApplyValue = { _, nextPct, persist ->
                    val clamped = nextPct.coerceIn(0, 100)
                    if (clamped == 0) {
                        if (FullSpaceSessionController.isPcvrSessionActive()) {
                            if (persist) {
                                FullSpaceSessionController.stopPcvrSession(zeroedBySlider = true)
                            } else {
                                FullSpaceSessionController.setVrVisualHiddenFromControlCenter(
                                    hidden = true,
                                    zeroedBySlider = true,
                                )
                            }
                        }
                        vrVisTile.activeState = false
                        vrVisTile.microLabel = ""
                    } else {
                        val lum = clamped / 100f
                        MonitorControlPrefs.setPcvrLuminance(act, lum)
                        if (FullSpaceSessionController.isPcvrSessionActive()) {
                            FullSpaceVrSurfaceController.updateRuntimeConfig(
                                qualityTier = MonitorControlPrefs.getPcvrQualityTier(act),
                                vrLuminance = lum,
                                cutoutMode = MonitorControlPrefs.getPcvrCutoutMode(act),
                                testPattern = false,
                            )
                            if (FullSpaceSessionController.isVrVisualHiddenForControlCenter()) {
                                FullSpaceSessionController.setVrVisualHiddenFromControlCenter(
                                    hidden = false,
                                    restoreLuminanceIfZeroed = false,
                                )
                            }
                            scheduleVrLumSync(lum)
                        } else if (persist) {
                            FullSpaceSessionController.startDetectedPcvrSession()
                        }
                        vrVisTile.activeState = true
                        vrVisTile.microLabel = if (clamped >= 95) "" else "${clamped}%"
                    }
                    refreshVrReadout(isJa)
                },
            )

            quickAdjustHud.bindQuickHint(
                targetView = vrKbModeTile,
                hintKey = { "cc_vr_kbmode" },
                hintProvider = {
                    val ja = AppI18n.resolvedCode(act).startsWith("ja")
                    if (!FullSpaceSessionController.isPcvrSessionActive()) {
                        if (ja) "VR停止中" else "VR stopped"
                    } else if (FullSpaceSessionController.isVrTextModeForControlCenter()) {
                        if (ja) "文字入力モード — タップ/F2で閉じる" else "Type mode — tap/F2 to close"
                    } else {
                        if (ja) "操作モード — タップ/F2で多言語入力欄" else "Move mode — tap/F2 for text input bar"
                    }
                },
            )

            gridRow1.addView(vrKbModeTile)
            gridRow1.addView(vrMicTile)
            gridRow2.addView(vrVisTile)
            gridRow2.addView(View(act).apply {
                layoutParams = tileLayoutParams(addStartMargin = true)
            })

            vrStrip.addView(topRow)
            vrStrip.addView(subLabel)
            vrStrip.addView(gridRow1)
            vrStrip.addView(gridRow2)
            vrStrip.addView(View(act).apply {
                layoutParams = LayoutParams(1, 0, 1f)
            })
            vrStrip.addView(vrReadout)
            stripsRow.addView(vrStrip)
            vrStripRefs = VrStripRefs(vrStrip, subLabel, vrMicTile, vrVisTile, vrKbModeTile, vrReadout)
        }
    }

    private fun refreshReadout(host: ControlCenterHostItem) {
        val refs = hostStripRefs[host.hostKey] ?: return
        if (!act.isHostSessionConnected(host.hostKey, host.ip)) {
            refs.readout.text = "—"
            return
        }
        val isJa = AppI18n.resolvedCode(act).startsWith("ja")
        val spkOn = AudioBridge.isSpeakerOn(host.hostKey)
        val volPct = AudioBridge.getVolumePercent(host.hostKey).coerceIn(0, 200)
        val hasOpenStreams = FullSpaceSessionController.hasOpen2dStreamsForHost(host.hostKey)
        val hostHidden = FullSpaceSessionController.isHostHidden(host.hostKey)
        val opa = FullSpaceSessionController.getHostOpacity(host.hostKey, act).coerceIn(0.05f, 1.0f)
        val opaPct = (((opa * 100f).roundToInt() / 5) * 5).coerceIn(5, 100)
        val spkReadout = if (spkOn && volPct > 0) "$volPct%" else if (isJa) "消音" else "Mute"
        val visReadout = when {
            !hasOpenStreams -> "—"
            hostHidden -> if (isJa) "退避中" else "Stashed"
            else -> "${opaPct}%"
        }
        refs.readout.text = "$spkReadout  •  $visReadout"
    }

    private fun refreshVrReadout(isJa: Boolean) {
        val refs = vrStripRefs ?: return
        if (!FullSpaceSessionController.isPcvrSessionActive()) {
            refs.readout.text = if (isJa) "待機中  •  0%" else "Standby  •  0%"
            return
        }
        val vrHidden = FullSpaceSessionController.isVrVisualHiddenForControlCenter()
        val lum = MonitorControlPrefs.getPcvrLuminance(act).coerceIn(0.05f, 1.0f)
        val lumPct = (((lum * 100f).roundToInt() / 5) * 5).coerceIn(5, 100)
        val vrHk = FullSpaceSessionController.getVrHostEndpointForControlCenter()?.hostKey.orEmpty()
        val micActive = !MonitorControlPrefs.isPcvrMicMuted(act) &&
            (vrHk.isEmpty() || (AudioBridge.isMicOn(vrHk) && AudioBridge.getMicGainPercent(vrHk) > 0))
        val micTxt = if (micActive) {
            if (isJa) "マイクON" else "Mic ON"
        } else {
            if (isJa) "マイク消音" else "Mic OFF"
        }
        val visTxt = if (vrHidden) (if (isJa) "非表示" else "Hidden") else "${lumPct}%"
        refs.readout.text = "$micTxt  •  $visTxt"
    }

    private fun tileLayoutParams(addStartMargin: Boolean): LayoutParams =
        LayoutParams(act.dpPx(TILE_W_DP), act.dpPx(TILE_H_DP)).apply {
            if (addStartMargin) marginStart = act.dpPx(TILE_GAP_DP)
        }

    private fun styleStripCard(strip: LinearLayout, strokeColor: Int?, emphasized: Boolean) {
        val gd = (strip.background as? GradientDrawable) ?: GradientDrawable().also {
            strip.background = it
        }
        gd.setColor(Color.parseColor("#16181D"))
        gd.cornerRadius = act.dpPx(18).toFloat()
        if (strokeColor != null && emphasized) {
            gd.setStroke(act.dpPx(2).coerceAtLeast(2), strokeColor)
        } else {
            gd.setStroke(act.dpPx(1), Color.parseColor("#2B2E37"))
        }
    }

    private fun accentWithAlpha(color: Int, alpha: Int): Int =
        Color.argb(alpha.coerceIn(0, 255), Color.red(color), Color.green(color), Color.blue(color))

    private fun setHostAudioEnabled(host: ControlCenterHostItem, spk: Boolean, mic: Boolean) {
        act.prefs.edit().putBoolean("speaker_on_${host.hostKey}", spk).apply()
        if (host.ip.isEmpty() || host.port <= 0 || host.token.isEmpty()) return
        AudioBridge.updateConfig(
            ip = host.ip,
            port = host.port,
            token = host.token,
            spk = spk,
            mic = mic,
            mutePc = AudioBridge.mutePcOn,
            context = act,
            hostId = host.hostKey,
            hostName = host.hostName,
        )
    }

    private fun toggleHostSpeaker(host: ControlCenterHostItem) {
        val nextSpk = !AudioBridge.isSpeakerOn(host.hostKey)
        if (nextSpk && AudioBridge.getVolumePercent(host.hostKey) == 0) {
            AudioBridge.setVolumePercent(100, host.hostKey, notify = true)
            act.prefs.edit().putInt("audio_volume_pct_${host.hostKey}", 100).apply()
        }
        val nextMic = AudioBridge.isMicOn(host.hostKey)
        setHostAudioEnabled(host, spk = nextSpk, mic = nextMic)
        refresh()
    }

    private fun toggleHostMic(host: ControlCenterHostItem) {
        val micOnHere = AudioBridge.isMicOn(host.hostKey)
        if (!micOnHere && act.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            act.requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), 1001)
            return
        }
        if (!micOnHere && AudioBridge.getMicGainPercent(host.hostKey) == 0) {
            AudioBridge.setMicGainPercent(100, host.hostKey, notify = true)
            act.prefs.edit().putInt("audio_mic_gain_pct_${host.hostKey}", 100).apply()
        }
        val nextSpk = AudioBridge.isSpeakerOn(host.hostKey)
        val nextMic = !micOnHere
        setHostAudioEnabled(host, spk = nextSpk, mic = nextMic)
        if (nextMic && host.isVrHost && FullSpaceSessionController.isPcvrSessionActive() &&
            MonitorControlPrefs.isPcvrMicMuted(act)
        ) {
            MonitorControlPrefs.setPcvrMicMuted(act, false)
            FullSpaceVrSurfaceController.setMicMuted(false)
            pushVrMic()
        }
        refresh()
    }

    private fun cancelVrLumSync() {
        vrLumSyncRunnable?.let { mainHandler.removeCallbacks(it) }
        vrLumSyncRunnable = null
    }

    private fun scheduleVrLumSync(lum: Float) {
        cancelVrLumSync()
        val r = Runnable {
            vrLumSyncRunnable = null
            val ep = FullSpaceSessionController.getVrHostEndpointForControlCenter() ?: return@Runnable
            if (ep.ip.isEmpty() || ep.port <= 0 || ep.token.isEmpty()) return@Runnable
            val cutout = MonitorControlPrefs.getPcvrCutoutMode(act)
            Thread({
                Desk2XRProtocol.setHostVrConfig(
                    ep.ip, ep.port, ep.token,
                    enabled = true,
                    vrLuminance = lum,
                    cutoutMode = cutout,
                )
            }, "Desk2XR-CcVrLum").start()
        }
        vrLumSyncRunnable = r
        mainHandler.postDelayed(r, VR_LUM_DEBOUNCE_MS)
    }

    private fun ensureVrHostAudioMicActive(requestPermission: Boolean): Boolean {
        val ep = FullSpaceSessionController.getVrHostEndpointForControlCenter() ?: return true
        if (ep.hostKey.isEmpty() || ep.ip.isEmpty() || ep.port <= 0 || ep.token.isEmpty()) return true
        if (AudioBridge.isMicOn(ep.hostKey)) return true
        if (act.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            if (requestPermission) {
                act.requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), 1001)
            }
            return false
        }
        setHostAudioEnabled(ep, spk = AudioBridge.isSpeakerOn(ep.hostKey), mic = true)
        return true
    }

    private fun pushVrMic() {
        val ep = FullSpaceSessionController.getVrHostEndpointForControlCenter() ?: return
        if (ep.ip.isEmpty() || ep.port <= 0 || ep.token.isEmpty()) return
        val lum = MonitorControlPrefs.getPcvrLuminance(act)
        val cutout = MonitorControlPrefs.getPcvrCutoutMode(act)
        val micMuted = MonitorControlPrefs.isPcvrMicMuted(act)
        Thread({
            Desk2XRProtocol.setHostVrConfig(
                ep.ip, ep.port, ep.token,
                enabled = true,
                vrLuminance = lum,
                cutoutMode = cutout,
                micMuted = micMuted,
            )
        }, "Desk2XR-CcVrMic").start()
    }

    private fun resolveFocused2dHostKey(vrActive: Boolean, vrFocused: Boolean): String {
        if (vrActive && vrFocused) return ""
        val focused2d = StreamWindowRegistry.currentFocusedHostPair()
            ?: FullSpaceSessionController.resolveFocused2dTargetForControlCenter()
        return focused2d?.first.orEmpty()
    }

    private class GlobalActionIconView(
        context: Context,
        private val kind: Kind,
    ) : View(context) {
        enum class Kind { SPACE_MODE, STASH_ALL, LOCK_ALL }

        var activeState: Boolean = false
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }
        var lockedAccent: Boolean = false
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }
        var dimmedDisabled: Boolean = false
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }
        private var hovered: Boolean = false
        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
        private val glyphPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            strokeJoin = Paint.Join.ROUND
            strokeCap = Paint.Cap.ROUND
        }
        private val rect = RectF()
        private val path = Path()

        init {
            isClickable = true
            isFocusable = true
        }

        override fun onHoverChanged(hovered: Boolean) {
            super.onHoverChanged(hovered)
            if (this.hovered != hovered) {
                this.hovered = hovered
                invalidate()
            }
        }

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 0f || h <= 0f) return
            val inset = context.dpPx(1).toFloat()
            val corner = context.dpPx(10).toFloat()
            rect.set(inset, inset, w - inset, h - inset)

            val showHover = hovered && !dimmedDisabled
            val fgColor: Int
            if (lockedAccent) {
                bgPaint.color = Color.parseColor(if (showHover) COLOR_LOCKED_BG_HOVER else COLOR_LOCKED_BG)
                borderPaint.color = Color.parseColor(COLOR_LOCKED_STROKE)
                borderPaint.strokeWidth = context.dpPx(1).toFloat().coerceAtLeast(1.5f)
                fgColor = Color.parseColor(COLOR_LOCKED_AMBER)
            } else if (activeState) {
                bgPaint.color = Color.parseColor(if (showHover) "#F2F4F8" else MonochromeTokens.ACCENT_LIGHT)
                borderPaint.strokeWidth = 0f
                fgColor = Color.parseColor(MonochromeTokens.ON_ACCENT_DARK)
            } else {
                bgPaint.color = Color.parseColor(if (showHover) "#2F323A" else MonochromeTokens.SURFACE_CONTAINER_HIGH)
                borderPaint.color = Color.parseColor(if (showHover) "#525763" else MonochromeTokens.BORDER_SUBTLE)
                borderPaint.strokeWidth = context.dpPx(1).toFloat()
                fgColor = Color.parseColor(
                    if (dimmedDisabled) MonochromeTokens.TEXT_DISABLED
                    else if (showHover) MonochromeTokens.TEXT_PRIMARY
                    else MonochromeTokens.TEXT_SECONDARY
                )
            }

            canvas.drawRoundRect(rect, corner, corner, bgPaint)
            if (borderPaint.strokeWidth > 0f) {
                canvas.drawRoundRect(rect, corner, corner, borderPaint)
            }

            val cx = w * 0.5f
            val cy = h * 0.5f
            val box = minOf(w, h) * 0.62f
            when (kind) {
                Kind.SPACE_MODE -> drawSpaceModeGlyph(canvas, cx, cy, box, fgColor, glyphPaint, rect)
                Kind.STASH_ALL -> drawVisibilityGlyph(
                    canvas, cx, cy, box, fgColor,
                    slashed = !activeState && !dimmedDisabled,
                    glyphPaint, path,
                )
                Kind.LOCK_ALL -> drawPadlockGlyph(canvas, cx, cy, box, fgColor, locked = true, glyphPaint, rect)
            }
        }
    }

    private class ControlIconTileView(
        context: Context,
        private val kind: GlyphKind,
    ) : View(context) {
        enum class GlyphKind { VISIBILITY, KEYBOARD, LOCK, VR_KB_MODE }

        var activeState: Boolean = false
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }
        var lockedAccent: Boolean = false
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }
        var dimmedDisabled: Boolean = false
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }
        var microLabel: String = ""
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }
        private var hovered: Boolean = false

        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
        private val glyphPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            strokeJoin = Paint.Join.ROUND
            strokeCap = Paint.Cap.ROUND
        }
        private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            textAlign = Paint.Align.CENTER
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        }
        private val rect = RectF()
        private val path = Path()

        init {
            isClickable = true
            isFocusable = true
        }

        override fun onHoverChanged(hovered: Boolean) {
            super.onHoverChanged(hovered)
            if (this.hovered != hovered) {
                this.hovered = hovered
                invalidate()
            }
        }

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 0f || h <= 0f) return
            val inset = context.dpPx(1).toFloat()
            val corner = context.dpPx(10).toFloat()
            rect.set(inset, inset, w - inset, h - inset)

            val showHover = hovered && !dimmedDisabled
            val fgColor: Int
            if (lockedAccent) {
                bgPaint.color = Color.parseColor(if (showHover) COLOR_LOCKED_BG_HOVER else COLOR_LOCKED_BG)
                borderPaint.color = Color.parseColor(COLOR_LOCKED_STROKE)
                borderPaint.strokeWidth = context.dpPx(1).toFloat().coerceAtLeast(1.5f)
                fgColor = Color.parseColor(COLOR_LOCKED_AMBER)
            } else if (activeState) {
                bgPaint.color = Color.parseColor(if (showHover) "#F2F4F8" else MonochromeTokens.ACCENT_LIGHT)
                borderPaint.strokeWidth = 0f
                fgColor = Color.parseColor(MonochromeTokens.ON_ACCENT_DARK)
            } else {
                bgPaint.color = Color.parseColor(if (showHover) "#2F323A" else MonochromeTokens.SURFACE_CONTAINER_HIGH)
                borderPaint.color = Color.parseColor(if (showHover) "#525763" else MonochromeTokens.BORDER_SUBTLE)
                borderPaint.strokeWidth = context.dpPx(1).toFloat()
                fgColor = Color.parseColor(
                    if (dimmedDisabled) MonochromeTokens.TEXT_DISABLED
                    else if (showHover) MonochromeTokens.TEXT_PRIMARY
                    else MonochromeTokens.TEXT_SECONDARY
                )
            }

            canvas.drawRoundRect(rect, corner, corner, bgPaint)
            if (borderPaint.strokeWidth > 0f) {
                canvas.drawRoundRect(rect, corner, corner, borderPaint)
            }

            val hasLabel = microLabel.isNotEmpty()
            val cx = w * 0.5f
            val cy = if (hasLabel) h * 0.38f else h * 0.5f
            val box = minOf(w, h) * (if (hasLabel) 0.44f else 0.54f)

            when (kind) {
                GlyphKind.VISIBILITY -> drawVisibilityGlyph(
                    canvas, cx, cy, box, fgColor,
                    slashed = !activeState && !dimmedDisabled,
                    glyphPaint, path,
                )
                GlyphKind.KEYBOARD -> drawKeyboardGlyph(canvas, cx, cy, box, fgColor)
                GlyphKind.LOCK -> drawPadlockGlyph(canvas, cx, cy, box, fgColor, locked = lockedAccent, glyphPaint, rect)
                GlyphKind.VR_KB_MODE -> drawVrKbModeGlyph(canvas, cx, cy, box, fgColor, textMode = activeState)
            }

            if (hasLabel) {
                labelPaint.color = fgColor
                labelPaint.textSize = TypedValue.applyDimension(
                    TypedValue.COMPLEX_UNIT_SP, 9.5f, context.resources.displayMetrics
                )
                canvas.drawText(microLabel, cx, h - context.dpPx(7).toFloat(), labelPaint)
            }
        }

        private fun drawKeyboardGlyph(canvas: Canvas, cx: Float, cy: Float, box: Float, color: Int) {
            val hw = box * 0.48f
            val hh = box * 0.30f
            val sw = (box * 0.095f).coerceAtLeast(1.8f)
            glyphPaint.color = color
            glyphPaint.style = Paint.Style.STROKE
            glyphPaint.strokeWidth = sw
            rect.set(cx - hw, cy - hh, cx + hw, cy + hh)
            canvas.drawRoundRect(rect, box * 0.09f, box * 0.09f, glyphPaint)
            glyphPaint.style = Paint.Style.FILL
            val dr = (box * 0.055f).coerceAtLeast(1.4f)
            for (rx in floatArrayOf(-0.27f, -0.09f, 0.09f, 0.27f)) {
                canvas.drawCircle(cx + box * rx, cy - box * 0.09f, dr, glyphPaint)
                canvas.drawCircle(cx + box * rx, cy + box * 0.04f, dr, glyphPaint)
            }
            glyphPaint.style = Paint.Style.STROKE
            canvas.drawLine(cx - box * 0.20f, cy + box * 0.17f, cx + box * 0.20f, cy + box * 0.17f, glyphPaint)
        }

        private fun drawVrKbModeGlyph(canvas: Canvas, cx: Float, cy: Float, box: Float, color: Int, textMode: Boolean) {
            val sw = (box * 0.105f).coerceAtLeast(1.8f)
            glyphPaint.color = color
            glyphPaint.strokeWidth = sw
            glyphPaint.style = Paint.Style.STROKE
            if (textMode) {
                path.reset()
                path.moveTo(cx - box * 0.28f, cy + box * 0.32f)
                path.lineTo(cx, cy - box * 0.32f)
                path.lineTo(cx + box * 0.28f, cy + box * 0.32f)
                canvas.drawPath(path, glyphPaint)
                canvas.drawLine(cx - box * 0.16f, cy + box * 0.08f, cx + box * 0.16f, cy + box * 0.08f, glyphPaint)
            } else {
                val r = box * 0.34f
                val tip = box * 0.11f
                canvas.drawLine(cx, cy - r, cx, cy + r, glyphPaint)
                canvas.drawLine(cx - r, cy, cx + r, cy, glyphPaint)
                canvas.drawLine(cx - tip, cy - r + tip, cx, cy - r, glyphPaint)
                canvas.drawLine(cx + tip, cy - r + tip, cx, cy - r, glyphPaint)
                canvas.drawLine(cx - tip, cy + r - tip, cx, cy + r, glyphPaint)
                canvas.drawLine(cx + tip, cy + r - tip, cx, cy + r, glyphPaint)
                canvas.drawLine(cx - r + tip, cy - tip, cx - r, cy, glyphPaint)
                canvas.drawLine(cx - r + tip, cy + tip, cx - r, cy, glyphPaint)
                canvas.drawLine(cx + r - tip, cy - tip, cx + r, cy, glyphPaint)
                canvas.drawLine(cx + r - tip, cy + tip, cx + r, cy, glyphPaint)
            }
        }
    }

    private class ControlStripScrollView(context: Context) : HorizontalScrollView(context) {
        private val tmpRect = Rect()
        private var downOnIconTile = false

        override fun onInterceptTouchEvent(ev: MotionEvent): Boolean {
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downOnIconTile = isPointOnIconTile(this, ev.x.toInt() + scrollX, ev.y.toInt() + scrollY)
                    if (downOnIconTile) return false
                }
                MotionEvent.ACTION_MOVE -> {
                    if (downOnIconTile) return false
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    val block = downOnIconTile
                    downOnIconTile = false
                    if (block) return false
                }
            }
            return super.onInterceptTouchEvent(ev)
        }

        private fun isPointOnIconTile(root: ViewGroup, x: Int, y: Int): Boolean {
            for (i in 0 until root.childCount) {
                val child = root.getChildAt(i)
                if (child.visibility != VISIBLE) continue
                if (child is AudioIconButtonView || child is ControlIconTileView) {
                    tmpRect.set(0, 0, child.width, child.height)
                    offsetDescendantRectToMyCoords(child, tmpRect)
                    if (tmpRect.contains(x, y)) return true
                } else if (child is ViewGroup) {
                    if (isPointOnIconTile(child, x, y)) return true
                }
            }
            return false
        }
    }

    companion object {
        private const val GLOBAL_BTN_W_DP = 54
        private const val GLOBAL_BTN_H_DP = 36
        private const val GLOBAL_BTN_GAP_DP = 14
        private const val STRIP_W_DP = 176
        private const val STRIP_H_DP = 286
        private const val STRIP_GAP_DP = 14
        private const val VR_DIVIDER_MARGIN_DP = 12
        private const val TILE_W_DP = 68
        private const val TILE_H_DP = 56
        private const val TILE_GAP_DP = 10
        private const val BOTTOM_HUD_SPACE_DP = 76

        private const val REFRESH_INTERVAL_MS = 500L
        private const val VR_LUM_DEBOUNCE_MS = 120L

        private const val COLOR_VR_CYAN = "#38BDF8"
        private const val COLOR_LOCKED_AMBER = "#FBBF24"
        private const val COLOR_LOCKED_STROKE = "#F59E0B"
        private const val COLOR_LOCKED_BG = "#2D2310"
        private const val COLOR_LOCKED_BG_HOVER = "#3D2F16"

        private fun drawVisibilityGlyph(
            canvas: Canvas,
            cx: Float,
            cy: Float,
            box: Float,
            color: Int,
            slashed: Boolean,
            paint: Paint,
            path: Path,
        ) {
            val rx = box * 0.48f
            val ry = box * 0.30f
            val sw = (box * 0.095f).coerceAtLeast(1.8f)
            paint.color = color
            paint.strokeWidth = sw
            paint.style = Paint.Style.STROKE
            path.reset()
            path.moveTo(cx - rx, cy)
            path.quadTo(cx, cy - ry * 2f, cx + rx, cy)
            path.quadTo(cx, cy + ry * 2f, cx - rx, cy)
            path.close()
            canvas.drawPath(path, paint)

            paint.style = Paint.Style.FILL
            canvas.drawCircle(cx, cy, box * 0.145f, paint)

            if (slashed) {
                paint.style = Paint.Style.STROKE
                paint.strokeWidth = sw * 1.15f
                canvas.drawLine(cx - box * 0.42f, cy + box * 0.38f, cx + box * 0.42f, cy - box * 0.38f, paint)
            }
        }

        private fun drawPadlockGlyph(
            canvas: Canvas,
            cx: Float,
            cy: Float,
            box: Float,
            color: Int,
            locked: Boolean,
            paint: Paint,
            rect: RectF,
        ) {
            val sw = (box * 0.10f).coerceAtLeast(1.7f)
            paint.color = color
            paint.style = Paint.Style.STROKE
            paint.strokeWidth = sw
            val bw = box * 0.32f
            val bh = box * 0.24f
            val bodyTop = cy - box * 0.04f
            rect.set(cx - bw, bodyTop, cx + bw, bodyTop + bh * 2f)
            canvas.drawRoundRect(rect, box * 0.08f, box * 0.08f, paint)

            val sr = box * 0.19f
            val shackleBottom = bodyTop
            val shackleTop = shackleBottom - sr * 1.45f
            if (locked) {
                rect.set(cx - sr, shackleTop, cx + sr, shackleTop + sr * 2f)
                canvas.drawArc(rect, 180f, 180f, false, paint)
                canvas.drawLine(cx - sr, shackleTop + sr, cx - sr, shackleBottom, paint)
                canvas.drawLine(cx + sr, shackleTop + sr, cx + sr, shackleBottom, paint)
            } else {
                val lift = box * 0.10f
                val openTop = shackleTop - lift
                rect.set(cx - sr, openTop, cx + sr, openTop + sr * 2f)
                canvas.drawArc(rect, 180f, 180f, false, paint)
                canvas.drawLine(cx - sr, openTop + sr, cx - sr, shackleBottom, paint)
                canvas.drawLine(cx + sr, openTop + sr, cx + sr, shackleBottom - lift * 1.15f, paint)
            }

            paint.style = Paint.Style.FILL
            canvas.drawCircle(cx, bodyTop + bh, (box * 0.07f).coerceAtLeast(1.6f), paint)
        }

        private fun drawSpaceModeGlyph(
            canvas: Canvas,
            cx: Float,
            cy: Float,
            box: Float,
            color: Int,
            paint: Paint,
            rect: RectF,
        ) {
            val sw = (box * 0.095f).coerceAtLeast(1.6f)
            paint.color = color
            paint.style = Paint.Style.STROKE
            paint.strokeWidth = sw
            val outer = box * 0.44f
            val leg = box * 0.17f
            // Four corner brackets
            canvas.drawLine(cx - outer, cy - outer, cx - outer + leg, cy - outer, paint)
            canvas.drawLine(cx - outer, cy - outer, cx - outer, cy - outer + leg, paint)
            canvas.drawLine(cx + outer, cy - outer, cx + outer - leg, cy - outer, paint)
            canvas.drawLine(cx + outer, cy - outer, cx + outer, cy - outer + leg, paint)
            canvas.drawLine(cx - outer, cy + outer, cx - outer + leg, cy + outer, paint)
            canvas.drawLine(cx - outer, cy + outer, cx - outer, cy + outer - leg, paint)
            canvas.drawLine(cx + outer, cy + outer, cx + outer - leg, cy + outer, paint)
            canvas.drawLine(cx + outer, cy + outer, cx + outer, cy + outer - leg, paint)
            // Centered rounded display frame
            val fw = box * 0.23f
            val fh = box * 0.15f
            rect.set(cx - fw, cy - fh, cx + fw, cy + fh)
            canvas.drawRoundRect(rect, box * 0.05f, box * 0.05f, paint)
        }

        fun drawSlidersGlyph(canvas: Canvas, cx: Float, cy: Float, radius: Float, lineColor: Int, knobColor: Int) {
            val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = lineColor
                style = Paint.Style.STROKE
                strokeCap = Paint.Cap.ROUND
                strokeWidth = (radius * 0.18f).coerceAtLeast(1.8f)
            }
            val knobPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = knobColor
                style = Paint.Style.FILL
            }
            val hw = radius * 0.88f
            val kr = (radius * 0.22f).coerceAtLeast(2.2f)
            val dy = radius * 0.56f
            val ys = floatArrayOf(cy - dy, cy, cy + dy)
            val kx = floatArrayOf(cx - hw * 0.32f, cx + hw * 0.38f, cx - hw * 0.08f)
            for (i in ys.indices) {
                canvas.drawLine(cx - hw, ys[i], cx + hw, ys[i], paint)
                canvas.drawCircle(kx[i], ys[i], kr, knobPaint)
            }
        }
    }
}
