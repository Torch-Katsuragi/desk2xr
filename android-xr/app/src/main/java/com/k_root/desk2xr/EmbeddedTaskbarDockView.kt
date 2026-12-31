package com.k_root.desk2xr

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Matrix
import android.graphics.Outline
import android.graphics.Paint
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
import android.view.ViewOutlineProvider
import android.widget.Button
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.TextView
import androidx.appcompat.app.AppCompatActivity
import java.util.concurrent.Executors
import kotlin.math.roundToInt

/**
 * Minimal 1-row hybrid Windows Taskbar dock inside LauncherActivity's Apps tab (58dp tall):
 * - Left: crisp native Start and Search tiles (44dp white-bordered dark cards with hover tooltips).
 * - Right: strictly clipped TextureView showing ONLY TrayNotifyWnd (mode=systray, zero white
 *   taskbar bleed from adjacent pixels).
 * - Flyouts (Start Menu, Search, Quick Settings, Calendar, Hidden Icons, Jump Lists) are NOT
 *   expanded inside this dock — they auto-open as their own standalone shell:flyout XR window
 *   and auto-close when dismissed on Windows.
 * Pinned and running taskbar app icons live unified inside AppWindowIconGridView.
 */
class EmbeddedTaskbarDockView(
    private val hostActivity: AppCompatActivity,
) : FrameLayout(hostActivity) {

    companion object {
        const val DOCK_BAR_HEIGHT_DP = 58
        private const val TILE_SIZE_DP = 44
        private const val TILE_ICON_DP = 28
        private const val RIGHT_END_PAD_DP = 10

        private val actionExecutor = Executors.newSingleThreadExecutor { r ->
            Thread(r, "Desk2XR-TaskbarAct").apply { isDaemon = true }
        }
    }

    var onRequestPopOut: (() -> Unit)? = null
    var onRequestDockBack: (() -> Unit)? = null
    var onFlyoutOpenStateChanged: ((Boolean, Int, Int) -> Unit)? = null
    var onSecureDesktopStateChanged: ((Boolean) -> Unit)? = null

    private var pendingFlyoutOpenEmit = false
    private val flyoutOpenFallbackRunnable = Runnable {
        if (pendingFlyoutOpenEmit && isFlyoutOpen) {
            pendingFlyoutOpenEmit = false
            val (fw, fh) = resolveFlyoutDimsOrDefault()
            onFlyoutOpenStateChanged?.invoke(true, fw, fh)
        }
    }

    private val mainHandler = Handler(Looper.getMainLooper())

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    private fun dpF(v: Float): Float = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v, resources.displayMetrics
    )

    private val backdropView = View(hostActivity).apply {
        setBackgroundColor(Color.parseColor("#D9080A0E"))
        visibility = View.GONE
        isClickable = true
        isFocusable = false
        setOnClickListener {
            session?.sendEscapeTap()
        }
    }

    private val dockBackgroundView = View(hostActivity).apply {
        setBackgroundColor(Color.parseColor("#101217"))
        isClickable = true
        isFocusable = false
    }

    private val dockTopDivider = View(hostActivity).apply {
        setBackgroundColor(Color.parseColor("#2E3440"))
        isClickable = false
        isFocusable = false
    }

    private val navRowContainer = LinearLayout(hostActivity).apply {
        orientation = LinearLayout.HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL
        setPadding(dp(10), 0, dp(RIGHT_END_PAD_DP), 0)
        clipChildren = false
        clipToPadding = false
        visibility = View.GONE
    }

    private val navItemsScroll = HorizontalScrollView(hostActivity).apply {
        isHorizontalScrollBarEnabled = false
        clipChildren = false
        clipToPadding = false
        layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f)
    }

    private val navItemsRow = LinearLayout(hostActivity).apply {
        orientation = LinearLayout.HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL
        clipChildren = false
        clipToPadding = false
    }

    private val videoSlot = FrameLayout(hostActivity).apply {
        setBackgroundColor(Color.TRANSPARENT)
        clipChildren = true
        clipToPadding = true
    }

    private val roundedTrayOutline = object : ViewOutlineProvider() {
        override fun getOutline(view: View, outline: Outline) {
            outline.setRoundRect(0, 0, view.width, view.height, dpF(6f))
        }
    }

    private val popOutBtn = TextView(hostActivity).apply {
        text = "↗"
        textSize = 16f
        typeface = Typeface.DEFAULT_BOLD
        gravity = Gravity.CENTER
        setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
        background = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = dp(8).toFloat()
            setColor(Color.parseColor("#1E222B"))
            setStroke(dp(1), Color.parseColor("#384152"))
        }
        isClickable = true
        isFocusable = false
        setOnClickListener { onRequestPopOut?.invoke() }
    }

    private val closeMenuBtn = TextView(hostActivity).apply {
        visibility = View.GONE
        textSize = 12.5f
        typeface = Typeface.DEFAULT_BOLD
        gravity = Gravity.CENTER
        setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
        setPadding(dp(12), dp(6), dp(12), dp(6))
        background = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = dp(16).toFloat()
            setColor(Color.parseColor("#E61A1E28"))
            setStroke(dp(1), Color.parseColor("#475569"))
        }
        isClickable = true
        isFocusable = false
        setOnClickListener {
            session?.sendEscapeTap()
        }
    }

    private val poppedOutBar = LinearLayout(hostActivity).apply {
        orientation = LinearLayout.HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL
        setPadding(dp(14), 0, dp(10), 0)
        setBackgroundColor(Color.parseColor("#101217"))
        visibility = View.GONE
        isClickable = true
        isFocusable = false
    }

    private val poppedOutLabel = TextView(hostActivity).apply {
        textSize = 12.5f
        setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
        layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
    }

    private val dockHereBtn = Button(hostActivity).apply {
        textSize = 12f
        isAllCaps = false
        setTextColor(Color.parseColor(MonochromeTokens.ON_ACCENT_DARK))
        setPadding(dp(12), dp(4), dp(12), dp(4))
        minimumHeight = dp(32)
        minHeight = dp(32)
        background = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = dp(8).toFloat()
            setColor(Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
        }
        setOnClickListener { onRequestDockBack?.invoke() }
    }

    private val hoverTooltipView = TextView(hostActivity).apply {
        visibility = View.GONE
        isClickable = false
        isFocusable = false
        textSize = 12f
        setTypeface(null, Typeface.BOLD)
        setTextColor(Color.parseColor("#F8FAFC"))
        maxLines = 1
        isSingleLine = true
        maxWidth = dp(220)
        ellipsize = TextUtils.TruncateAt.END
        setPadding(dp(10), dp(5), dp(10), dp(5))
        elevation = dp(10).toFloat()
        background = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = dp(8).toFloat()
            setColor(Color.parseColor("#F2161922"))
            setStroke(dp(1), Color.parseColor("#94A3B8"))
        }
    }

    private var session: StreamPanelSession? = null

    fun activeShellSession(): StreamPanelSession? = session?.takeIf { !it.isDisposed }
    private var activeConnKey: String = ""
    private var taskbarInfo: ShellTaskbarInfo? = null
    private var liveViewport: StreamPanelSession.ShellViewportUpdate? = null
    private var isFlyoutOpen: Boolean = false
    private var isPoppedOutState: Boolean = false
    private var hasHybridNavRow: Boolean = false
    private var decodedW: Int = 0
    private var decodedH: Int = 0
    private var lastNavSig: String = ""

    private var curHostKey: String = ""
    private var curIp: String = ""
    private var curPort: Int = Desk2XRProtocol.DEFAULT_TCP_PORT
    private var curToken: String = ""
    private var curOpenWinIds: Set<String> = emptySet()
    private var curAccentColor: Int = Color.parseColor(MonochromeTokens.ACCENT_LIGHT)

    // Cached transform mapping for inverse hit-testing
    private var mapSx0 = 0f
    private var mapSy0 = 0f
    private var mapSx1 = 1f
    private var mapSy1 = 1f
    private var mapDx0 = 0f
    private var mapDy0 = 0f
    private var mapDx1 = 1f
    private var mapDy1 = 1f
    private var mapMonW = 1f
    private var mapMonH = 1f
    private var mapValid = false

    private val hideTooltipRunnable = Runnable {
        hoverTooltipView.visibility = View.GONE
    }

    init {
        clipChildren = false
        clipToPadding = false

        addView(backdropView, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT))
        addView(
            dockBackgroundView,
            LayoutParams(LayoutParams.MATCH_PARENT, dp(DOCK_BAR_HEIGHT_DP), Gravity.BOTTOM)
        )
        navItemsScroll.addView(
            navItemsRow,
            LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.MATCH_PARENT)
        )
        navRowContainer.addView(navItemsScroll)
        addView(
            navRowContainer,
            LayoutParams(LayoutParams.MATCH_PARENT, dp(DOCK_BAR_HEIGHT_DP), Gravity.BOTTOM)
        )
        addView(
            videoSlot,
            LayoutParams(LayoutParams.MATCH_PARENT, dp(DOCK_BAR_HEIGHT_DP), Gravity.BOTTOM).apply {
                rightMargin = dp(RIGHT_END_PAD_DP)
            }
        )
        addView(
            popOutBtn,
            LayoutParams(dp(36), dp(36), Gravity.BOTTOM or Gravity.END).apply {
                rightMargin = dp(6)
                bottomMargin = (dp(DOCK_BAR_HEIGHT_DP) - dp(36)) / 2
            }
        )
        popOutBtn.visibility = View.GONE
        addView(
            closeMenuBtn,
            LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.END).apply {
                topMargin = dp(10)
                rightMargin = dp(12)
            }
        )
        poppedOutBar.addView(poppedOutLabel)
        poppedOutBar.addView(dockHereBtn)
        addView(
            poppedOutBar,
            LayoutParams(LayoutParams.MATCH_PARENT, dp(DOCK_BAR_HEIGHT_DP), Gravity.BOTTOM)
        )
        addView(
            dockTopDivider,
            LayoutParams(LayoutParams.MATCH_PARENT, dp(1), Gravity.BOTTOM).apply {
                bottomMargin = dp(DOCK_BAR_HEIGHT_DP) - dp(1)
            }
        )
        addView(
            hoverTooltipView,
            LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT, Gravity.BOTTOM or Gravity.START)
        )

        videoSlot.addOnLayoutChangeListener { _, _, _, _, _, _, _, _, _ ->
            applyVideoMatrixTransform()
        }
        navItemsScroll.viewTreeObserver.addOnScrollChangedListener {
            hideTooltipImmediate()
        }
        refreshLocalizedLabels()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (w != oldw && visibility == View.VISIBLE && !isPoppedOutState) {
            applyExpandedLayout(isFlyoutOpen)
            post { applyVideoMatrixTransform() }
        }
    }

    fun collapsedDockInsetPx(): Int {
        if (visibility != View.VISIBLE) return 0
        return dp(DOCK_BAR_HEIGHT_DP)
    }

    fun refreshLocalizedLabels() {
        val s = AppI18n.s(hostActivity)
        popOutBtn.contentDescription = s.shellTaskbarPopOutDesc
        poppedOutLabel.text = s.shellTaskbarPoppedOutLabel
        dockHereBtn.text = s.shellTaskbarDockHereBtn
        closeMenuBtn.text = "✕ ${s.shellTaskbarCloseMenuBtn}"
    }

    fun bindState(
        shouldShow: Boolean,
        isPoppedOut: Boolean,
        hostKey: String,
        hostId: String,
        hostName: String,
        ip: String,
        port: Int,
        token: String,
        isUsbWired: Boolean,
        codec: String,
        bitrateMbps: Int,
        info: ShellTaskbarInfo?,
        openWindowIds: Set<String> = emptySet(),
        accentColor: Int = Color.parseColor(MonochromeTokens.ACCENT_LIGHT),
    ) {
        refreshLocalizedLabels()
        taskbarInfo = info
        isPoppedOutState = isPoppedOut
        curHostKey = hostKey
        curIp = ip
        curPort = port
        curToken = token
        curOpenWinIds = openWindowIds
        curAccentColor = accentColor
        val sysItems = info?.items?.filter { it.kind == "start" || it.kind == "search" }.orEmpty()
        hasHybridNavRow = sysItems.isNotEmpty()

        if (!shouldShow || info == null || !info.available || ip.isEmpty() || token.isEmpty()) {
            hideTooltipImmediate()
            stopSession()
            isFlyoutOpen = false
            visibility = View.GONE
            return
        }

        visibility = View.VISIBLE
        if (isPoppedOut) {
            hideTooltipImmediate()
            stopSession()
            isFlyoutOpen = false
            applyExpandedLayout(false)
            backdropView.visibility = View.GONE
            dockBackgroundView.visibility = View.GONE
            navRowContainer.visibility = View.GONE
            videoSlot.visibility = View.GONE
            popOutBtn.visibility = View.GONE
            closeMenuBtn.visibility = View.GONE
            poppedOutBar.visibility = View.VISIBLE
            dockTopDivider.visibility = View.VISIBLE
            return
        }

        poppedOutBar.visibility = View.GONE
        dockBackgroundView.visibility = View.VISIBLE
        videoSlot.visibility = View.VISIBLE
        dockTopDivider.visibility = View.VISIBLE

        if (hasHybridNavRow) {
            rebuildNavRowIfNeeded(hostKey, sysItems)
        } else {
            lastNavSig = ""
            navItemsRow.removeAllViews()
        }

        val wantConnKey = "$hostKey|$ip|$port|$token|$codec|$bitrateMbps"
        if (session == null || !session!!.isAlive || activeConnKey != wantConnKey) {
            startSession(
                connKey = wantConnKey,
                hostKey = hostKey,
                hostId = hostId,
                hostName = hostName,
                ip = ip,
                port = port,
                token = token,
                isUsbWired = isUsbWired,
                codec = codec,
                bitrateMbps = bitrateMbps,
                info = info,
            )
        }
        applyExpandedLayout(isFlyoutOpen)
        applyVideoMatrixTransform()
    }

    fun stopSession() {
        pendingFlyoutOpenEmit = false
        mainHandler.removeCallbacks(flyoutOpenFallbackRunnable)
        val cur = session
        session = null
        activeConnKey = ""
        liveViewport = null
        decodedW = 0
        decodedH = 0
        mapValid = false
        if (cur != null) {
            videoSlot.removeView(cur.rootView)
            cur.dispose()
        }
    }

    private fun startSession(
        connKey: String,
        hostKey: String,
        hostId: String,
        hostName: String,
        ip: String,
        port: Int,
        token: String,
        isUsbWired: Boolean,
        codec: String,
        bitrateMbps: Int,
        info: ShellTaskbarInfo,
    ) {
        stopSession()
        isFlyoutOpen = false
        val uri = StreamWindowRegistry.buildUri(hostKey, "shell", "taskbar")
        val params = StreamLaunchParams(
            launchSeq = 0L,
            uriStr = uri.toString(),
            ip = ip,
            hostId = hostId,
            hostName = hostName,
            port = port,
            token = token,
            type = "shell",
            id = "taskbar",
            label = AppI18n.s(hostActivity).shellTaskbarTitle,
            isPrimary = false,
            fps = 60,
            bitrate = bitrateMbps.coerceIn(10, 80) * 1_000_000,
            codec = codec,
            srcWidth = info.width,
            srcHeight = info.height,
            isUsbWired = isUsbWired,
            hostTopologyJson = null,
            showPlacementOverlay = false,
            overlayMonitorsJson = null,
            wasRestoredFromKill = false,
            isResizable = false,
        )
        val newSess = StreamPanelSession(
            hostActivity = hostActivity,
            isFullSpacePanel = false,
            params = params,
            ownerHomeActivity = null,
            isEmbeddedDockSession = true,
        )
        newSess.onShellFlyoutOpenChanged = { open ->
            if (session === newSess && !isPoppedOutState &&
                !(open && StreamWindowRegistry.isFlyoutAutoOpenSuppressed())
            ) {
                if (isFlyoutOpen != open) {
                    hideTooltipImmediate()
                    isFlyoutOpen = open
                    if (open) {
                        val (fw, fh) = resolveFlyoutDimsIfValid()
                        val emitDelayMs = AutoPopFilterPolicy.resolveFlyoutEmitDelayMs(
                            android.os.SystemClock.uptimeMillis(),
                            StreamWindowRegistry.lastShellFlyoutTriggerUptimeMs,
                        )
                        if (fw > 0 && fh > 0 && emitDelayMs == 0L) {
                            pendingFlyoutOpenEmit = false
                            mainHandler.removeCallbacks(flyoutOpenFallbackRunnable)
                            onFlyoutOpenStateChanged?.invoke(true, fw, fh)
                        } else {
                            pendingFlyoutOpenEmit = true
                            mainHandler.removeCallbacks(flyoutOpenFallbackRunnable)
                            mainHandler.postDelayed(
                                flyoutOpenFallbackRunnable,
                                if (emitDelayMs > 0L) emitDelayMs else 35L,
                            )
                        }
                    } else {
                        pendingFlyoutOpenEmit = false
                        mainHandler.removeCallbacks(flyoutOpenFallbackRunnable)
                        onFlyoutOpenStateChanged?.invoke(false, 0, 0)
                    }
                }
            }
        }
        newSess.onShellViewportChanged = { vp ->
            if (session === newSess) {
                liveViewport = vp
                val fw = vp.flyoutR - vp.flyoutL
                val fh = vp.flyoutB - vp.flyoutT
                val vpOpen = fw >= 80 && fh >= 80
                if (vpOpen && !isPoppedOutState && !StreamWindowRegistry.isFlyoutAutoOpenSuppressed()) {
                    val emitDelayMs = AutoPopFilterPolicy.resolveFlyoutEmitDelayMs(
                        android.os.SystemClock.uptimeMillis(),
                        StreamWindowRegistry.lastShellFlyoutTriggerUptimeMs,
                    )
                    if (!isFlyoutOpen) {
                        hideTooltipImmediate()
                        isFlyoutOpen = true
                        if (emitDelayMs == 0L) {
                            pendingFlyoutOpenEmit = false
                            mainHandler.removeCallbacks(flyoutOpenFallbackRunnable)
                            onFlyoutOpenStateChanged?.invoke(true, fw, fh)
                        } else {
                            pendingFlyoutOpenEmit = true
                            mainHandler.removeCallbacks(flyoutOpenFallbackRunnable)
                            mainHandler.postDelayed(flyoutOpenFallbackRunnable, emitDelayMs)
                        }
                    } else if (pendingFlyoutOpenEmit && emitDelayMs == 0L) {
                        pendingFlyoutOpenEmit = false
                        mainHandler.removeCallbacks(flyoutOpenFallbackRunnable)
                        onFlyoutOpenStateChanged?.invoke(true, fw, fh)
                    }
                } else if (!vpOpen && vp.flyoutR == 0 && vp.flyoutB == 0 && isFlyoutOpen) {
                    isFlyoutOpen = false
                    pendingFlyoutOpenEmit = false
                    mainHandler.removeCallbacks(flyoutOpenFallbackRunnable)
                    onFlyoutOpenStateChanged?.invoke(false, 0, 0)
                }
                if (!isPoppedOutState) {
                    applyExpandedLayout(false)
                }
                applyVideoMatrixTransform()
            }
        }
        newSess.onSecureDesktopActiveChanged = { active ->
            if (session === newSess) {
                onSecureDesktopStateChanged?.invoke(active)
            }
        }
        newSess.onDecodedSizeChanged = { w, h ->
            if (session === newSess) {
                decodedW = w
                decodedH = h
                applyVideoMatrixTransform()
            }
        }
        newSess.onStreamReconnected = {
            if (session === newSess) {
                liveViewport = null
                decodedW = 0
                decodedH = 0
                mapValid = false
                if (!isPoppedOutState) {
                    applyExpandedLayout(false)
                }
            }
        }
        newSess.customViewToNormMapper = { vx, vy, vw, vh ->
            mapViewPointToNormalized(vx, vy, vw, vh)
        }
        newSess.onCustomVoidTapWhileFlyoutOpen = {
            if (isFlyoutOpen) {
                newSess.sendEscapeTap()
            }
        }

        if (newSess.start()) {
            session = newSess
            activeConnKey = connKey
            videoSlot.addView(
                newSess.rootView,
                LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT)
            )
            newSess.videoTextureView()?.addOnLayoutChangeListener { _, l, t, r, b, ol, ot, or, ob ->
                if (session === newSess && (l != ol || t != ot || r != or || b != ob)) {
                    applyVideoMatrixTransform()
                }
            }
            applyExpandedLayout(false)
            post { applyVideoMatrixTransform() }
        }
    }

    private fun resolveSystrayRect(): FloatArray? {
        val info = taskbarInfo ?: return null
        val vp = liveViewport
        val sl = (vp?.systrayL ?: info.systrayLeft).toFloat()
        val st = (vp?.systrayT ?: info.systrayTop).toFloat()
        val sr = (vp?.systrayR ?: info.systrayRight).toFloat()
        val sb = (vp?.systrayB ?: info.systrayBottom).toFloat()
        return if ((sr - sl) >= 60f && (sb - st) >= 16f) floatArrayOf(sl, st, sr, sb) else null
    }

    private fun resolveFlyoutDimsIfValid(): Pair<Int, Int> {
        val vp = liveViewport
        val info = taskbarInfo
        val fl = vp?.flyoutL ?: info?.flyoutLeft ?: 0
        val ft = vp?.flyoutT ?: info?.flyoutTop ?: 0
        val fr = vp?.flyoutR ?: info?.flyoutRight ?: 0
        val fb = vp?.flyoutB ?: info?.flyoutBottom ?: 0
        val fw = fr - fl
        val fh = fb - ft
        return if (fw >= 80 && fh >= 80) fw to fh else (0 to 0)
    }

    private fun resolveFlyoutDimsOrDefault(): Pair<Int, Int> {
        val (fw, fh) = resolveFlyoutDimsIfValid()
        return if (fw > 0 && fh > 0) fw to fh else (680 to 760)
    }

    private fun applyExpandedLayout(@Suppress("UNUSED_PARAMETER") ignoredExpanded: Boolean) {
        val dockPx = dp(DOCK_BAR_HEIGHT_DP)

        val selfLp = layoutParams as? LayoutParams
        if (selfLp != null && (selfLp.height != dockPx || selfLp.gravity != Gravity.BOTTOM)) {
            selfLp.height = dockPx
            selfLp.gravity = Gravity.BOTTOM
            layoutParams = selfLp
        }

        val bgLp = dockBackgroundView.layoutParams as LayoutParams
        if (bgLp.height != dockPx || bgLp.gravity != Gravity.BOTTOM) {
            bgLp.height = dockPx
            bgLp.gravity = Gravity.BOTTOM
            dockBackgroundView.layoutParams = bgLp
        }
        val divLp = dockTopDivider.layoutParams as LayoutParams
        val wantDivBottom = dockPx - dp(1)
        if (divLp.bottomMargin != wantDivBottom) {
            divLp.bottomMargin = wantDivBottom
            dockTopDivider.layoutParams = divLp
        }

        val showNav = !isPoppedOutState && hasHybridNavRow
        navRowContainer.visibility = if (showNav) View.VISIBLE else View.GONE
        dockBackgroundView.visibility = if (!isPoppedOutState) View.VISIBLE else View.GONE

        val navLp = navRowContainer.layoutParams as LayoutParams
        if (navLp.height != dockPx || navLp.gravity != Gravity.BOTTOM) {
            navLp.height = dockPx
            navLp.gravity = Gravity.BOTTOM
            navRowContainer.layoutParams = navLp
        }

        val slotLp = videoSlot.layoutParams as LayoutParams
        val sysRc = if (hasHybridNavRow) resolveSystrayRect() else null
        if (sysRc != null) {
            val aspect = ((sysRc[2] - sysRc[0]) / (sysRc[3] - sysRc[1])).coerceIn(2.0f, 16.0f)
            val barAvailW = if (width > 0) width else dp(760)
            val navCount = maxOf(1, navItemsRow.childCount)
            val leftNavReserve = if (showNav) dp(10 + (TILE_SIZE_DP + 6) * navCount + 6) else dp(10)
            val maxTrayW = (barAvailW - leftNavReserve - dp(RIGHT_END_PAD_DP)).coerceAtLeast(dp(72)).coerceAtMost(dp(520))
            var slotH = dp(44)
            var slotW = (slotH * aspect).roundToInt().coerceAtLeast(dp(72))
            if (slotW > maxTrayW) {
                slotW = maxTrayW
                slotH = (slotW / aspect).roundToInt().coerceIn(dp(20), dp(44))
            }
            val bMargin = (dockPx - slotH) / 2
            val wantRightPad = slotW + dp(RIGHT_END_PAD_DP + 6)
            if (navRowContainer.paddingTop != 0 || navRowContainer.paddingRight != wantRightPad) {
                navRowContainer.setPadding(dp(10), 0, wantRightPad, 0)
            }
            if (slotLp.width != slotW ||
                slotLp.height != slotH ||
                slotLp.rightMargin != dp(RIGHT_END_PAD_DP) ||
                slotLp.bottomMargin != bMargin ||
                slotLp.gravity != (Gravity.BOTTOM or Gravity.END)
            ) {
                slotLp.width = slotW
                slotLp.height = slotH
                slotLp.rightMargin = dp(RIGHT_END_PAD_DP)
                slotLp.bottomMargin = bMargin
                slotLp.gravity = Gravity.BOTTOM or Gravity.END
                videoSlot.layoutParams = slotLp
            }
            videoSlot.outlineProvider = roundedTrayOutline
            videoSlot.clipToOutline = true
            videoSlot.setBackgroundColor(Color.parseColor("#16181E"))
        } else {
            if (navRowContainer.paddingTop != 0 || navRowContainer.paddingRight != dp(RIGHT_END_PAD_DP)) {
                navRowContainer.setPadding(dp(10), 0, dp(RIGHT_END_PAD_DP), 0)
            }
            if (slotLp.width != LayoutParams.MATCH_PARENT ||
                slotLp.height != dockPx ||
                slotLp.rightMargin != dp(RIGHT_END_PAD_DP) ||
                slotLp.bottomMargin != 0 ||
                slotLp.gravity != Gravity.BOTTOM
            ) {
                slotLp.width = LayoutParams.MATCH_PARENT
                slotLp.height = dockPx
                slotLp.rightMargin = dp(RIGHT_END_PAD_DP)
                slotLp.bottomMargin = 0
                slotLp.gravity = Gravity.BOTTOM
                videoSlot.layoutParams = slotLp
            }
            videoSlot.clipToOutline = false
            videoSlot.outlineProvider = null
            videoSlot.setBackgroundColor(Color.TRANSPARENT)
        }

        backdropView.visibility = View.GONE
        closeMenuBtn.visibility = View.GONE
        popOutBtn.visibility = View.GONE
        dockTopDivider.visibility = View.VISIBLE
    }

    private fun applyVideoMatrixTransform() {
        val tv = session?.videoTextureView() ?: return
        val info = taskbarInfo ?: return
        val tvW = tv.width.toFloat().takeIf { it > 1f } ?: videoSlot.width.toFloat()
        val tvH = tv.height.toFloat().takeIf { it > 1f } ?: videoSlot.height.toFloat()
        if (tvW <= 1f || tvH <= 1f) return

        val vp = liveViewport
        val baseMonW = (vp?.monW?.takeIf { it > 0 } ?: info.width).coerceAtLeast(1).toFloat()
        val baseMonH = (vp?.monH?.takeIf { it > 0 } ?: info.height).coerceAtLeast(1).toFloat()
        val monW = (if (decodedW > 0) decodedW else baseMonW.toInt()).coerceAtLeast(1).toFloat()
        val monH = (if (decodedH > 0) decodedH else baseMonH.toInt()).coerceAtLeast(1).toFloat()
        val srcScaleX = monW / baseMonW
        val srcScaleY = monH / baseMonH
        if (kotlin.math.abs(srcScaleX - srcScaleY) / maxOf(srcScaleX, srcScaleY) > 0.08f) {
            // Wait until liveViewport and decoded frame dimensions come from the same crop generation.
            return
        }

        val sx0: Float
        val sy0: Float
        val sx1: Float
        val sy1: Float
        val dx0: Float
        val dy0: Float
        val dx1: Float
        val dy1: Float

        val sysRc = if (hasHybridNavRow) resolveSystrayRect() else null
        if (sysRc != null) {
            sx0 = (sysRc[0] * srcScaleX).coerceIn(0f, monW - 1f)
            sy0 = (sysRc[1] * srcScaleY).coerceIn(0f, monH - 1f)
            sx1 = (sysRc[2] * srcScaleX).coerceIn(sx0 + 1f, monW)
            sy1 = (sysRc[3] * srcScaleY).coerceIn(sy0 + 1f, monH)
            val cropW = (sx1 - sx0).coerceAtLeast(1f)
            val cropH = (sy1 - sy0).coerceAtLeast(1f)
            val scale = minOf(tvW / cropW, tvH / cropH)
            val drawW = cropW * scale
            val drawH = cropH * scale
            dx0 = (tvW - drawW) * 0.5f
            dx1 = dx0 + drawW
            dy0 = (tvH - drawH) * 0.5f
            dy1 = dy0 + drawH
        } else {
            sx0 = (info.trayLeft * srcScaleX).coerceIn(0f, monW - 1f)
            sy0 = (info.trayTop * srcScaleY).coerceIn(0f, monH - 1f)
            sx1 = (info.trayRight * srcScaleX).coerceIn(sx0 + 1f, monW)
            sy1 = (info.trayBottom * srcScaleY).coerceIn(sy0 + 1f, monH)
            val cropW = (sx1 - sx0).coerceAtLeast(1f)
            val cropH = (sy1 - sy0).coerceAtLeast(1f)
            val scale = minOf(tvW / cropW, tvH / cropH)
            val drawW = cropW * scale
            val drawH = cropH * scale
            dx0 = (tvW - drawW) * 0.5f
            dx1 = dx0 + drawW
            dy0 = (tvH - drawH) * 0.5f
            dy1 = dy0 + drawH
        }

        val cropW = (sx1 - sx0).coerceAtLeast(1f)
        val cropH = (sy1 - sy0).coerceAtLeast(1f)
        val drawW = (dx1 - dx0).coerceAtLeast(1f)
        val drawH = (dy1 - dy0).coerceAtLeast(1f)

        val scaleX = drawW / cropW
        val scaleY = drawH / cropH
        val matScaleX = scaleX * (monW / tvW)
        val matScaleY = scaleY * (monH / tvH)
        val tx = dx0 - sx0 * scaleX
        val ty = dy0 - sy0 * scaleY

        val m = Matrix()
        m.setScale(matScaleX, matScaleY)
        m.postTranslate(tx, ty)
        tv.setTransform(m)

        mapSx0 = sx0
        mapSy0 = sy0
        mapSx1 = sx1
        mapSy1 = sy1
        mapDx0 = dx0
        mapDy0 = dy0
        mapDx1 = dx1
        mapDy1 = dy1
        mapMonW = monW
        mapMonH = monH
        mapValid = true
    }

    private fun mapViewPointToNormalized(vx: Float, vy: Float, vw: Int, vh: Int): Pair<Float, Float>? {
        if (!mapValid || vw <= 0 || vh <= 0) return null
        val drawW = (mapDx1 - mapDx0).coerceAtLeast(1f)
        val drawH = (mapDy1 - mapDy0).coerceAtLeast(1f)
        if (vx < mapDx0 || vx > mapDx1) return null
        val u = ((vx - mapDx0) / drawW).coerceIn(0f, 1f)
        val v = ((vy - mapDy0) / drawH).coerceIn(0f, 1f)
        val sx = mapSx0 + u * (mapSx1 - mapSx0)
        val sy = mapSy0 + v * (mapSy1 - mapSy0)
        return (sx / mapMonW).coerceIn(0f, 1f) to (sy / mapMonH).coerceIn(0f, 1f)
    }

    private fun rebuildNavRowIfNeeded(
        hostKey: String,
        sysItems: List<ShellTaskbarItem>,
    ) {
        val sig = buildString {
            append(hostKey).append('|')
            for (it in sysItems) {
                append(it.kind).append(':').append(it.cx).append(',').append(it.cy).append(';')
            }
        }
        if (sig == lastNavSig && navItemsRow.childCount > 0) return
        lastNavSig = sig
        navItemsRow.removeAllViews()

        val s = AppI18n.s(hostActivity)
        for (item in sysItems) {
            val displayLabel = when (item.kind) {
                "start" -> s.shellStartBtnDesc
                "search" -> s.shellSearchBtnDesc
                else -> continue
            }
            navItemsRow.addView(buildNavTile(item, displayLabel))
        }
    }

    private fun buildNavTile(
        item: ShellTaskbarItem,
        displayLabel: String,
    ): View {
        val tilePx = dp(TILE_SIZE_DP)
        val iconPx = dp(TILE_ICON_DP)
        val borderWidthPx = dpF(1.25f).toInt().coerceAtLeast(1)

        val tile = FrameLayout(hostActivity).apply {
            contentDescription = displayLabel
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = dp(10).toFloat()
                setColor(Color.parseColor("#16181E"))
                setStroke(borderWidthPx, Color.parseColor("#E6ECF5"))
            }
            layoutParams = LinearLayout.LayoutParams(tilePx, tilePx).apply {
                rightMargin = dp(6)
            }
            isClickable = true
            isFocusable = false
        }

        when (item.kind) {
            "start" -> {
                tile.addView(
                    WindowsLogoIconView(hostActivity),
                    LayoutParams(iconPx, iconPx, Gravity.CENTER)
                )
            }
            "search" -> {
                tile.addView(
                    SearchGlyphIconView(hostActivity),
                    LayoutParams(iconPx, iconPx, Gravity.CENTER)
                )
            }
        }

        tile.setOnClickListener {
            hideTooltipImmediate()
            dispatchTaskbarAction(item, "left")
        }
        tile.setOnLongClickListener {
            hideTooltipImmediate()
            if (item.kind == "start") {
                dispatchTaskbarAction(item, "right")
                true
            } else {
                false
            }
        }
        tile.setOnTouchListener { _, ev ->
            if (ev.actionMasked == MotionEvent.ACTION_DOWN &&
                (ev.buttonState and MotionEvent.BUTTON_SECONDARY) != 0 &&
                item.kind == "start"
            ) {
                hideTooltipImmediate()
                dispatchTaskbarAction(item, "right")
                return@setOnTouchListener true
            }
            false
        }
        tile.setOnHoverListener { v, ev ->
            when (ev.actionMasked) {
                MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                    showTooltipForTile(v, displayLabel)
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    mainHandler.removeCallbacks(hideTooltipRunnable)
                    mainHandler.postDelayed(hideTooltipRunnable, 120L)
                }
            }
            false
        }
        return tile
    }

    private fun dispatchTaskbarAction(item: ShellTaskbarItem, button: String) {
        val ip = curIp
        val port = curPort
        val tok = curToken
        val hKey = curHostKey
        if (ip.isEmpty() || tok.isEmpty()) return
        StreamWindowRegistry.notifyShellUserLaunchInteraction(hKey)
        actionExecutor.execute {
            Desk2XRProtocol.triggerShellTaskbarAction(
                ip = ip,
                port = port,
                token = tok,
                kind = item.kind,
                appId = item.appId,
                cx = item.cx,
                cy = item.cy,
                button = button,
            )
        }
    }

    private fun showTooltipForTile(anchor: View, label: String) {
        if (label.isEmpty() || isFlyoutOpen) return
        mainHandler.removeCallbacks(hideTooltipRunnable)
        hoverTooltipView.text = label
        hoverTooltipView.measure(
            MeasureSpec.makeMeasureSpec(width.coerceAtLeast(100), MeasureSpec.AT_MOST),
            MeasureSpec.makeMeasureSpec(dp(40), MeasureSpec.AT_MOST),
        )
        val tipW = hoverTooltipView.measuredWidth
        val selfLoc = IntArray(2)
        val ancLoc = IntArray(2)
        getLocationOnScreen(selfLoc)
        anchor.getLocationOnScreen(ancLoc)
        val centerX = (ancLoc[0] - selfLoc[0]) + anchor.width / 2
        val targetLeft = (centerX - tipW / 2).coerceIn(dp(6), (width - tipW - dp(6)).coerceAtLeast(dp(6)))
        val lp = hoverTooltipView.layoutParams as LayoutParams
        lp.leftMargin = targetLeft
        lp.bottomMargin = dp(DOCK_BAR_HEIGHT_DP + 4)
        hoverTooltipView.layoutParams = lp
        hoverTooltipView.visibility = View.VISIBLE
        hoverTooltipView.bringToFront()
    }

    private fun hideTooltipImmediate() {
        mainHandler.removeCallbacks(hideTooltipRunnable)
        hoverTooltipView.visibility = View.GONE
    }

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        if (ev.actionMasked == MotionEvent.ACTION_DOWN) {
            StreamWindowRegistry.markShellFlyoutTriggerInteraction()
        }
        return super.dispatchTouchEvent(ev)
    }

    fun isTouchInsideView(rawX: Float, rawY: Float): Boolean {
        if (visibility != View.VISIBLE) return false
        val loc = IntArray(2)
        getLocationOnScreen(loc)
        return rawX >= loc[0] && rawX <= loc[0] + width &&
            rawY >= loc[1] && rawY <= loc[1] + height
    }

    private class WindowsLogoIconView(context: android.content.Context) : View(context) {
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#E6ECF5")
            style = Paint.Style.FILL
        }
        private val rect = RectF()
        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val s = minOf(width, height).toFloat()
            val pad = s * 0.14f
            val gap = s * 0.08f
            val cell = (s - pad * 2f - gap) * 0.5f
            val r = s * 0.07f
            for (row in 0..1) {
                for (col in 0..1) {
                    val l = pad + col * (cell + gap)
                    val t = pad + row * (cell + gap)
                    rect.set(l, t, l + cell, t + cell)
                    canvas.drawRoundRect(rect, r, r, paint)
                }
            }
        }
    }

    private class SearchGlyphIconView(context: android.content.Context) : View(context) {
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#E6ECF5")
            style = Paint.Style.STROKE
            strokeCap = Paint.Cap.ROUND
        }
        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val s = minOf(width, height).toFloat()
            paint.strokeWidth = (s * 0.11f).coerceAtLeast(2f)
            val cx = s * 0.43f
            val cy = s * 0.43f
            val r = s * 0.25f
            canvas.drawCircle(cx, cy, r, paint)
            val off = r * 0.72f
            canvas.drawLine(cx + off, cy + off, s * 0.84f, s * 0.84f, paint)
        }
    }
}
