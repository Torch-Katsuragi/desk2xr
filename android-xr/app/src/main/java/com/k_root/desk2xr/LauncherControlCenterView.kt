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
 * - Horizontal row of vertical device strips (176x264dp, 2x2 icon tiles 68x60dp)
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

    private val titleView: TextView
    private val summaryView: TextView
    private val routingCapsule: LinearLayout
    private val routingSourceDot: View
    private val routingSourceText: TextView
    private val routingTargetDot: View
    private val routingTargetText: TextView
    private val all2dBtn: HeaderAll2dIconView
    private val stripsRow: LinearLayout

    private var vrStripRefs: VrStripRefs? = null
    private val hostStripRefs = LinkedHashMap<String, HostStripRefs>()
    private var lastStructureSig: String = ""

    private class VrStripRefs(
        val strip: LinearLayout,
        val subLabel: TextView,
        val micTile: AudioIconButtonView,
        val visTile: ControlIconTileView,
        val kbModeTile: ControlIconTileView,
        val exitTile: ControlIconTileView,
        val readout: TextView,
    )

    private class HostStripRefs(
        val strip: LinearLayout,
        val dot: View,
        val name: TextView,
        val roleLabel: TextView,
        val spkTile: AudioIconButtonView,
        val micTile: AudioIconButtonView,
        val visTile: ControlIconTileView,
        val kbTile: ControlIconTileView,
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
        setPadding(act.dpPx(20), act.dpPx(16), act.dpPx(20), act.dpPx(16))
        background = GradientDrawable().apply {
            setColor(Color.parseColor(LauncherTabColors.TAB_DECK_BG))
            cornerRadius = act.dpPx(14).toFloat()
            setStroke(act.dpPx(1), Color.parseColor(LauncherTabColors.TAB_DECK_BORDER))
        }
        layoutParams = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT,
        ).apply {
            topMargin = act.dpPx(8)
        }

        // Top status bar (40dp)
        val topBar = LinearLayout(act).apply {
            orientation = HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(40))
        }

        val leftTitleCol = LinearLayout(act).apply {
            orientation = HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f)
        }
        titleView = TextView(act).apply {
            text = "Control Center"
            textSize = 15f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
            isSingleLine = true
        }
        summaryView = TextView(act).apply {
            textSize = 12f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            isSingleLine = true
            layoutParams = LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT).apply {
                marginStart = act.dpPx(10)
            }
        }
        leftTitleCol.addView(titleView)
        leftTitleCol.addView(summaryView)

        // KB & Mouse routing capsule
        routingCapsule = LinearLayout(act).apply {
            orientation = HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(act.dpPx(12), act.dpPx(7), act.dpPx(12), act.dpPx(7))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#15171C"))
                cornerRadius = act.dpPx(12).toFloat()
                setStroke(act.dpPx(1), Color.parseColor(MonochromeTokens.BORDER_SUBTLE))
            }
            setOnClickListener {
                if (FullSpaceSessionController.isPcvrSessionActive()) {
                    FullSpaceSessionController.toggleVrFocusFromUi()
                    mainHandler.post { refresh() }
                }
            }
        }
        val miniKb = MiniKeyboardGlyphView(act).apply {
            layoutParams = LayoutParams(act.dpPx(14), act.dpPx(14)).apply {
                marginEnd = act.dpPx(7)
            }
        }
        routingSourceDot = makeDot(act, act.dpPx(8))
        routingSourceText = TextView(act).apply {
            setTextColor(Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
            textSize = 12f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            isSingleLine = true
            ellipsize = TextUtils.TruncateAt.END
            maxWidth = act.dpPx(130)
            layoutParams = LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT).apply {
                marginStart = act.dpPx(6)
            }
        }
        val arrowText = TextView(act).apply {
            text = " → "
            setTextColor(Color.parseColor("#6B7280"))
            textSize = 11.5f
        }
        routingTargetDot = makeDot(act, act.dpPx(8))
        routingTargetText = TextView(act).apply {
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
            textSize = 12f
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            isSingleLine = true
            ellipsize = TextUtils.TruncateAt.END
            maxWidth = act.dpPx(130)
            layoutParams = LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT).apply {
                marginStart = act.dpPx(6)
            }
        }
        routingCapsule.addView(miniKb)
        routingCapsule.addView(routingSourceDot)
        routingCapsule.addView(routingSourceText)
        routingCapsule.addView(arrowText)
        routingCapsule.addView(routingTargetDot)
        routingCapsule.addView(routingTargetText)

        all2dBtn = HeaderAll2dIconView(act).apply {
            layoutParams = LayoutParams(act.dpPx(34), act.dpPx(34)).apply {
                marginStart = act.dpPx(8)
            }
            visibility = View.GONE
            setOnClickListener {
                FullSpaceSessionController.toggleStashMonitorsFromControlCenter()
                mainHandler.post { refresh() }
            }
        }

        topBar.addView(leftTitleCol)
        topBar.addView(routingCapsule)
        topBar.addView(all2dBtn)
        addView(topBar)

        // Hairline divider
        addView(View(act).apply {
            setBackgroundColor(Color.parseColor("#2B2E36"))
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(1)).apply {
                topMargin = act.dpPx(12)
            }
        })

        // Channel-strip stage + open 68dp bottom air space for Home's QuickAdjustHudOverlay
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

    fun isTouchInsideRoutingCapsule(rawX: Float, rawY: Float): Boolean {
        if (visibility != View.VISIBLE || !routingCapsule.isShown) return false
        val loc = IntArray(2)
        routingCapsule.getLocationOnScreen(loc)
        return rawX >= loc[0] && rawX <= loc[0] + routingCapsule.width &&
            rawY >= loc[1] && rawY <= loc[1] + routingCapsule.height
    }

    fun setActive(isActive: Boolean) {
        if (active == isActive) {
            if (isActive) refresh()
            return
        }
        active = isActive
        if (isActive) {
            refresh()
            mainHandler.removeCallbacks(tickRunnable)
            mainHandler.postDelayed(tickRunnable, REFRESH_INTERVAL_MS)
        } else {
            mainHandler.removeCallbacks(tickRunnable)
            cancelVrLumSync()
            quickAdjustHud.hideImmediately()
        }
    }

    fun refresh() {
        if (act.isFinishing || act.isDestroyed) return
        val isJa = AppI18n.resolvedCode(act).startsWith("ja")
        val inFull = FullSpaceSessionController.isFullSpaceActive
        val vrActive = inFull && FullSpaceSessionController.isPcvrSessionActive()
        val vrFocused = vrActive && FullSpaceSessionController.isVrFocusedForControlCenter()
        val vrTextMode = vrActive && FullSpaceSessionController.isVrTextModeForControlCenter()
        val all2dShown = FullSpaceSessionController.isAll2dShownForControlCenter()

        val hosts = collectHosts(vrActive)
        titleView.text = if (isJa) "コントロールセンター" else "Control Center"
        summaryView.text = buildString {
            append("${hosts.size} PC")
            if (hosts.size != 1 && !isJa) append('s')
            if (vrActive) append("  •  VR")
        }

        all2dBtn.visibility = if (inFull) View.VISIBLE else View.GONE
        if (inFull) {
            all2dBtn.isActiveState = all2dShown
            all2dBtn.contentDescription = if (isJa) {
                if (all2dShown) "2D画面を隠す" else "2D画面を表示"
            } else {
                if (all2dShown) "Hide all 2D monitors" else "Show all 2D monitors"
            }
        }

        val (srcColor, srcLabel) = resolveKbSource(isJa)
        val (dstColor, dstLabel, dstHostKey) = resolveKbTarget(isJa, vrActive, vrFocused, vrTextMode)
        applyDotColor(routingSourceDot, srcColor)
        routingSourceText.text = srcLabel
        applyDotColor(routingTargetDot, dstColor)
        routingTargetText.text = dstLabel
        routingCapsule.isClickable = vrActive
        routingCapsule.isFocusable = vrActive

        val sig = buildString {
            append(if (vrActive) "vr=1;" else "vr=0;")
            append(if (isJa) "ja;" else "en;")
            for (h in hosts) {
                append(h.hostKey).append('|').append(if (h.isVrHost) '1' else '0').append(',')
            }
        }
        if (sig != lastStructureSig) {
            lastStructureSig = sig
            rebuildStrips(isJa, vrActive, hosts)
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
            val accent = HostColorStore.colorIntForHost(act, host.hostKey)
            val isTarget = dstHostKey.isNotEmpty() && dstHostKey == host.hostKey
            val isSource = kbSourceHostId.isNotEmpty() && kbSourceHostId == host.hostKey
            applyDotColor(refs.dot, accent)
            refs.name.text = host.hostName.ifBlank { host.ip }
            refs.roleLabel.text = when {
                isSource && isTarget -> if (isJa) "KB元 / 操作先" else "KB / Active"
                isSource -> if (isJa) "KB 入力元" else "KB Source"
                isTarget -> if (isJa) "操作先" else "Active"
                else -> "2D"
            }
            refs.roleLabel.setTextColor(
                if (isTarget) Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
                else Color.parseColor(MonochromeTokens.TEXT_SECONDARY)
            )
            styleStripCard(refs.strip, if (isTarget) accentWithAlpha(accent, 0xB8) else null, isTarget)

            val spkOn = AudioBridge.isSpeakerOn(host.hostKey)
            val volPct = AudioBridge.getVolumePercent(host.hostKey).coerceIn(0, 200)
            refs.spkTile.iconActive = spkOn
            refs.spkTile.invalidate()
            refs.micTile.iconActive = AudioBridge.isMicOn(host.hostKey)
            refs.micTile.invalidate()

            val hostHidden = FullSpaceSessionController.isHostHidden(host.hostKey)
            val opa = FullSpaceSessionController.getHostOpacity(host.hostKey, act).coerceIn(0.05f, 1.0f)
            val opaPct = (((opa * 100f).roundToInt() / 5) * 5).coerceIn(5, 100)
            refs.visTile.activeState = !hostHidden
            refs.visTile.microLabel = if (hostHidden || opaPct >= 95) "" else "${opaPct}%"

            refs.kbTile.activeState = isSource
            refs.kbTile.dimmedDisabled = !canToggleKb && !isSource
            refs.kbTile.isEnabled = canToggleKb || isSource

            val spkReadout = if (spkOn && volPct > 0) "$volPct%" else if (isJa) "消音" else "Mute"
            val visReadout = if (hostHidden) (if (isJa) "非表示" else "Hidden") else "${opaPct}%"
            refs.readout.text = "$spkReadout  •  $visReadout"
        }

        if (vrActive) {
            vrStripRefs?.let { refs ->
                val vrEndpoint = FullSpaceSessionController.getVrHostEndpointForControlCenter()
                val hostTag = vrEndpoint?.hostName?.takeIf { it.isNotBlank() }
                refs.subLabel.text = when {
                    !hostTag.isNullOrBlank() -> hostTag
                    vrTextMode -> if (isJa) "文字入力" else "Type"
                    else -> if (isJa) "操作" else "Move"
                }
                styleStripCard(refs.strip, if (vrFocused) Color.parseColor("#B838BDF8") else null, vrFocused)

                val vrHk = vrEndpoint?.hostKey.orEmpty()
                val vrMicActive = !MonitorControlPrefs.isPcvrMicMuted(act) &&
                    (vrHk.isEmpty() || AudioBridge.isMicOn(vrHk))
                refs.micTile.iconActive = vrMicActive
                refs.micTile.invalidate()

                val vrHidden = FullSpaceSessionController.isVrVisualHiddenForControlCenter()
                val lum = MonitorControlPrefs.getPcvrLuminance(act).coerceIn(0.05f, 1.0f)
                val lumPct = (((lum * 100f).roundToInt() / 5) * 5).coerceIn(5, 100)
                refs.visTile.activeState = !vrHidden
                refs.visTile.microLabel = if (vrHidden || lumPct >= 95) "" else "${lumPct}%"

                refs.kbModeTile.activeState = vrTextMode
                refs.kbModeTile.microLabel = if (vrTextMode) {
                    if (isJa) "文字" else "Type"
                } else {
                    if (isJa) "操作" else "Move"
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
                    setPadding(act.dpPx(14), act.dpPx(14), act.dpPx(14), act.dpPx(12))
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
                val dot = makeDot(act, act.dpPx(9)).also {
                    applyDotColor(it, HostColorStore.colorIntForHost(act, host.hostKey))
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
                topRow.addView(dot)
                topRow.addView(name)

                val roleLabel = TextView(act).apply {
                    text = "2D"
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    textSize = 11f
                    isSingleLine = true
                    ellipsize = TextUtils.TruncateAt.END
                    layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(16)).apply {
                        topMargin = act.dpPx(3)
                    }
                }

                // 2x2 icon tile grid (68x60dp, 12dp gap)
                val gridRow1 = LinearLayout(act).apply {
                    orientation = HORIZONTAL
                    layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                        topMargin = act.dpPx(14)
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
                    contentDescription = if (isJa) "表示 / 非表示" else "Show / Hide"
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

                val readout = TextView(act).apply {
                    textSize = 11f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    gravity = Gravity.CENTER
                    isSingleLine = true
                    layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                        topMargin = act.dpPx(14)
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
                    settingKey = { "cc_mouse_${host.hostKey}" },
                    labelProvider = { AppI18n.s(act).pcKbMouseSpeedTitle },
                    minProvider = { 25 },
                    maxProvider = { 300 },
                    stepProvider = { 5 },
                    refProvider = { 100 },
                    getCurrentValue = { PcKeyboardBridge.getMouseSpeedPct(act) },
                    onApplyValue = { _, nextPct, persist ->
                        val curW = PcKeyboardBridge.getWheelSpeedPct(act)
                        PcKeyboardBridge.setSensitivityPrefs(act, nextPct, curW, persist = persist)
                    },
                )

                gridRow1.addView(spkTile)
                gridRow1.addView(micTile)
                gridRow2.addView(visTile)
                gridRow2.addView(kbTile)

                strip.addView(topRow)
                strip.addView(roleLabel)
                strip.addView(gridRow1)
                strip.addView(gridRow2)
                strip.addView(readout)
                stripsRow.addView(strip)
                hostStripRefs[host.hostKey] = HostStripRefs(strip, dot, name, roleLabel, spkTile, micTile, visTile, kbTile, readout)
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
                setPadding(act.dpPx(14), act.dpPx(14), act.dpPx(14), act.dpPx(12))
                layoutParams = LayoutParams(act.dpPx(STRIP_W_DP), act.dpPx(STRIP_H_DP))
            }
            styleStripCard(vrStrip, null, false)

            val topRow = LinearLayout(act).apply {
                orientation = HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, act.dpPx(20))
            }
            val vrDot = makeDot(act, act.dpPx(9)).also {
                applyDotColor(it, Color.parseColor(COLOR_VR_CYAN))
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
            topRow.addView(vrDot)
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
                    topMargin = act.dpPx(14)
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
                layoutParams = tileLayoutParams(addStartMargin = false)
                setOnClickListener {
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
                contentDescription = if (isJa) "VR 表示 / 非表示" else "VR Show / Hide"
                layoutParams = tileLayoutParams(addStartMargin = true)
                setOnClickListener {
                    val curHidden = FullSpaceSessionController.isVrVisualHiddenForControlCenter()
                    val restoredFull = FullSpaceSessionController.setVrVisualHiddenFromControlCenter(
                        hidden = !curHidden,
                        zeroedBySlider = false,
                        restoreLuminanceIfZeroed = true,
                    )
                    if (restoredFull) scheduleVrLumSync(1.0f)
                    refresh()
                }
            }
            val vrKbModeTile = ControlIconTileView(act, ControlIconTileView.GlyphKind.VR_KB_MODE).apply {
                contentDescription = if (isJa) "VR キーボードモード" else "VR Keyboard Mode"
                layoutParams = tileLayoutParams(addStartMargin = false)
                setOnClickListener {
                    FullSpaceSessionController.toggleVrTextModeFromInput()
                    mainHandler.post { refresh() }
                }
            }
            val vrExitTile = ControlIconTileView(act, ControlIconTileView.GlyphKind.EXIT_VR).apply {
                contentDescription = if (isJa) "VR 終了" else "Exit VR"
                layoutParams = tileLayoutParams(addStartMargin = true)
                setOnClickListener {
                    FullSpaceSessionController.stopPcvrSession()
                    mainHandler.post { refresh() }
                }
            }
            val vrReadout = TextView(act).apply {
                textSize = 11f
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                gravity = Gravity.CENTER
                isSingleLine = true
                layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                    topMargin = act.dpPx(14)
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
                getCurrentValue = {
                    val hk = FullSpaceSessionController.getVrHostEndpointForControlCenter()?.hostKey.orEmpty()
                    val activeNow = !MonitorControlPrefs.isPcvrMicMuted(act) &&
                        (hk.isEmpty() || AudioBridge.isMicOn(hk))
                    if (!activeNow) 0
                    else if (hk.isNotEmpty()) AudioBridge.getMicGainPercent(hk) else 100
                },
                onApplyValue = { _, nextPct, persist ->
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
                formatValue = { v -> if (v <= 0) (if (isJa) "非表示" else "Hidden") else "${v}%" },
                getCurrentValue = {
                    if (FullSpaceSessionController.isVrVisualHiddenForControlCenter()) 0
                    else (MonitorControlPrefs.getPcvrLuminance(act) * 100f).roundToInt().coerceIn(5, 100)
                },
                onApplyValue = { _, nextPct, _ ->
                    val clamped = nextPct.coerceIn(0, 100)
                    if (clamped == 0) {
                        FullSpaceSessionController.setVrVisualHiddenFromControlCenter(
                            hidden = true,
                            zeroedBySlider = true,
                        )
                        vrVisTile.activeState = false
                        vrVisTile.microLabel = ""
                    } else {
                        val lum = clamped / 100f
                        MonitorControlPrefs.setPcvrLuminance(act, lum)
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
                        vrVisTile.activeState = true
                        vrVisTile.microLabel = if (clamped >= 95) "" else "${clamped}%"
                    }
                    refreshVrReadout(isJa)
                },
            )

            gridRow1.addView(vrMicTile)
            gridRow1.addView(vrVisTile)
            gridRow2.addView(vrKbModeTile)
            gridRow2.addView(vrExitTile)

            vrStrip.addView(topRow)
            vrStrip.addView(subLabel)
            vrStrip.addView(gridRow1)
            vrStrip.addView(gridRow2)
            vrStrip.addView(vrReadout)
            stripsRow.addView(vrStrip)
            vrStripRefs = VrStripRefs(vrStrip, subLabel, vrMicTile, vrVisTile, vrKbModeTile, vrExitTile, vrReadout)
        }
    }

    private fun refreshReadout(host: ControlCenterHostItem) {
        val refs = hostStripRefs[host.hostKey] ?: return
        val isJa = AppI18n.resolvedCode(act).startsWith("ja")
        val spkOn = AudioBridge.isSpeakerOn(host.hostKey)
        val volPct = AudioBridge.getVolumePercent(host.hostKey).coerceIn(0, 200)
        val hostHidden = FullSpaceSessionController.isHostHidden(host.hostKey)
        val opa = FullSpaceSessionController.getHostOpacity(host.hostKey, act).coerceIn(0.05f, 1.0f)
        val opaPct = (((opa * 100f).roundToInt() / 5) * 5).coerceIn(5, 100)
        val spkReadout = if (spkOn && volPct > 0) "$volPct%" else if (isJa) "消音" else "Mute"
        val visReadout = if (hostHidden) (if (isJa) "非表示" else "Hidden") else "${opaPct}%"
        refs.readout.text = "$spkReadout  •  $visReadout"
    }

    private fun refreshVrReadout(isJa: Boolean) {
        val refs = vrStripRefs ?: return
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

    private fun resolveKbSource(isJa: Boolean): Pair<Int, String> {
        if (PcKeyboardBridge.isRunning && !PcKeyboardBridge.clipboardOnly) {
            val id = PcKeyboardBridge.currentHostId
            val name = PcKeyboardBridge.currentHostName.ifBlank { "PC" }
            val color = if (id.isNotEmpty()) HostColorStore.colorIntForHost(act, id) else Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
            return color to name
        }
        if (BtKeyboardGrabBridge.isGrabbingActive) {
            return Color.parseColor(COLOR_XR_DIRECT_EMERALD) to if (isJa) "XR直接 (BT/USB)" else "XR Direct (BT/USB)"
        }
        if (BtKeyboardGrabBridge.hasExternalBluetoothKeyboard()) {
            return Color.parseColor(COLOR_XR_DIRECT_EMERALD) to if (isJa) "XR直接 (BT)" else "XR Direct (BT)"
        }
        return Color.parseColor(MonochromeTokens.TEXT_SECONDARY) to if (isJa) "手 / ソフトKB" else "Hand / Soft KB"
    }

    private fun resolveKbTarget(
        isJa: Boolean,
        vrActive: Boolean,
        vrFocused: Boolean,
        vrTextMode: Boolean,
    ): Triple<Int, String, String> {
        if (vrActive && vrFocused) {
            return if (vrTextMode) {
                Triple(Color.parseColor(COLOR_VR_TYPE_AMBER), if (isJa) "VR (文字)" else "VR (Type)", "")
            } else {
                Triple(Color.parseColor(COLOR_VR_CYAN), if (isJa) "VR (操作)" else "VR (Move)", "")
            }
        }
        val focused2d = StreamWindowRegistry.currentFocusedHostPair()
            ?: FullSpaceSessionController.resolveFocused2dTargetForControlCenter()
        if (focused2d != null) {
            val (hostKey, hostName) = focused2d
            val color = HostColorStore.colorIntForHost(act, hostKey)
            return Triple(color, hostName, hostKey)
        }
        return Triple(Color.parseColor(MonochromeTokens.TEXT_SECONDARY), "Android XR", "")
    }

    private fun makeDot(context: Context, sizePx: Int): View = View(context).apply {
        background = GradientDrawable().apply {
            shape = GradientDrawable.OVAL
            setColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
        }
        layoutParams = LayoutParams(sizePx, sizePx)
    }

    private fun applyDotColor(dot: View?, color: Int) {
        (dot?.background as? GradientDrawable)?.setColor(color)
    }

    private class ControlIconTileView(
        context: Context,
        private val kind: GlyphKind,
    ) : View(context) {
        enum class GlyphKind { VISIBILITY, KEYBOARD, VR_KB_MODE, EXIT_VR }

        var activeState: Boolean = false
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

            val fgColor: Int
            if (kind == GlyphKind.EXIT_VR) {
                bgPaint.color = Color.parseColor(if (hovered) "#331D20" else MonochromeTokens.SURFACE_CONTAINER_HIGH)
                borderPaint.color = Color.parseColor(if (hovered) "#6E3338" else MonochromeTokens.BORDER_SUBTLE)
                borderPaint.strokeWidth = context.dpPx(1).toFloat()
                fgColor = Color.parseColor(MonochromeTokens.TEXT_DESTRUCTIVE)
            } else if (activeState) {
                bgPaint.color = Color.parseColor(if (hovered) "#F2F4F8" else MonochromeTokens.ACCENT_LIGHT)
                borderPaint.strokeWidth = 0f
                fgColor = Color.parseColor(MonochromeTokens.ON_ACCENT_DARK)
            } else {
                bgPaint.color = Color.parseColor(if (hovered) "#2F323A" else MonochromeTokens.SURFACE_CONTAINER_HIGH)
                borderPaint.color = Color.parseColor(if (hovered) "#525763" else MonochromeTokens.BORDER_SUBTLE)
                borderPaint.strokeWidth = context.dpPx(1).toFloat()
                fgColor = Color.parseColor(
                    if (dimmedDisabled) MonochromeTokens.TEXT_DISABLED
                    else if (hovered) MonochromeTokens.TEXT_PRIMARY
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
                GlyphKind.VISIBILITY -> drawVisibilityGlyph(canvas, cx, cy, box, fgColor, visible = activeState)
                GlyphKind.KEYBOARD -> drawKeyboardGlyph(canvas, cx, cy, box, fgColor)
                GlyphKind.VR_KB_MODE -> drawVrKbModeGlyph(canvas, cx, cy, box, fgColor, textMode = activeState)
                GlyphKind.EXIT_VR -> drawExitDoorGlyph(canvas, cx, cy, box, fgColor)
            }

            if (hasLabel) {
                labelPaint.color = fgColor
                labelPaint.textSize = TypedValue.applyDimension(
                    TypedValue.COMPLEX_UNIT_SP, 9.5f, context.resources.displayMetrics
                )
                canvas.drawText(microLabel, cx, h - context.dpPx(7).toFloat(), labelPaint)
            }
        }

        private fun drawVisibilityGlyph(
            canvas: Canvas,
            cx: Float,
            cy: Float,
            box: Float,
            color: Int,
            visible: Boolean,
        ) {
            val rx = box * 0.48f
            val ry = box * 0.30f
            val sw = (box * 0.095f).coerceAtLeast(1.8f)
            glyphPaint.color = color
            glyphPaint.strokeWidth = sw
            glyphPaint.style = Paint.Style.STROKE
            path.reset()
            path.moveTo(cx - rx, cy)
            path.quadTo(cx, cy - ry * 2f, cx + rx, cy)
            path.quadTo(cx, cy + ry * 2f, cx - rx, cy)
            path.close()
            canvas.drawPath(path, glyphPaint)

            glyphPaint.style = Paint.Style.FILL
            canvas.drawCircle(cx, cy, box * 0.145f, glyphPaint)

            if (!visible) {
                glyphPaint.style = Paint.Style.STROKE
                glyphPaint.strokeWidth = sw * 1.15f
                canvas.drawLine(cx - box * 0.42f, cy + box * 0.38f, cx + box * 0.42f, cy - box * 0.38f, glyphPaint)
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

        private fun drawExitDoorGlyph(canvas: Canvas, cx: Float, cy: Float, box: Float, color: Int) {
            val sw = (box * 0.105f).coerceAtLeast(1.8f)
            glyphPaint.color = color
            glyphPaint.style = Paint.Style.STROKE
            glyphPaint.strokeWidth = sw
            val l = cx - box * 0.34f
            val r = cx + box * 0.06f
            val t = cy - box * 0.34f
            val b = cy + box * 0.34f
            path.reset()
            path.moveTo(r, t)
            path.lineTo(l, t)
            path.lineTo(l, b)
            path.lineTo(r, b)
            canvas.drawPath(path, glyphPaint)
            val ay = cy
            val axStart = cx - box * 0.12f
            val axEnd = cx + box * 0.38f
            canvas.drawLine(axStart, ay, axEnd, ay, glyphPaint)
            canvas.drawLine(axEnd - box * 0.16f, ay - box * 0.16f, axEnd, ay, glyphPaint)
            canvas.drawLine(axEnd - box * 0.16f, ay + box * 0.16f, axEnd, ay, glyphPaint)
        }
    }

    private class HeaderAll2dIconView(context: Context) : View(context) {
        var isActiveState: Boolean = false
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }
        private var hovered: Boolean = false
        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
        private val iconPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
        }
        private val rect = RectF()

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

            val fgColor: Int
            if (isActiveState) {
                bgPaint.color = Color.parseColor(if (hovered) "#F2F4F8" else MonochromeTokens.ACCENT_LIGHT)
                borderPaint.strokeWidth = 0f
                fgColor = Color.parseColor(MonochromeTokens.ON_ACCENT_DARK)
            } else {
                bgPaint.color = Color.parseColor(if (hovered) "#2F323A" else MonochromeTokens.SURFACE_CONTAINER_HIGH)
                borderPaint.color = Color.parseColor(if (hovered) "#525763" else MonochromeTokens.BORDER_SUBTLE)
                borderPaint.strokeWidth = context.dpPx(1).toFloat()
                fgColor = Color.parseColor(if (hovered) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_SECONDARY)
            }
            canvas.drawRoundRect(rect, corner, corner, bgPaint)
            if (borderPaint.strokeWidth > 0f) {
                canvas.drawRoundRect(rect, corner, corner, borderPaint)
            }

            val cx = w * 0.5f
            val cy = h * 0.5f
            val s = minOf(w, h) * 0.46f
            iconPaint.color = fgColor
            iconPaint.strokeWidth = (s * 0.13f).coerceAtLeast(1.6f)
            val bw = s * 0.36f
            val bh = s * 0.25f
            rect.set(cx - bw + s * 0.10f, cy - bh - s * 0.10f, cx + bw + s * 0.10f, cy + bh - s * 0.10f)
            canvas.drawRoundRect(rect, s * 0.06f, s * 0.06f, iconPaint)
            rect.set(cx - bw - s * 0.08f, cy - bh + s * 0.08f, cx + bw - s * 0.08f, cy + bh + s * 0.08f)
            canvas.drawRoundRect(rect, s * 0.06f, s * 0.06f, iconPaint)
            if (!isActiveState) {
                canvas.drawLine(cx - s * 0.42f, cy + s * 0.40f, cx + s * 0.42f, cy - s * 0.40f, iconPaint)
            }
        }
    }

    private class MiniKeyboardGlyphView(context: Context) : View(context) {
        private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor(MonochromeTokens.TEXT_SECONDARY)
            style = Paint.Style.STROKE
            strokeCap = Paint.Cap.ROUND
        }
        private val dotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor(MonochromeTokens.TEXT_SECONDARY)
            style = Paint.Style.FILL
        }
        private val rect = RectF()

        override fun onDraw(canvas: Canvas) {
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 4f || h <= 4f) return
            strokePaint.strokeWidth = context.dpPx(1).toFloat().coerceAtLeast(1.2f)
            val padX = w * 0.08f
            val padY = h * 0.22f
            rect.set(padX, padY, w - padX, h - padY)
            canvas.drawRoundRect(rect, w * 0.12f, w * 0.12f, strokePaint)
            val dr = (w * 0.06f).coerceAtLeast(1.1f)
            canvas.drawCircle(w * 0.30f, h * 0.42f, dr, dotPaint)
            canvas.drawCircle(w * 0.50f, h * 0.42f, dr, dotPaint)
            canvas.drawCircle(w * 0.70f, h * 0.42f, dr, dotPaint)
            canvas.drawLine(w * 0.32f, h * 0.62f, w * 0.68f, h * 0.62f, strokePaint)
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
        private const val STRIP_W_DP = 176
        private const val STRIP_H_DP = 264
        private const val STRIP_GAP_DP = 14
        private const val VR_DIVIDER_MARGIN_DP = 12
        private const val TILE_W_DP = 68
        private const val TILE_H_DP = 60
        private const val TILE_GAP_DP = 12
        private const val BOTTOM_HUD_SPACE_DP = 68

        private const val REFRESH_INTERVAL_MS = 500L
        private const val VR_LUM_DEBOUNCE_MS = 120L

        private const val COLOR_VR_CYAN = "#38BDF8"
        private const val COLOR_VR_TYPE_AMBER = "#F59E0B"
        private const val COLOR_XR_DIRECT_EMERALD = "#34D399"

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
