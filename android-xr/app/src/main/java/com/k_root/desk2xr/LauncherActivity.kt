package com.k_root.desk2xr

import android.Manifest
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.content.pm.PackageManager
import android.database.ContentObserver
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.text.InputFilter
import android.text.InputType
import android.text.TextUtils
import android.util.Log
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.inputmethod.InputMethodManager
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import com.google.android.play.core.appupdate.AppUpdateInfo
import com.google.android.play.core.appupdate.AppUpdateManager
import com.google.android.play.core.appupdate.AppUpdateManagerFactory
import com.google.android.play.core.appupdate.AppUpdateOptions
import com.google.android.play.core.install.model.AppUpdateType
import com.google.android.play.core.install.model.UpdateAvailability
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

class LauncherActivity : AppCompatActivity() {

    companion object {
        private const val FEEDBACK_FORM_JA_URL =
            "https://docs.google.com/forms/d/e/1FAIpQLSeJwLOff_Mw5_TTG3bTZ2vJkb1cBo5um5NVtz4UeZhSwDbzmg/viewform"
        private const val FEEDBACK_JA_ENTRY_VERSION = "entry.79499372"
        private const val FEEDBACK_JA_ENTRY_DEVICE = "entry.521696023"

        private const val FEEDBACK_FORM_EN_URL =
            "https://docs.google.com/forms/d/e/1FAIpQLSfGSQEjYxlTLvzw17uX5Wx_HCnBXY7O8FDvBhTRwJTWnrAsNw/viewform"
        private const val FEEDBACK_EN_ENTRY_VERSION = "entry.279621763"
        private const val FEEDBACK_EN_ENTRY_DEVICE = "entry.1021052179"

        private const val GITHUB_ISSUES_URL = "https://github.com/Torch-Katsuragi/desk2xr/issues"

        private const val TAB_DECK_BG = "#1E2026"
        private const val TAB_DECK_BORDER = "#383C47"
        private const val TAB_ACTIVE_BORDER = "#4A505E"
        private const val TAB_INACTIVE_BG = "#15171C"
        private const val TAB_INACTIVE_BORDER = "#282B33"
    }

    private enum class TabTransportKind { NONE, USB, WIFI }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private lateinit var prefs: android.content.SharedPreferences

    private lateinit var hostTabsScroll: HorizontalScrollView
    private lateinit var hostTabsRow: LinearLayout
    private lateinit var appSettingsBtn: View
    private lateinit var statusText: TextView
    private lateinit var displayStageFrame: FrameLayout
    private lateinit var displayCanvas: DisplayCanvasView
    private lateinit var onboardingCard: LinearLayout
    private lateinit var appSettingsPage: SettingsTwoPaneView
    private lateinit var monitorSettingsOverlay: FrameLayout
    private lateinit var monitorPreviewImage: ImageView
    private lateinit var monitorSettingsCtrl: MonitorSettingsPageController
    private lateinit var appWindowsToggleBtn: Button
    private lateinit var appWindowsScroll: ScrollView
    private lateinit var sourcesContainer: LinearLayout
    private lateinit var btnAllMons: Button
    private lateinit var modeBtn: Button
    private lateinit var addVirtMonBtn: Button
    private lateinit var blackoutBtn: Button
    private lateinit var presetsBtn: Button
    private lateinit var spkBtn: AudioIconButtonView
    private lateinit var micBtn: AudioIconButtonView
    private lateinit var otherAudioHostLabel: TextView
    private lateinit var volumePctLabel: TextView
    private lateinit var volumeBarView: VolumeBarView
    private lateinit var pcKbDivider: View
    private lateinit var pcKbBtn: Button
    private lateinit var initialSetupOverlay: InitialSetupOverlayView
    private var devModeObserver: ContentObserver? = null
    private var wirelessPairWatcherCleanup: (() -> Unit)? = null
    private lateinit var hostUpdateBanner: LinearLayout
    private lateinit var hostUpdateBannerText: TextView
    private lateinit var hostUpdateActionBtn: Button
    private lateinit var hostSetupBanner: LinearLayout
    private lateinit var hostSetupBannerText: TextView
    private lateinit var hostSetupActionBtn: Button
    private var currentHostSetupAction: String = ""
    private val dismissedHostSetupIssues = HashSet<String>()
    private lateinit var appUpdateBanner: LinearLayout
    private lateinit var appUpdateBannerText: TextView
    private lateinit var appUpdateActionBtn: Button
    private var dismissedAppUpdateVer: String = ""
    private var dismissedPlayUpdateVersionCode: Int = -1
    private var appUpdateManager: AppUpdateManager? = null
    private var playAvailableUpdateInfo: AppUpdateInfo? = null
    @Volatile
    private var githubLatestReleaseVer: String = ""
    private var lastGithubReleaseCheckMs: Long = 0L

    private var selectedBitrateMbps = 50
    private var selectedFps = 60
    private var selectedCodec = "hevc10"
    private var lastMonitors: List<MonitorItem> = emptyList()
    private var lastSources: SourcesResult? = null
    private var currentHost: DiscoveredHost? = null
    private var discoveredHosts: List<DiscoveredHost> = emptyList()
    private var lastConnectedIp: String = ""
    private var lastDisplayState: DisplayState? = null
    private var hostUpdateStatus: HostUpdateStatus = HostUpdateStatus()
    private var isHostUpdatePolling = false
    private val autoHostUpdateCheckMs = HashMap<String, Long>()
    private var isBusyTopology = false
    private var isAppWindowsExpanded = false
    private var isActivityVisible = false
    private var isAppSettingsOpen = false
    private var liveStreamTelemetryView: TextView? = null
    private val telemetryRefreshHandler = android.os.Handler(android.os.Looper.getMainLooper())
    private val telemetryRefreshRunnable: Runnable = object : Runnable {
        override fun run() {
            if (!isAppSettingsOpen || !isActivityVisible || isFinishing || isDestroyed) return
            liveStreamTelemetryView?.text =
                StreamWindowRegistry.activeStreamsTelemetrySummary() ?: AppI18n.s(this@LauncherActivity).activeStreamNoneMsg
            telemetryRefreshHandler.postDelayed(this, 1000L)
        }
    }
    private var savedAppSettingsCatId: String = "display"
    private var savedAppSettingsSubPageId: String? = null
    private var openStageMonitorId: String? = null
    private var isOnboardingShown = false
    private var isInitialSetupOpen = false
    private var savedInitialSetupPage = 0
    private var pendingImePickerOnResume = false
    private val quietSyncInFlight = java.util.concurrent.atomic.AtomicBoolean(false)
    private val onlineScanInFlight = java.util.concurrent.atomic.AtomicBoolean(false)
    private var lastSourcesSyncMs = 0L
    private val restoringHostKeys = HashSet<String>()
    private val autoKbAttemptedTransportIsUsb = HashMap<String, Boolean>()
    private val autoKbRestoringKeys = HashSet<String>()
    private var isCurrentHostConnected = false
    private var isInitialHostSearching = true
    private val tabOrderKeys = ArrayList<String>()
    private val activatedSessionHostKeys = LinkedHashSet<String>()
    private var isManuallyDisconnectedStandby = false

    private val registryListener: () -> Unit = {
        refreshToggleStates()
        updateHostTabsUi()
    }
    private val loadedHostVolumes = HashSet<String>()
    private val audioListener: () -> Unit = {
        updateAudioControlUi()
        updateHostTabsUi()
    }
    private val pcKbListener: () -> Unit = {
        updatePcKbControlUi()
        updateHostTabsUi()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences("desk2xr_prefs", MODE_PRIVATE)
        AppI18n.init(this)
        ClipboardSyncCoordinator.init(this)
        PcKeyboardBridge.init(this)
        PcKeyboardBridge.ensureRestoredIfInactive(this)
        val initVolPct = if (prefs.contains("audio_volume_pct")) {
            prefs.getInt("audio_volume_pct", 100)
        } else {
            val migrated = when (prefs.getInt("audio_boost_db", 6)) {
                12 -> 200
                0 -> 100
                else -> 135
            }
            prefs.edit().putInt("audio_volume_pct", migrated).apply()
            migrated
        }
        AudioBridge.setVolumePercent(initVolPct)
        AudioBridge.setMutePcPref(prefs.getBoolean("mute_pc_on", true))
        AudioBridge.setAutoNormalizePref(prefs.getBoolean("audio_auto_normalize_on", true))
        selectedBitrateMbps = prefs.getInt("selected_bitrate_mbps", 50)
        selectedCodec = prefs.getString("selected_codec", "hevc10") ?: "hevc10"
        StreamWindowRegistry.purgeZombieTasks(this)
        handleControlIntent(intent)
        buildUi()
        devModeObserver = XrDeveloperModeHelper.registerSettingsObserver(this) {
            if (!XrDeveloperModeHelper.isDeveloperOptionsEnabled(this)) {
                if (PcKeyboardBridge.isRunning) {
                    PcKeyboardBridge.stop(restoreKeyboard = true, context = this)
                } else {
                    PcKeyboardBridge.ensureRestoredIfInactive(this)
                }
            }
            updatePcKbControlUi()
            if (::initialSetupOverlay.isInitialized && initialSetupOverlay.visibility == View.VISIBLE) {
                initialSetupOverlay.refreshState(advanceIfPageCompleted = true)
            }
            if (isAppSettingsOpen) {
                rebuildAppSettingsPage(preserveNavigation = true)
            }
        }
        if (!prefs.getBoolean("initial_setup_v1_completed", false)) {
            openInitialSetupWizard(0)
        }
        StreamWindowRegistry.addListener(registryListener)
        StreamWindowRegistry.onSourceInvalidated = { invalidatedKey ->
            updateHostTabsUi()
            if (invalidatedKey.isEmpty() || invalidatedKey == currentHostKey()) {
                syncSourcesQuietly()
            }
        }
        MonitorSettingsCoordinator.onActiveMonitorChanged = { mid ->
            if (::displayCanvas.isInitialized) {
                displayCanvas.activeGearMonitorId = mid
            }
        }
        MonitorSettingsCoordinator.onRequestOpenDisplay = { m ->
            val ip = currentHost?.ip ?: lastConnectedIp
            if (ip.isNotEmpty()) {
                val lbl = "Monitor ${m.id}: ${m.name}"
                openStreamWindow(ip, "monitor", m.id, lbl, m.width, m.height)
                refreshToggleStates()
            }
        }
        MonitorSettingsCoordinator.onRequestDeleteVirtual = { mid ->
            deleteVirtualMonitor(mid)
        }
        MonitorSettingsCoordinator.onStatusMessage = { msg ->
            if (::statusText.isInitialized) {
                statusText.text = msg
            }
        }
        AudioBridge.addListener(audioListener)
        PcKeyboardBridge.addListener(pcKbListener)
        updateAudioControlUi()
        updatePcKbControlUi()
        refreshAppUpdateAvailability()
        if (::initialSetupOverlay.isInitialized && initialSetupOverlay.visibility == View.VISIBLE) {
            initialSetupOverlay.refreshState(advanceIfPageCompleted = false)
        }
        startHeartbeatLoop()
        startThumbnailLoop()
        autoDiscoverAndLoad()
        scope.launch {
            delay(1500)
            StreamWindowRegistry.purgeZombieTasks(this@LauncherActivity)
            refreshToggleStates()
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleControlIntent(intent)
    }

    private fun handleControlIntent(ctrlIntent: Intent?) {
        if (ctrlIntent?.getBooleanExtra("close_all_streams", false) == true) {
            StreamWindowRegistry.closeAll(this)
        }
        val uri = ctrlIntent?.data
        if (ctrlIntent?.action == Intent.ACTION_VIEW && uri != null &&
            uri.scheme.equals("desk2xr", ignoreCase = true) &&
            uri.host.equals("pair", ignoreCase = true)
        ) {
            Desk2XRProtocol.parsePairingQr(uri.toString())?.let { payload ->
                pairWithQrPayload(payload)
            }
        }
    }

    override fun onStart() {
        super.onStart()
        isActivityVisible = true
        StreamWindowRegistry.setLauncherStarted(true, this)
    }

    override fun onResume() {
        super.onResume()
        isActivityVisible = true
        PcKeyboardBridge.ensureRestoredIfInactive(this)
        StreamWindowRegistry.setLauncherStarted(true, this)
        ClipboardSyncCoordinator.ensureScreenshotObserverRegistered(this)
        maybePromptScreenshotSyncPermission()
        StreamWindowRegistry.purgeZombieTasks(this)
        refreshToggleStates()
        updateAudioControlUi()
        updatePcKbControlUi()
        refreshAppUpdateAvailability()
        if (::initialSetupOverlay.isInitialized && initialSetupOverlay.visibility == View.VISIBLE) {
            initialSetupOverlay.refreshState(advanceIfPageCompleted = false)
        }
        if (currentHost != null && !isManuallyDisconnectedStandby && System.currentTimeMillis() - lastSourcesSyncMs > 2500L) {
            syncSourcesQuietly()
        }
        refreshOnlineHostsQuietly(includeSubnetSweep = false)
        if (isAppSettingsOpen) {
            rebuildAppSettingsPage(preserveNavigation = true)
            telemetryRefreshHandler.removeCallbacks(telemetryRefreshRunnable)
            telemetryRefreshHandler.postDelayed(telemetryRefreshRunnable, 1000L)
        }
        if (pendingImePickerOnResume) {
            pendingImePickerOnResume = false
            if (PcKeyboardBridge.isImeEnabled(this)) {
                PcKeyboardBridge.saveCurrentImeIfExternal(this)
                startPcKbCapture(clipOnly = false)
                val switched = PcKeyboardBridge.trySelectImeSilently(this)
                if (!switched && !PcKeyboardBridge.isImeSelected(this)) {
                    Toast.makeText(this, AppI18n.s(this).pcKbSelectPickerToast, Toast.LENGTH_LONG).show()
                    displayStageFrame.postDelayed({
                        if (!PcKeyboardBridge.isImeSelected(this)) {
                            val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
                            imm?.showInputMethodPicker()
                        }
                    }, 200)
                }
            }
        }
    }

    override fun onPause() {
        super.onPause()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            StreamWindowRegistry.notifyNonStreamWindowFocused()
            ClipboardSyncCoordinator.checkLocalXrClipboardNow(this)
        }
    }

    override fun onStop() {
        super.onStop()
        isActivityVisible = false
        telemetryRefreshHandler.removeCallbacks(telemetryRefreshRunnable)
        StreamWindowRegistry.setLauncherStarted(false)
    }

    override fun onDestroy() {
        super.onDestroy()
        StreamWindowRegistry.setLauncherStarted(false)
        MonitorSettingsCoordinator.onActiveMonitorChanged = null
        MonitorSettingsCoordinator.onRequestOpenDisplay = null
        MonitorSettingsCoordinator.onRequestDeleteVirtual = null
        MonitorSettingsCoordinator.onStatusMessage = null
        StreamWindowRegistry.onSourceInvalidated = null
        StreamWindowRegistry.removeListener(registryListener)
        AudioBridge.removeListener(audioListener)
        PcKeyboardBridge.removeListener(pcKbListener)
        XrDeveloperModeHelper.unregisterSettingsObserver(this, devModeObserver)
        devModeObserver = null
        wirelessPairWatcherCleanup?.invoke()
        wirelessPairWatcherCleanup = null
        scope.cancel()
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    private fun buildUi() {
        val s = AppI18n.s(this)
        val outerFrame = FrameLayout(this).apply {
            setBackgroundColor(Color.parseColor(MonochromeTokens.BG_PAGE_OPAQUE))
        }
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor(MonochromeTokens.BG_PAGE_OPAQUE))
            setPadding(dp(20), dp(14), dp(20), dp(14))
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
        }

        // Header
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val title = TextView(this).apply {
            text = "Desk2XR"
            textSize = 22f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
        }
        val subtitle = TextView(this).apply {
            text = s.appSubtitle
            textSize = 12.5f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
        }
        val headerSpacer = View(this).apply {
            layoutParams = LinearLayout.LayoutParams(0, 1, 1f)
        }
        appSettingsBtn = object : View(this) {
            private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(MonochromeTokens.SURFACE_CARD_OPAQUE)
                style = Paint.Style.FILL
            }
            private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(MonochromeTokens.BORDER_SUBTLE)
                style = Paint.Style.STROKE
                strokeWidth = dp(1).toFloat()
            }
            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                val cx = width * 0.5f
                val cy = height * 0.5f
                val rad = minOf(width, height) * 0.46f
                canvas.drawCircle(cx, cy, rad, fillPaint)
                canvas.drawCircle(cx, cy, rad, strokePaint)
                val iconR = (minOf(width, height) * 0.25f).coerceAtLeast(dp(6).toFloat())
                GearIconDrawer.draw(canvas, cx, cy, iconR, Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
            }
        }.apply {
            contentDescription = s.appSettingsTitle
            layoutParams = LinearLayout.LayoutParams(dp(44), dp(44))
            setOnClickListener { openAppSettings() }
        }
        header.addView(title)
        header.addView(subtitle)
        header.addView(headerSpacer)
        header.addView(appSettingsBtn)
        root.addView(header)

        // Chrome-style Browser Tab Strip + Connected Toolbar Deck
        val tabShelfStrokePx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 1f, resources.displayMetrics)
        val tabBarContainer = object : LinearLayout(this) {
            private val shelfPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(TAB_DECK_BORDER)
                style = Paint.Style.STROKE
                strokeWidth = tabShelfStrokePx
            }
            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                val y = height.toFloat() - tabShelfStrokePx * 0.5f
                canvas.drawLine(0f, y, width.toFloat(), y, shelfPaint)
            }
        }.apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.BOTTOM
            clipChildren = false
            clipToPadding = false
            setWillNotDraw(false)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(8)
            }
        }
        hostTabsRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.BOTTOM
            clipChildren = false
            clipToPadding = false
            setPadding(dp(8), 0, dp(4), 0)
        }
        hostTabsScroll = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            clipChildren = false
            clipToPadding = false
            visibility = View.VISIBLE
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            addView(hostTabsRow)
        }
        val btnReloadIcon = makeReloadCircleButton(s.reloadBtn) {
            refreshOrAutoConnect()
        }.apply {
            layoutParams = LinearLayout.LayoutParams(dp(32), dp(32)).apply {
                leftMargin = dp(6)
                rightMargin = dp(4)
                bottomMargin = dp(5)
            }
        }
        tabBarContainer.addView(hostTabsScroll)
        tabBarContainer.addView(btnReloadIcon)
        root.addView(tabBarContainer)
        updateHostTabsUi()

        val deckCornerPx = dp(12).toFloat()
        val tabContentDeck = object : LinearLayout(this) {
            private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(TAB_DECK_BG)
                style = Paint.Style.FILL
            }
            private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(TAB_DECK_BORDER)
                style = Paint.Style.STROKE
                strokeWidth = tabShelfStrokePx
            }
            private val fillPath = Path()
            private val borderPath = Path()
            override fun dispatchDraw(canvas: Canvas) {
                val w = width.toFloat()
                val h = height.toFloat()
                if (w <= 0f || h <= 0f) {
                    super.dispatchDraw(canvas)
                    return
                }
                val half = tabShelfStrokePx * 0.5f
                val r = deckCornerPx.coerceAtMost(minOf(w, h) * 0.45f)

                fillPath.reset()
                fillPath.moveTo(0f, 0f)
                fillPath.lineTo(w, 0f)
                fillPath.lineTo(w, h - r)
                fillPath.quadTo(w, h, w - r, h)
                fillPath.lineTo(r, h)
                fillPath.quadTo(0f, h, 0f, h - r)
                fillPath.close()

                val save = canvas.save()
                canvas.clipPath(fillPath)
                canvas.drawPath(fillPath, fillPaint)
                super.dispatchDraw(canvas)
                canvas.restoreToCount(save)

                // Open top border so the tab shelf line and fused active tab form the top contour
                borderPath.reset()
                borderPath.moveTo(half, 0f)
                borderPath.lineTo(half, h - r)
                borderPath.quadTo(half, h - half, r, h - half)
                borderPath.lineTo(w - r, h - half)
                borderPath.quadTo(w - half, h - half, w - half, h - r)
                borderPath.lineTo(w - half, 0f)
                canvas.drawPath(borderPath, borderPaint)
            }
        }.apply {
            orientation = LinearLayout.VERTICAL
            setWillNotDraw(false)
            setPadding(0, 0, 0, 0)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                0,
                1f
            )
        }

        val statusHeaderBox = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor(TAB_DECK_BG))
            setPadding(dp(14), dp(8), dp(14), dp(8))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }

        // PC Host Self-Update Banner (shown when a newer Windows Host release is available or updating)
        hostUpdateBanner = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(12), dp(8), dp(10), dp(8))
            background = GradientDrawable().apply {
                setColor(Color.parseColor(MonochromeTokens.SURFACE_CONTAINER_HIGH))
                cornerRadius = dp(10).toFloat()
                setStroke(dp(1), Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
            }
            val lp = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
            lp.setMargins(0, 0, 0, dp(8))
            layoutParams = lp
            visibility = View.GONE
        }
        hostUpdateBannerText = TextView(this).apply {
            textSize = 13f
            setTypeface(Typeface.DEFAULT_BOLD)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        hostUpdateActionBtn = makeButton(
            s.hostUpdateNowBtn,
            MonochromeTokens.ACCENT_LIGHT,
            Color.parseColor(MonochromeTokens.ON_ACCENT_DARK),
            cornerDp = 8
        ) {
            if (hostUpdateStatus.manualUpdateRequired) {
                runRemoteHostSetupAction("open_release_page")
            } else {
                startRemoteHostUpdate()
            }
        }
        hostUpdateBanner.addView(hostUpdateBannerText)
        hostUpdateBanner.addView(spacer(8))
        hostUpdateBanner.addView(hostUpdateActionBtn)
        statusHeaderBox.addView(hostUpdateBanner)

        // PC Host Environment / Driver / Service Setup Banner
        hostSetupBanner = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(12), dp(8), dp(10), dp(8))
            background = GradientDrawable().apply {
                setColor(Color.parseColor(MonochromeTokens.SURFACE_CONTAINER_HIGH))
                cornerRadius = dp(10).toFloat()
                setStroke(dp(1), Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
            }
            val lp = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
            lp.setMargins(0, 0, 0, dp(8))
            layoutParams = lp
            visibility = View.GONE
        }
        hostSetupBannerText = TextView(this).apply {
            textSize = 13f
            setTypeface(Typeface.DEFAULT_BOLD)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        hostSetupActionBtn = makeButton(
            s.hostSetupRepairServiceBtn,
            MonochromeTokens.ACCENT_LIGHT,
            Color.parseColor(MonochromeTokens.ON_ACCENT_DARK),
            cornerDp = 8
        ) {
            val act = currentHostSetupAction
            if (act.isNotEmpty()) {
                runRemoteHostSetupAction(act)
            }
        }
        val hostSetupDismissBtn = makeButton(
            "✕",
            MonochromeTokens.SURFACE_CARD_OPAQUE,
            Color.parseColor(MonochromeTokens.TEXT_SECONDARY),
            cornerDp = 8
        ) {
            val hk = currentHostKey()
            val iss = hostUpdateStatus.setupIssue
            if (hk.isNotEmpty() && iss.isNotEmpty()) {
                dismissedHostSetupIssues.add("$hk:$iss")
            }
            updateHostSetupBannerUi()
        }.apply {
            setPadding(dp(10), dp(8), dp(10), dp(8))
        }
        hostSetupBanner.addView(hostSetupBannerText)
        hostSetupBanner.addView(spacer(8))
        hostSetupBanner.addView(hostSetupActionBtn)
        hostSetupBanner.addView(spacer(6))
        hostSetupBanner.addView(hostSetupDismissBtn)
        statusHeaderBox.addView(hostSetupBanner)
        updateHostUpdateBannerUi()

        // Android XR App Play Store Update Banner
        appUpdateBanner = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(12), dp(8), dp(10), dp(8))
            background = GradientDrawable().apply {
                setColor(Color.parseColor(MonochromeTokens.SURFACE_CONTAINER_HIGH))
                cornerRadius = dp(10).toFloat()
                setStroke(dp(1), Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
            }
            val lp = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
            lp.setMargins(0, 0, 0, dp(8))
            layoutParams = lp
            visibility = View.GONE
        }
        appUpdateBannerText = TextView(this).apply {
            textSize = 13f
            setTypeface(Typeface.DEFAULT_BOLD)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        appUpdateActionBtn = makeButton(
            s.appUpdateOpenPlayBtn,
            MonochromeTokens.ACCENT_LIGHT,
            Color.parseColor(MonochromeTokens.ON_ACCENT_DARK),
            cornerDp = 8
        ) {
            onAppUpdateActionClicked()
        }
        val appUpdateDismissBtn = makeButton(
            "✕",
            MonochromeTokens.SURFACE_CARD_OPAQUE,
            Color.parseColor(MonochromeTokens.TEXT_SECONDARY),
            cornerDp = 8
        ) {
            onAppUpdateDismissClicked()
        }.apply {
            setPadding(dp(10), dp(8), dp(10), dp(8))
        }
        appUpdateBanner.addView(appUpdateBannerText)
        appUpdateBanner.addView(spacer(8))
        appUpdateBanner.addView(appUpdateActionBtn)
        appUpdateBanner.addView(spacer(6))
        appUpdateBanner.addView(appUpdateDismissBtn)
        statusHeaderBox.addView(appUpdateBanner)
        updateAppUpdateBannerUi()

        statusText = TextView(this).apply {
            text = s.searchingHosts
            textSize = 12f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            setPadding(0, 0, 0, 0)
        }
        statusHeaderBox.addView(statusText)
        tabContentDeck.addView(statusHeaderBox)
        tabContentDeck.addView(View(this).apply {
            setBackgroundColor(Color.parseColor("#2E323C"))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                dp(1)
            )
        })

        // Main Workspace Split inside the Tab Content Sheet: Left Control Pane + Right Display Stage
        val workspaceRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f
            )
        }

        val sidebarScroll = ScrollView(this).apply {
            isVerticalScrollBarEnabled = false
            isFillViewport = true
            setBackgroundColor(Color.parseColor("#181A20"))
            layoutParams = LinearLayout.LayoutParams(
                dp(168),
                LinearLayout.LayoutParams.MATCH_PARENT
            )
        }
        val sidebarCol = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(11), dp(11), dp(11), dp(11))
        }

        fun makeSidebarBtn(
            label: String,
            bgHex: String,
            fgColor: Int,
            strokeHex: String? = null,
            onClick: () -> Unit,
        ): Button = makeButton(label, bgHex, fgColor, cornerDp = 10, strokeHex = strokeHex, onClick = onClick).apply {
            textSize = 12.5f
            isSingleLine = true
            ellipsize = TextUtils.TruncateAt.END
            setPadding(dp(10), dp(7), dp(10), dp(7))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }

        fun sidebarVSpace(heightDp: Int): View = View(this).apply {
            layoutParams = LinearLayout.LayoutParams(1, dp(heightDp))
        }

        fun sidebarDivider(): View = View(this).apply {
            setBackgroundColor(Color.parseColor("#282B33"))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                dp(1)
            ).apply {
                topMargin = dp(10)
                bottomMargin = dp(10)
            }
        }

        modeBtn = makeSidebarBtn(s.modeQuickNormalBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            toggleDisplayMode()
        }
        addVirtMonBtn = makeSidebarBtn(s.sidebarAddVirtBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            addVirtualMonitor()
        }
        btnAllMons = makeSidebarBtn(s.sidebarOpenAllBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            toggleAllMonitors()
        }
        blackoutBtn = makeSidebarBtn(s.sidebarBlackoutOffBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            togglePhysicalBlackout()
        }
        presetsBtn = makeSidebarBtn(s.sidebarPresetsBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            showLayoutPresetsDialog()
        }
        pcKbBtn = makeSidebarBtn(s.pcKbShareShortBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            onPcKbButtonClicked()
        }

        val audioIconRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }
        spkBtn = AudioIconButtonView(isMic = false).apply {
            contentDescription = s.pcAudioOn
            layoutParams = LinearLayout.LayoutParams(0, dp(42), 1f)
            setOnClickListener { onSpkButtonClicked() }
        }
        micBtn = AudioIconButtonView(isMic = true).apply {
            contentDescription = s.micQuickOn
            layoutParams = LinearLayout.LayoutParams(0, dp(42), 1f)
            setOnClickListener { onMicButtonClicked() }
        }
        audioIconRow.addView(spkBtn)
        audioIconRow.addView(spacer(8))
        audioIconRow.addView(micBtn)

        otherAudioHostLabel = TextView(this).apply {
            textSize = 11f
            setTextColor(Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
            isSingleLine = true
            ellipsize = TextUtils.TruncateAt.END
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(5)
            }
        }

        val volHdrRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(10)
            }
        }
        val volMiniIcon = object : View(this) {
            private val p = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(MonochromeTokens.TEXT_SECONDARY)
                strokeCap = Paint.Cap.ROUND
                strokeJoin = Paint.Join.ROUND
            }
            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                drawSpeakerVector(
                    canvas,
                    width * 0.5f,
                    height * 0.5f,
                    minOf(width, height) * 0.85f,
                    Color.parseColor(MonochromeTokens.TEXT_SECONDARY),
                    active = currentHostVolumePercent() > 0,
                    p = p
                )
            }
        }.apply {
            layoutParams = LinearLayout.LayoutParams(dp(15), dp(15))
        }
        volumePctLabel = TextView(this).apply {
            text = "${currentHostVolumePercent()}%"
            textSize = 11f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            gravity = Gravity.END
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        volHdrRow.addView(volMiniIcon)
        volHdrRow.addView(volumePctLabel)

        volumeBarView = VolumeBarView().apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                dp(30)
            ).apply {
                topMargin = dp(2)
            }
        }

        sidebarCol.addView(modeBtn)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(addVirtMonBtn)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(btnAllMons)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(blackoutBtn)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(presetsBtn)
        pcKbDivider = sidebarDivider()
        sidebarCol.addView(pcKbDivider)
        sidebarCol.addView(pcKbBtn)
        sidebarCol.addView(sidebarDivider())
        sidebarCol.addView(audioIconRow)
        sidebarCol.addView(otherAudioHostLabel)
        sidebarCol.addView(volHdrRow)
        sidebarCol.addView(volumeBarView)
        sidebarCol.addView(View(this).apply {
            layoutParams = LinearLayout.LayoutParams(1, 0, 1f)
        })

        sidebarScroll.addView(sidebarCol)
        workspaceRow.addView(sidebarScroll)
        workspaceRow.addView(View(this).apply {
            setBackgroundColor(Color.parseColor("#2E323C"))
            layoutParams = LinearLayout.LayoutParams(
                dp(1),
                LinearLayout.LayoutParams.MATCH_PARENT
            )
        })

        val rightStageCol = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor("#13151A"))
            layoutParams = LinearLayout.LayoutParams(
                0,
                LinearLayout.LayoutParams.MATCH_PARENT,
                1f
            )
        }

        // Main Centerpiece: 2D Spatial Display Topology Canvas + Onboarding Card
        displayStageFrame = FrameLayout(this).apply {
            minimumHeight = dp(240)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f
            )
        }
        displayCanvas = DisplayCanvasView(this).apply {
            drawOuterFrame = false
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
            onMonitorTap = { m ->
                val ip = currentHost?.ip ?: lastConnectedIp
                if (ip.isNotEmpty()) {
                    toggleStreamWindow(ip, "monitor", m.id, m.name, m.width, m.height)
                }
            }
            onMonitorGearTap = { m ->
                toggleMonitorSettings(m)
            }
            onOutsideGearTap = {
                closeAllMonitorSettings()
            }
            onMonitorLayoutChanged = { specs ->
                applyMonitorLayoutFromCanvas(specs)
            }
        }
        displayStageFrame.addView(displayCanvas)

        onboardingCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            visibility = if (isOnboardingShown) View.VISIBLE else View.GONE
            setPadding(dp(20), dp(16), dp(20), dp(16))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#EE18191C"))
                cornerRadius = dp(16).toFloat()
                setStroke(dp(1), Color.parseColor(MonochromeTokens.BORDER_SUBTLE))
            }
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.CENTER
            ).apply {
                leftMargin = dp(24)
                rightMargin = dp(24)
            }

            addView(TextView(this@LauncherActivity).apply {
                text = s.onboardingTitle
                textSize = 17f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
                setPadding(0, 0, 0, dp(8))
            })

            addView(TextView(this@LauncherActivity).apply {
                text = AppI18n.fmt(s.onboardingStepsFmt, Desk2XRProtocol.PC_HOST_DISPLAY_URL)
                textSize = 13f
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                setLineSpacing(dp(4).toFloat(), 1.0f)
                setPadding(0, 0, 0, dp(12))
            })

            val linkRow = LinearLayout(this@LauncherActivity).apply {
                orientation = LinearLayout.HORIZONTAL
                setPadding(0, 0, 0, dp(10))
            }
            linkRow.addView(makeButton(s.copyUrlBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10) {
                val cm = getSystemService(CLIPBOARD_SERVICE) as? ClipboardManager
                cm?.setPrimaryClip(ClipData.newPlainText("Desk2XR Host URL", Desk2XRProtocol.PC_HOST_DOWNLOAD_URL))
                Toast.makeText(this@LauncherActivity, s.urlCopiedToast, Toast.LENGTH_SHORT).show()
            })
            linkRow.addView(spacer(8))
            linkRow.addView(makeButton(s.openPageBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10) {
                try {
                    startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(Desk2XRProtocol.PC_HOST_DOWNLOAD_URL)))
                } catch (_: Exception) {
                    Toast.makeText(this@LauncherActivity, s.browserOpenFailedToast, Toast.LENGTH_SHORT).show()
                }
            })
            addView(linkRow)

            val ctaRow = LinearLayout(this@LauncherActivity).apply {
                orientation = LinearLayout.HORIZONTAL
            }
            ctaRow.addView(makeButton(s.scanQrCtaBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10) {
                launchQrScanner()
            }.apply {
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            })
            ctaRow.addView(spacer(8))
            ctaRow.addView(makeButton(s.autoDiscoverIpBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10) {
                showHostPickerDialog(autoRescan = false)
            })
            addView(ctaRow)
        }
        displayStageFrame.addView(onboardingCard)

        rightStageCol.addView(displayStageFrame)

        rightStageCol.addView(View(this).apply {
            setBackgroundColor(Color.parseColor("#282C35"))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                dp(1)
            )
        })

        // Collapsible bottom drawer bar for individual App Windows
        appWindowsToggleBtn = makeButton(
            AppI18n.fmt(s.appWindowsToggleFmt, 0, "▾"),
            "#181A20",
            Color.parseColor(MonochromeTokens.TEXT_SECONDARY),
            cornerDp = 0,
            strokeHex = null
        ) {
            val st = AppI18n.s(this)
            isAppWindowsExpanded = !isAppWindowsExpanded
            appWindowsScroll.visibility = if (isAppWindowsExpanded) View.VISIBLE else View.GONE
            val cnt = lastSources?.windows?.size ?: 0
            appWindowsToggleBtn.text = AppI18n.fmt(st.appWindowsToggleFmt, cnt, if (isAppWindowsExpanded) "▴" else "▾")
        }.apply {
            setBackgroundColor(Color.parseColor("#181A20"))
            gravity = Gravity.START or Gravity.CENTER_VERTICAL
            setPadding(dp(14), dp(9), dp(14), dp(9))
            minimumHeight = dp(38)
            minHeight = dp(38)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }
        rightStageCol.addView(appWindowsToggleBtn)

        appWindowsScroll = ScrollView(this).apply {
            visibility = View.GONE
            setBackgroundColor(Color.parseColor("#15171D"))
            setPadding(dp(10), dp(6), dp(10), dp(10))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(156)
            )
        }
        sourcesContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        appWindowsScroll.addView(sourcesContainer)
        rightStageCol.addView(appWindowsScroll)
        workspaceRow.addView(rightStageCol)
        tabContentDeck.addView(workspaceRow)
        root.addView(tabContentDeck)
        outerFrame.addView(root)

        // Full-window App Settings page (opaque monochrome two-pane Android Settings)
        appSettingsPage = SettingsTwoPaneView(this, translucent = false) {
            closeAppSettings()
        }
        appSettingsPage.rootLayout.visibility = if (isAppSettingsOpen) View.VISIBLE else View.GONE
        appSettingsPage.rootLayout.layoutParams = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT
        )
        outerFrame.addView(appSettingsPage.rootLayout)
        if (isAppSettingsOpen) {
            rebuildAppSettingsPage(preserveNavigation = false, initialCategoryId = savedAppSettingsCatId)
            val pendingSub = savedAppSettingsSubPageId
            if (pendingSub != null) {
                appSettingsPage.openRegisteredSubPage(pendingSub)
            }
        }

        // Full-window Per-Monitor Settings page (for OFF monitors: preview background + 7% translucent Settings page)
        monitorSettingsOverlay = FrameLayout(this).apply {
            visibility = View.GONE
            isClickable = true
            isFocusable = true
            setBackgroundColor(Color.parseColor("#FF0B0C0E"))
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
        }
        monitorPreviewImage = ImageView(this).apply {
            scaleType = ImageView.ScaleType.FIT_CENTER
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
        }
        monitorSettingsCtrl = MonitorSettingsPageController(this) {
            closeStageSettingsOverlay()
        }
        monitorSettingsCtrl.rootView.layoutParams = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT
        )
        monitorSettingsOverlay.addView(monitorPreviewImage)
        monitorSettingsOverlay.addView(monitorSettingsCtrl.rootView)
        outerFrame.addView(monitorSettingsOverlay)

        initialSetupOverlay = InitialSetupOverlayView(
            context = this,
            onRequestCameraPermission = {
                requestPermissions(arrayOf(Manifest.permission.CAMERA), 1004)
            },
            onRequestMediaPermission = {
                requestPermissions(arrayOf(ClipboardSyncCoordinator.mediaPermissionName()), 1005)
            },
            onCompleted = { launchQr ->
                completeInitialSetupWizard(launchQr)
            }
        ).apply {
            visibility = View.GONE
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
        }
        outerFrame.addView(initialSetupOverlay)

        setContentView(outerFrame)
    }

    private fun stylePillButton(
        btn: Button,
        bgHex: String,
        fgColor: Int,
        cornerDp: Int = 10,
        strokeHex: String? = null
    ) {
        btn.setTextColor(fgColor)
        btn.background = GradientDrawable().apply {
            setColor(Color.parseColor(bgHex))
            cornerRadius = dp(cornerDp).toFloat()
            if (strokeHex != null) {
                setStroke(dp(1), Color.parseColor(strokeHex))
            }
        }
    }

    private fun makeButton(
        label: String,
        bgHex: String,
        fgColor: Int = Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
        cornerDp: Int = 10,
        strokeHex: String? = null,
        onClick: () -> Unit
    ): Button = Button(this).apply {
        text = label
        textSize = 13f
        isAllCaps = false
        setPadding(dp(13), dp(8), dp(13), dp(8))
        minimumHeight = dp(38)
        minHeight = dp(38)
        stylePillButton(this, bgHex, fgColor, cornerDp, strokeHex)
        setOnClickListener { onClick() }
    }

    private fun spacer(widthDp: Int): View = View(this).apply {
        layoutParams = LinearLayout.LayoutParams(dp(widthDp), 1)
    }

    private fun drawSpeakerVector(
        canvas: Canvas,
        cx: Float,
        cy: Float,
        boxSize: Float,
        color: Int,
        active: Boolean,
        p: Paint,
    ) {
        val u = boxSize * 0.48f
        p.color = color
        p.style = Paint.Style.FILL
        val cone = Path().apply {
            moveTo(cx - u * 0.85f, cy - u * 0.28f)
            lineTo(cx - u * 0.42f, cy - u * 0.28f)
            lineTo(cx + u * 0.08f, cy - u * 0.68f)
            lineTo(cx + u * 0.08f, cy + u * 0.68f)
            lineTo(cx - u * 0.42f, cy + u * 0.28f)
            lineTo(cx - u * 0.85f, cy + u * 0.28f)
            close()
        }
        canvas.drawPath(cone, p)

        p.style = Paint.Style.STROKE
        p.strokeWidth = (boxSize * 0.095f).coerceAtLeast(1.8f)
        p.strokeCap = Paint.Cap.ROUND
        if (active) {
            val r1 = u * 0.42f
            canvas.drawArc(
                RectF(cx + u * 0.05f - r1, cy - r1, cx + u * 0.05f + r1, cy + r1),
                -45f, 90f, false, p
            )
            val r2 = u * 0.78f
            canvas.drawArc(
                RectF(cx + u * 0.05f - r2, cy - r2, cx + u * 0.05f + r2, cy + r2),
                -48f, 96f, false, p
            )
        } else {
            val xL = cx + u * 0.34f
            val xR = cx + u * 0.82f
            val yT = cy - u * 0.24f
            val yB = cy + u * 0.24f
            canvas.drawLine(xL, yT, xR, yB, p)
            canvas.drawLine(xR, yT, xL, yB, p)
        }
    }

    private fun drawMicVector(
        canvas: Canvas,
        cx: Float,
        cy: Float,
        boxSize: Float,
        color: Int,
        active: Boolean,
        p: Paint,
    ) {
        val u = boxSize * 0.48f
        val sw = (boxSize * 0.09f).coerceAtLeast(1.8f)
        p.color = color
        p.style = Paint.Style.FILL
        val capW = u * 0.32f
        val capTop = cy - u * 0.78f
        val capBot = cy + u * 0.14f
        canvas.drawRoundRect(RectF(cx - capW, capTop, cx + capW, capBot), capW, capW, p)

        p.style = Paint.Style.STROKE
        p.strokeWidth = sw
        p.strokeCap = Paint.Cap.ROUND
        val arcR = u * 0.56f
        canvas.drawArc(
            RectF(cx - arcR, cy - u * 0.36f, cx + arcR, cy + u * 0.48f),
            0f, 180f, false, p
        )
        canvas.drawLine(cx, cy + u * 0.48f, cx, cy + u * 0.80f, p)
        canvas.drawLine(cx - u * 0.34f, cy + u * 0.80f, cx + u * 0.34f, cy + u * 0.80f, p)

        if (!active) {
            p.strokeWidth = sw * 1.15f
            canvas.drawLine(cx - u * 0.76f, cy + u * 0.66f, cx + u * 0.76f, cy - u * 0.66f, p)
        }
    }

    private inner class AudioIconButtonView(private val isMic: Boolean) : View(this) {
        var iconActive: Boolean = false
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }
        var activeOnOtherHost: Boolean = false
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }

        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
        }
        private val iconPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            strokeJoin = Paint.Join.ROUND
            strokeCap = Paint.Cap.ROUND
        }

        init {
            isClickable = true
            isFocusable = true
        }

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 0f || h <= 0f) return
            val corner = dp(10).toFloat()
            val rect = RectF(dp(1).toFloat(), dp(1).toFloat(), w - dp(1), h - dp(1))

            val fgColor: Int
            when {
                iconActive && activeOnOtherHost -> {
                    bgPaint.color = Color.parseColor(MonochromeTokens.SURFACE_CONTAINER_HIGH)
                    borderPaint.color = Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
                    borderPaint.strokeWidth = dp(1).toFloat() * 1.5f
                    fgColor = Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
                }
                iconActive -> {
                    bgPaint.color = Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
                    borderPaint.color = Color.TRANSPARENT
                    borderPaint.strokeWidth = 0f
                    fgColor = Color.parseColor(MonochromeTokens.ON_ACCENT_DARK)
                }
                else -> {
                    bgPaint.color = Color.parseColor(MonochromeTokens.SURFACE_CONTAINER_HIGH)
                    borderPaint.color = Color.parseColor(MonochromeTokens.BORDER_SUBTLE)
                    borderPaint.strokeWidth = dp(1).toFloat()
                    fgColor = Color.parseColor(MonochromeTokens.TEXT_SECONDARY)
                }
            }
            bgPaint.style = Paint.Style.FILL
            canvas.drawRoundRect(rect, corner, corner, bgPaint)
            if (borderPaint.strokeWidth > 0f) {
                canvas.drawRoundRect(rect, corner, corner, borderPaint)
            }

            val box = minOf(w, h) * 0.56f
            val cx = w * 0.5f
            val cy = h * 0.5f
            if (isMic) {
                drawMicVector(canvas, cx, cy, box, fgColor, iconActive, iconPaint)
            } else {
                drawSpeakerVector(
                    canvas, cx, cy, box, fgColor,
                    active = iconActive && currentHostVolumePercent() > 0,
                    p = iconPaint
                )
            }
        }
    }

    private inner class VolumeBarView : View(this) {
        var percent: Int = 100
            set(value) {
                val c = value.coerceIn(0, 200)
                if (field != c) {
                    field = c
                    invalidate()
                }
            }
        var highlighted: Boolean = false
            set(value) {
                if (field != value) {
                    field = value
                    invalidate()
                }
            }

        private val trackPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val tickPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val thumbPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val thumbRingPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = dp(1).toFloat() * 1.4f
        }

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= dp(20) || h <= 0f) return
            val pad = dp(8).toFloat()
            val usableW = (w - pad * 2f).coerceAtLeast(1f)
            val cy = h * 0.5f
            val trackH = dp(6).toFloat()
            val halfH = trackH * 0.5f

            trackPaint.color = Color.parseColor("#2A2D35")
            canvas.drawRoundRect(RectF(pad, cy - halfH, w - pad, cy + halfH), halfH, halfH, trackPaint)

            // 100% unity reference notch at center
            val midX = pad + usableW * 0.5f
            tickPaint.color = Color.parseColor("#6B7280")
            canvas.drawRoundRect(RectF(midX - dp(1), cy - dp(6), midX + dp(1), cy + dp(6)), dp(1).toFloat(), dp(1).toFloat(), tickPaint)

            val frac = (percent / 200f).coerceIn(0f, 1f)
            val thumbX = pad + usableW * frac
            fillPaint.color = Color.parseColor(if (highlighted) MonochromeTokens.ACCENT_LIGHT else "#9CA3AF")
            if (thumbX > pad + 1f) {
                canvas.drawRoundRect(RectF(pad, cy - halfH, thumbX, cy + halfH), halfH, halfH, fillPaint)
            }

            val r = dp(7).toFloat()
            thumbPaint.color = Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
            thumbRingPaint.color = Color.parseColor(MonochromeTokens.BG_PAGE_OPAQUE)
            canvas.drawCircle(thumbX, cy, r, thumbPaint)
            canvas.drawCircle(thumbX, cy, r, thumbRingPaint)
        }

        override fun onTouchEvent(event: MotionEvent): Boolean {
            val pad = dp(8).toFloat()
            val usableW = (width.toFloat() - pad * 2f).coerceAtLeast(1f)
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    parent?.requestDisallowInterceptTouchEvent(true)
                    updateFromX(event.x, pad, usableW, persist = false)
                    return true
                }
                MotionEvent.ACTION_MOVE -> {
                    updateFromX(event.x, pad, usableW, persist = false)
                    return true
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    updateFromX(event.x, pad, usableW, persist = true)
                    parent?.requestDisallowInterceptTouchEvent(false)
                    return true
                }
            }
            return super.onTouchEvent(event)
        }

        private fun updateFromX(x: Float, pad: Float, usableW: Float, persist: Boolean) {
            val rawFrac = ((x - pad) / usableW).coerceIn(0f, 1f)
            var pct = (rawFrac * 200f).roundToInt()
            if (kotlin.math.abs(pct - 100) <= 3) pct = 100
            percent = pct
            if (::volumePctLabel.isInitialized) {
                volumePctLabel.text = "${pct}%"
            }
            val hKey = currentHostKey()
            if (hKey.isNotEmpty()) loadedHostVolumes.add(hKey)
            AudioBridge.setVolumePercent(pct, hKey)
            if (persist) {
                prefs.edit().apply {
                    if (hKey.isNotEmpty()) putInt("audio_volume_pct_$hKey", pct)
                    putInt("audio_volume_pct", pct)
                    apply()
                }
            }
        }
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (GamepadRouter.handleKeyEvent(this, event)) {
            return true
        }
        if (event.keyCode == KeyEvent.KEYCODE_BACK) {
            if (::initialSetupOverlay.isInitialized && initialSetupOverlay.visibility == View.VISIBLE) {
                if (event.action == KeyEvent.ACTION_UP) {
                    initialSetupOverlay.handleBackPressed()
                }
                return true
            }
            if (openStageMonitorId != null) {
                if (event.action == KeyEvent.ACTION_UP) {
                    if (!monitorSettingsCtrl.handleBackPressed()) {
                        closeStageSettingsOverlay()
                    }
                }
                return true
            }
            if (isAppSettingsOpen) {
                if (event.action == KeyEvent.ACTION_UP) {
                    if (!appSettingsPage.handleBackPressed()) {
                        closeAppSettings()
                    }
                }
                return true
            }
        }
        if (currentFocus !is android.widget.EditText &&
            StreamWindowRegistry.routeExternalHardwareKeyEvent(event)
        ) {
            return true
        }
        return super.dispatchKeyEvent(event)
    }

    override fun dispatchGenericMotionEvent(ev: MotionEvent): Boolean {
        if (GamepadRouter.handleGenericMotionEvent(this, ev)) {
            return true
        }
        return super.dispatchGenericMotionEvent(ev)
    }

    private fun openAppSettings(initialCategoryId: String? = null) {
        closeAllMonitorSettings()
        isAppSettingsOpen = true
        rebuildAppSettingsPage(preserveNavigation = false, initialCategoryId = initialCategoryId)
        appSettingsPage.rootLayout.visibility = View.VISIBLE
        appSettingsPage.rootLayout.bringToFront()
        telemetryRefreshHandler.removeCallbacks(telemetryRefreshRunnable)
        telemetryRefreshHandler.postDelayed(telemetryRefreshRunnable, 1000L)
    }

    private fun closeAppSettings() {
        isAppSettingsOpen = false
        telemetryRefreshHandler.removeCallbacks(telemetryRefreshRunnable)
        liveStreamTelemetryView = null
        savedAppSettingsSubPageId = null
        if (::appSettingsPage.isInitialized) {
            appSettingsPage.rootLayout.visibility = View.GONE
        }
    }

    private fun getAppVersionPair(): Pair<String, Long> {
        return try {
            val pi = packageManager.getPackageInfo(packageName, 0)
            val vName = pi.versionName ?: "0.3.0"
            val vCode = pi.longVersionCode
            vName to vCode
        } catch (_: Exception) {
            "0.3.0" to 12L
        }
    }

    private fun getAppVersionFull(): String {
        val (vName, vCode) = getAppVersionPair()
        return "$vName+$vCode"
    }

    private fun buildFeedbackDeviceInfo(): String {
        val mfr = Build.MANUFACTURER.orEmpty().trim()
        val mdl = Build.MODEL.orEmpty().trim()
        val deviceName = when {
            mfr.isEmpty() -> mdl
            mdl.startsWith(mfr, ignoreCase = true) -> mdl
            else -> "$mfr $mdl"
        }.ifEmpty { "Android Device" }
        val langCode = AppI18n.resolvedCode(this)
        val osStr = "Android ${Build.VERSION.RELEASE ?: "?"} (SDK ${Build.VERSION.SDK_INT})"
        val host = currentHost
        val st = lastDisplayState
        val connState = if (host != null && lastConnectedIp.isNotEmpty()) {
            val transport = when {
                host.isUsbWired || lastConnectedIp == "127.0.0.1" -> "USB"
                lastConnectedIp.startsWith("100.") -> "Tailscale"
                else -> "Wi-Fi/LAN"
            }
            val modeTxt = if (st?.arOnlyMode == true) "AR-Only" else "Normal"
            val virtCnt = st?.virtualCount ?: lastMonitors.count { it.isVirtual }
            "$transport ($modeTxt, virt=$virtCnt, ${selectedCodec.uppercase()} ${selectedBitrateMbps}Mbps)"
        } else {
            "Disconnected (${selectedCodec.uppercase()} ${selectedBitrateMbps}Mbps)"
        }
        return "$deviceName | $osStr | lang=$langCode | $connState"
    }

    private fun buildFeedbackFormUri(): Uri {
        val langCode = AppI18n.resolvedCode(this)
        val googleHl = if (langCode == "nb") "no" else langCode
        val isJa = (langCode == "ja")
        val baseUrl = if (isJa) FEEDBACK_FORM_JA_URL else FEEDBACK_FORM_EN_URL
        val verEntry = if (isJa) FEEDBACK_JA_ENTRY_VERSION else FEEDBACK_EN_ENTRY_VERSION
        val devEntry = if (isJa) FEEDBACK_JA_ENTRY_DEVICE else FEEDBACK_EN_ENTRY_DEVICE
        return Uri.parse(baseUrl).buildUpon()
            .appendQueryParameter("hl", googleHl)
            .appendQueryParameter("usp", "pp_url")
            .appendQueryParameter(verEntry, getAppVersionFull())
            .appendQueryParameter(devEntry, buildFeedbackDeviceInfo())
            .build()
    }

    private fun openExternalBrowserUrl(uri: Uri) {
        try {
            val intent = Intent(Intent.ACTION_VIEW, uri).apply {
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            }
            startActivity(intent)
        } catch (_: Exception) {
            Toast.makeText(this, AppI18n.s(this).browserOpenFailedToast, Toast.LENGTH_SHORT).show()
        }
    }

    private fun rebuildAppSettingsPage(
        preserveNavigation: Boolean = true,
        initialCategoryId: String? = null,
    ) {
        if (!::appSettingsPage.isInitialized) return
        val s = AppI18n.s(this)
        appSettingsPage.setHeader(s.appSettingsTitle, "Desk2XR")

        val defPreset = MonitorControlPrefs.getDefaultVirtualPreset(this)
        val defPresetLabel = VirtualResolutionMatrix.formatPresetSummary(defPreset, s)

        val hostSummary = currentHost?.let { h ->
            "${h.name} (${AppI18n.localizeVia(s, h.via)})"
        } ?: s.connectedPcNotConnected
        val curPref = AppI18n.getSavedLangPref(this)
        val langSummary = if (curPref == "auto") {
            "${s.langAutoSystem} (${AppI18n.currentAutonym(this)})"
        } else {
            AppI18n.autonymFor(curPref)
        }

        val categories = listOf(
            SettingsTwoPaneView.CategorySpec(
                id = "display",
                icon = SettingsIcon.DISPLAY,
                title = s.appSettingsCatDisplay,
                summary = "${formatBitrateLabel(selectedBitrateMbps)} • ${selectedCodec.uppercase()}"
            ) { pane ->
                pane.addSection(s.appSettingsSecStreaming) {
                    val rates = listOf(30, 50, 80, 120, 200)
                    addExpandableChoiceRow(
                        id = "bitrate",
                        title = s.streamBitrateTitle,
                        summary = formatBitrateLabel(selectedBitrateMbps),
                        choices = rates.map { rate ->
                            ExpandableChoiceItem(
                                title = formatBitrateLabel(rate),
                                selected = (rate == selectedBitrateMbps)
                            ) {
                                selectedBitrateMbps = rate
                                prefs.edit().putInt("selected_bitrate_mbps", selectedBitrateMbps).apply()
                                syncSettingsCoordinatorSnapshot()
                                StreamWindowRegistry.notifyStreamSettingsChanged(currentHostKey(), selectedCodec, selectedBitrateMbps)
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                    )
                    val codecs = listOf("av1", "hevc10", "hevc", "h264")
                    addExpandableChoiceRow(
                        id = "codec",
                        title = s.streamCodecTitle,
                        summary = formatCodecLabel(selectedCodec),
                        choices = codecs.map { codec ->
                            ExpandableChoiceItem(
                                title = formatCodecLabel(codec),
                                selected = (codec == selectedCodec)
                            ) {
                                selectedCodec = codec
                                saveCodecPreference(currentHostKey(), selectedCodec)
                                syncSettingsCoordinatorSnapshot()
                                StreamWindowRegistry.notifyStreamSettingsChanged(currentHostKey(), selectedCodec, selectedBitrateMbps)
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                    )
                    liveStreamTelemetryView = addInfoRow(
                        s.activeStreamStatusTitle,
                        StreamWindowRegistry.activeStreamsTelemetrySummary() ?: s.activeStreamNoneMsg
                    )
                }
                pane.addSection(s.appSettingsSecVirtual) {
                    addNavRow(
                        title = s.defaultVirtSettingsTitle,
                        summary = defPresetLabel
                    ) {
                        openDefaultVirtualPresetSettings()
                    }
                }
            },
            SettingsTwoPaneView.CategorySpec(
                id = "audio_input",
                icon = SettingsIcon.AUDIO,
                title = s.appSettingsCatAudioInput,
                summary = "${currentHostVolumePercent()}%"
            ) { pane ->
                pane.addSection(s.appSettingsSecAudio) {
                    addSwitchRow(
                        title = s.autoNormalizeAudioTitle,
                        summary = s.autoNormalizeAudioSummary,
                        checked = AudioBridge.autoNormalizeOn
                    ) { next ->
                        prefs.edit().putBoolean("audio_auto_normalize_on", next).apply()
                        AudioBridge.setAutoNormalizePref(next)
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
                    addSwitchRow(
                        title = s.mutePcWhenPlayingTitle,
                        summary = s.mutePcWhenPlayingSummary,
                        checked = AudioBridge.mutePcOn
                    ) { next ->
                        prefs.edit().putBoolean("mute_pc_on", next).apply()
                        AudioBridge.setMutePcPref(next)
                        val hKey = currentHostKey()
                        if (AudioBridge.isSpeakerOn(hKey) || AudioBridge.isMicOn(hKey)) {
                            applyAudioToggle(AudioBridge.isSpeakerOn(hKey), AudioBridge.isMicOn(hKey), next)
                        }
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
                }
                pane.addSection(s.appSettingsSecKeyboard) {
                    val devUnlocked = XrDeveloperModeHelper.isDeveloperOptionsEnabled(this@LauncherActivity)
                    val dbgEnabled = XrDeveloperModeHelper.isAnyDebuggingEnabled(this@LauncherActivity)
                    val devSummary = when {
                        dbgEnabled -> s.devModeStatusEnabled
                        devUnlocked -> s.devModeStatusUnlockedNeedDebug
                        else -> s.devModeStatusDisabled
                    }
                    addActionRow(
                        title = s.devModeStatusTitle,
                        summary = devSummary
                    ) {
                        if (devUnlocked) {
                            XrDeveloperModeHelper.openDeveloperOptionsSettings(this@LauncherActivity)
                        } else {
                            XrDeveloperModeHelper.openDeviceInfoSettings(this@LauncherActivity)
                        }
                    }
                    val imeEnabled = PcKeyboardBridge.isImeEnabled(this@LauncherActivity)
                    addSubPageRow(
                        id = "pc_kb_setup",
                        title = s.pcKbSettingsTitle,
                        summary = if (imeEnabled) s.imeStatusEnabled else s.pcKbSettingsSummary
                    ) { sub ->
                        val nowEnabled = PcKeyboardBridge.isImeEnabled(this@LauncherActivity)
                        sub.addDescription(s.pcKbSetupMsg)
                        sub.addSection(s.appSettingsSecKeyboard) {
                            addInfoRow(
                                title = "Desk2XR PC Keyboard",
                                value = if (nowEnabled) s.imeStatusEnabled else s.imeStatusDisabled
                            )
                            addActionRow(
                                title = s.pcKbOpenSettingsBtn,
                                summary = s.imeOpenAndroidSettingsSummary
                            ) {
                                try {
                                    startActivity(Intent(Settings.ACTION_INPUT_METHOD_SETTINGS))
                                } catch (_: Exception) {
                                }
                            }
                            addActionRow(
                                title = s.imePickMethodBtn,
                                summary = s.imePickMethodSummary,
                                enabled = nowEnabled
                            ) {
                                if (nowEnabled) {
                                    val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
                                    imm?.showInputMethodPicker()
                                }
                            }
                        }
                    }
                }
                pane.addSection(s.appSettingsSecClipboard) {
                    val hasPerm = ClipboardSyncCoordinator.hasMediaImagePermission(this@LauncherActivity)
                    val autoSyncPref = ClipboardSyncCoordinator.isAutoScreenshotSyncEnabled(this@LauncherActivity)
                    addSwitchRow(
                        title = s.xrScreenshotSyncTitle,
                        summary = if (hasPerm) s.xrScreenshotSyncSummaryOn else s.xrScreenshotSyncSummaryNeedPerm,
                        checked = autoSyncPref && hasPerm
                    ) { next ->
                        prefs.edit().putBoolean(ClipboardSyncCoordinator.PREF_AUTO_SYNC_SCREENSHOTS, next).apply()
                        if (next) {
                            if (!ClipboardSyncCoordinator.hasMediaImagePermission(this@LauncherActivity)) {
                                requestPermissions(arrayOf(ClipboardSyncCoordinator.mediaPermissionName()), 1003)
                            } else {
                                ClipboardSyncCoordinator.ensureScreenshotObserverRegistered(this@LauncherActivity)
                            }
                        }
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
                }
            },
            SettingsTwoPaneView.CategorySpec(
                id = "connection",
                icon = SettingsIcon.CONNECTION,
                title = s.appSettingsCatConnection,
                summary = hostSummary
            ) { pane ->
                pane.addSection(s.appSettingsSecPcs) {
                    if (discoveredHosts.isEmpty()) {
                        addActionRow(
                            title = s.connectedPcNotConnected,
                            summary = s.noHostFoundMsg,
                            enabled = false
                        ) {}
                    } else {
                        for (h in discoveredHosts) {
                            val paired = !HostStore.findToken(prefs, h).isNullOrEmpty()
                            val isCur = currentHost?.hostId == h.hostId && lastConnectedIp == h.ip && isCurrentHostConnected
                            val locVia = AppI18n.localizeVia(s, h.via)
                            val badge = when {
                                isCur -> AppI18n.fmt(s.badgeConnectedFmt, locVia)
                                paired -> AppI18n.fmt(s.badgePairedFmt, locVia)
                                else -> AppI18n.fmt(s.badgeUnpairedFmt, locVia)
                            }
                            addRadioRow(
                                title = h.name,
                                summary = badge,
                                selected = isCur
                            ) {
                                connectToHost(h)
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                    }
                }
                pane.addSection(s.appSettingsSecConnActions) {
                    addActionRow(
                        title = s.rescanBtn,
                        summary = s.rescanPcsSummary
                    ) {
                        statusText.text = s.rescanningPcs
                        scope.launch {
                            val allSaved = HostStore.loadAll(prefs)
                            discoveredHosts = HostDiscovery.discoverAll(
                                this@LauncherActivity,
                                allSaved,
                                includeSubnetSweepFallback = true
                            )
                            rebuildAppSettingsPage(preserveNavigation = true)
                        }
                    }
                    addActionRow(
                        title = s.manualIpBtn,
                        summary = s.manualIpSummary
                    ) {
                        promptManualIpDialog()
                    }
                    addActionRow(
                        title = s.qrPairMenuBtn,
                        summary = s.qrPairMenuSummary
                    ) {
                        closeAppSettings()
                        launchQrScanner()
                    }
                    val curVerStr = hostUpdateStatus.version.ifEmpty { currentHost?.version ?: "" }
                    val curVerDisplay = if (curVerStr.isNotEmpty()) "v$curVerStr" else s.notConnectedHint
                    if (hostUpdateStatus.updateAvailable && !isHostUpdatePolling) {
                        addActionRow(
                            title = AppI18n.fmt(
                                s.hostUpdateBannerFmt,
                                hostUpdateStatus.latestVersion,
                                curVerStr.ifEmpty { "?" }
                            ),
                            summary = s.hostUpdateNowBtn
                        ) {
                            closeAppSettings()
                            startRemoteHostUpdate()
                        }
                    }
                    addActionRow(
                        title = s.hostUpdateCheckRowTitle,
                        summary = AppI18n.fmt(s.hostUpdateCheckRowSummaryFmt, curVerDisplay),
                        enabled = (currentHost != null && !isHostUpdatePolling)
                    ) {
                        checkHostUpdateFromSettings()
                    }
                    addSwitchRow(
                        title = s.multiPcColorBorderTitle,
                        summary = s.multiPcColorBorderSummary,
                        checked = HostColorStore.isMultiPcBorderEnabled(this@LauncherActivity)
                    ) { next ->
                        HostColorStore.setMultiPcBorderEnabled(this@LauncherActivity, next)
                        updateHostTabsUi()
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
                }
                if (currentHost != null || lastConnectedIp.isNotEmpty()) {
                    val hKey = currentHostKey()
                    val hName = currentHost?.name ?: hKey
                    val savedProf = HostDisplayProfileStore.load(this@LauncherActivity, hKey)
                    val savedKbOn = HostDisplayProfileStore.isSavedKbShareEnabled(this@LauncherActivity, hKey)
                    val autoRestoreOn = HostDisplayProfileStore.isAutoRestoreEnabled(this@LauncherActivity, hKey)
                    val profSummary = if (savedProf == null) {
                        if (savedKbOn) "${s.pcKbShareShortBtn}: ON" else s.autoRestoreProfileNone
                    } else {
                        val modeShort = if (savedProf.arOnlyMode) s.modeShortArOnly else s.modeShortNormal
                        val resDetail = if (savedProf.virtualMonitors.isEmpty()) {
                            ""
                        } else {
                            " (" + savedProf.virtualMonitors.joinToString(", ") { "${it.width}×${it.height}" } + ")"
                        }
                        val base = AppI18n.fmt(s.autoRestoreProfileSavedFmt, modeShort, savedProf.virtualMonitors.size, resDetail)
                        if (savedKbOn) "$base • ${s.pcKbShareShortBtn}: ON" else base
                    }
                    pane.addSection(s.appSettingsSecHostProfile) {
                        addSwitchRow(
                            title = s.autoRestoreProfileTitle,
                            summary = profSummary,
                            checked = autoRestoreOn
                        ) { next ->
                            HostDisplayProfileStore.setAutoRestoreEnabled(this@LauncherActivity, hKey, next)
                            rebuildAppSettingsPage(preserveNavigation = true)
                        }
                        addActionRow(
                            title = s.saveCurrentProfileNowBtn,
                            summary = s.saveCurrentProfileNowSummary,
                            enabled = lastMonitors.isNotEmpty()
                        ) {
                            val liveKbHere = PcKeyboardBridge.isRunning &&
                                !PcKeyboardBridge.clipboardOnly &&
                                PcKeyboardBridge.isActiveForHost(hKey)
                            HostDisplayProfileStore.saveFromLiveState(
                                this@LauncherActivity,
                                hKey,
                                lastDisplayState?.arOnlyMode ?: false,
                                lastMonitors,
                                explicitKbShare = liveKbHere
                            )
                            Toast.makeText(
                                this@LauncherActivity,
                                AppI18n.fmt(s.profileSavedToastFmt, hName),
                                Toast.LENGTH_SHORT
                            ).show()
                            rebuildAppSettingsPage(preserveNavigation = true)
                        }
                        addActionRow(
                            title = s.restoreSavedProfileNowBtn,
                            summary = profSummary,
                            enabled = (((savedProf != null && lastDisplayState?.vddAvailable == true) || savedKbOn) && !isBusyTopology)
                        ) {
                            closeAppSettings()
                            applySavedProfileForCurrentHost()
                        }
                        addActionRow(
                            title = s.clearSavedProfileBtn,
                            summary = hName,
                            destructive = true,
                            enabled = (savedProf != null || savedKbOn)
                        ) {
                            HostDisplayProfileStore.clear(this@LauncherActivity, hKey)
                            Toast.makeText(
                                this@LauncherActivity,
                                AppI18n.fmt(s.profileClearedToastFmt, hName),
                                Toast.LENGTH_SHORT
                            ).show()
                            rebuildAppSettingsPage(preserveNavigation = true)
                        }
                    }
                }
                pane.addSection(s.appSettingsSecClipboard) {
                    val hasPerm = ClipboardSyncCoordinator.hasMediaImagePermission(this@LauncherActivity)
                    val autoSyncPref = ClipboardSyncCoordinator.isAutoScreenshotSyncEnabled(this@LauncherActivity)
                    addSwitchRow(
                        title = s.xrScreenshotSyncTitle,
                        summary = if (hasPerm) s.xrScreenshotSyncSummaryOn else s.xrScreenshotSyncSummaryNeedPerm,
                        checked = autoSyncPref && hasPerm
                    ) { next ->
                        prefs.edit().putBoolean(ClipboardSyncCoordinator.PREF_AUTO_SYNC_SCREENSHOTS, next).apply()
                        if (next) {
                            if (!ClipboardSyncCoordinator.hasMediaImagePermission(this@LauncherActivity)) {
                                requestPermissions(arrayOf(ClipboardSyncCoordinator.mediaPermissionName()), 1003)
                            } else {
                                ClipboardSyncCoordinator.ensureScreenshotObserverRegistered(this@LauncherActivity)
                            }
                        }
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
                }
            },
            SettingsTwoPaneView.CategorySpec(
                id = "feedback",
                icon = SettingsIcon.FEEDBACK,
                title = s.appSettingsCatFeedback,
                summary = s.appSettingsCatFeedbackSummary
            ) { pane ->
                val verFull = getAppVersionFull()
                val devInfo = buildFeedbackDeviceInfo()
                pane.addDescription(s.feedbackIntroDesc)
                pane.addSection(s.feedbackSecSend) {
                    addActionRow(
                        title = s.feedbackOpenFormBtn,
                        summary = s.feedbackOpenFormSummary
                    ) {
                        openExternalBrowserUrl(buildFeedbackFormUri())
                    }
                    addActionRow(
                        title = s.feedbackGithubIssuesBtn,
                        summary = s.feedbackGithubIssuesSummary
                    ) {
                        openExternalBrowserUrl(Uri.parse(GITHUB_ISSUES_URL))
                    }
                }
                pane.addSection(s.feedbackSecTypes) {
                    addStaticRow(s.feedbackTypeFeature, s.feedbackTypeFeatureDesc)
                    addStaticRow(s.feedbackTypeBug, s.feedbackTypeBugDesc)
                    addStaticRow(s.feedbackTypeOther, s.feedbackTypeOtherDesc)
                }
                pane.addSection(s.feedbackSecDiag) {
                    addInfoRow(s.versionTitle, verFull)
                    addStaticRow(s.feedbackDeviceInfoTitle, devInfo)
                    addActionRow(
                        title = s.feedbackCopyDiagBtn,
                        summary = s.feedbackCopyDiagSummary
                    ) {
                        val cm = getSystemService(CLIPBOARD_SERVICE) as? ClipboardManager
                        cm?.setPrimaryClip(ClipData.newPlainText("Desk2XR", "Desk2XR $verFull\n$devInfo"))
                        Toast.makeText(this@LauncherActivity, s.feedbackDiagCopiedToast, Toast.LENGTH_SHORT).show()
                    }
                }
            },
            SettingsTwoPaneView.CategorySpec(
                id = "about",
                icon = SettingsIcon.LANGUAGE,
                title = s.appSettingsCatAbout,
                summary = langSummary
            ) { pane ->
                pane.addSection(s.languageTitle) {
                    addSubPageRow(
                        id = "language",
                        title = s.languageTitle,
                        summary = langSummary
                    ) { sub ->
                        val sysCode = AppI18n.detectSystemLangCode(this@LauncherActivity)
                        val sysAutoLabel = "${s.langAutoSystem} (${AppI18n.autonymFor(sysCode)})"
                        val currentSaved = AppI18n.getSavedLangPref(this@LauncherActivity)
                        sub.addSection(s.selectLanguageTitle) {
                            addRadioRow(
                                title = sysAutoLabel,
                                selected = (currentSaved == "auto")
                            ) {
                                appSettingsPage.popSubPage()
                                savedAppSettingsCatId = appSettingsPage.selectedCategoryId
                                savedAppSettingsSubPageId = null
                                AppI18n.setSavedLangPref(this@LauncherActivity, "auto")
                                applyLanguageInPlace()
                            }
                            for (opt in AppI18n.supportedLanguages) {
                                addRadioRow(
                                    title = opt.autonym,
                                    summary = opt.code,
                                    selected = (currentSaved == opt.code)
                                ) {
                                    appSettingsPage.popSubPage()
                                    savedAppSettingsCatId = appSettingsPage.selectedCategoryId
                                    savedAppSettingsSubPageId = null
                                    AppI18n.setSavedLangPref(this@LauncherActivity, opt.code)
                                    applyLanguageInPlace()
                                }
                            }
                        }
                    }
                }
                pane.addSection(s.appSettingsSecAbout) {
                    val (vName, vCode) = getAppVersionPair()
                    addInfoRow(s.versionTitle, "Desk2XR $vName ($vCode)")
                    addInfoRow(s.connectedPcTitle, hostSummary)
                    addActionRow(
                        title = s.openInitialSetupBtn,
                        summary = s.openInitialSetupSummary
                    ) {
                        closeAppSettings()
                        openInitialSetupWizard(0)
                    }
                }
            }
        )

        appSettingsPage.setCategories(
            list = categories,
            initialCategoryId = initialCategoryId ?: savedAppSettingsCatId,
            preserveNavigation = preserveNavigation
        )
    }

    private fun applyLanguageInPlace() {
        val reopenAppSettings = isAppSettingsOpen
        if (reopenAppSettings && ::appSettingsPage.isInitialized) {
            savedAppSettingsCatId = appSettingsPage.selectedCategoryId
            savedAppSettingsSubPageId = appSettingsPage.currentSubPageId
        }
        closeAllMonitorSettings()
        buildUi()
        devModeObserver = XrDeveloperModeHelper.registerSettingsObserver(this) {
            if (!XrDeveloperModeHelper.isDeveloperOptionsEnabled(this)) {
                if (PcKeyboardBridge.isRunning) {
                    PcKeyboardBridge.stop(restoreKeyboard = true, context = this)
                } else {
                    PcKeyboardBridge.ensureRestoredIfInactive(this)
                }
            }
            updatePcKbControlUi()
            if (::initialSetupOverlay.isInitialized && initialSetupOverlay.visibility == View.VISIBLE) {
                initialSetupOverlay.refreshState(advanceIfPageCompleted = true)
            }
            if (isAppSettingsOpen) {
                rebuildAppSettingsPage(preserveNavigation = true)
            }
        }
        if (!prefs.getBoolean("initial_setup_v1_completed", false)) {
            openInitialSetupWizard(0)
        }
        updateAudioControlUi()
        updatePcKbControlUi()
        refreshAppUpdateAvailability()
        if (::initialSetupOverlay.isInitialized && initialSetupOverlay.visibility == View.VISIBLE) {
            initialSetupOverlay.refreshState(advanceIfPageCompleted = false)
        }
        lastDisplayState?.let { updateDisplayControlUi(it) }
        val connected = lastConnectedIp.isNotEmpty() && currentHost != null
        updateHostSelectorUi(connected)
        val s = AppI18n.s(this)
        val src = lastSources
        if (src != null && lastConnectedIp.isNotEmpty()) {
            renderSources(lastConnectedIp, src)
            updateBulkMonitorButton()
            val h = currentHost
            val st = lastDisplayState
            val modeStr = if (st?.arOnlyMode == true) s.modeShortArOnly else s.modeShortNormal
            if (h != null) {
                statusText.text = AppI18n.fmt(
                    s.connectedSummaryFmt,
                    h.name,
                    AppI18n.localizeVia(s, h.via),
                    modeStr,
                    src.monitors.size,
                    src.windows.size
                )
            }
        } else {
            statusText.text = if (isOnboardingShown) s.notConnectedHint else s.searchingHosts
        }
        displayCanvas.invalidate()
        if (reopenAppSettings) {
            isAppSettingsOpen = true
            appSettingsPage.rootLayout.visibility = View.VISIBLE
            appSettingsPage.rootLayout.bringToFront()
        }
        if (isInitialSetupOpen && ::initialSetupOverlay.isInitialized) {
            initialSetupOverlay.showWizard(savedInitialSetupPage)
        }
    }

    private fun updateHostSelectorUi(connected: Boolean) {
        isCurrentHostConnected = connected
        if (connected) {
            isInitialHostSearching = false
        }
        updateHostTabsUi()
    }

    private fun upsertOnlineHost(host: DiscoveredHost) {
        val list = discoveredHosts.toMutableList()
        val idx = list.indexOfFirst { it.hostId == host.hostId }
        if (idx >= 0) {
            list[idx] = host
        } else {
            list.add(host)
        }
        discoveredHosts = list
        isInitialHostSearching = false
        updateHostTabsUi()
    }

    private fun pickFallbackOnlinePairedHost(excludeHostId: String = ""): DiscoveredHost? {
        val candidates = discoveredHosts.filter {
            it.hostId.isNotEmpty() &&
                it.hostId != excludeHostId &&
                !HostStore.findToken(prefs, it).isNullOrEmpty()
        }
        if (candidates.isEmpty()) return null
        return candidates.firstOrNull {
            StreamWindowRegistry.openCountForHost(it.hostId) > 0 ||
                AudioBridge.isActiveForHost(it.hostId)
        } ?: candidates.first()
    }

    private fun refreshOnlineHostsQuietly(
        includeSubnetSweep: Boolean = false,
        unicastSavedOnly: Boolean = false,
    ) {
        if (!onlineScanInFlight.compareAndSet(false, true)) return
        scope.launch {
            try {
                val allSaved = HostStore.loadAll(prefs)
                val found = if (unicastSavedOnly && allSaved.isNotEmpty()) {
                    HostDiscovery.probeSavedHostsOnly(allSaved)
                } else {
                    HostDiscovery.discoverAll(
                        this@LauncherActivity,
                        allSaved,
                        includeSubnetSweepFallback = includeSubnetSweep
                    )
                }
                discoveredHosts = found
                isInitialHostSearching = false
                updateHostTabsUi()
                if (!isManuallyDisconnectedStandby && !isCurrentHostConnected) {
                    val autoNext = pickFallbackOnlinePairedHost()
                    if (autoNext != null) {
                        connectToHost(autoNext)
                    }
                }
                if (isAppSettingsOpen) {
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
            } catch (_: Exception) {
            } finally {
                onlineScanInFlight.set(false)
            }
        }
    }

    private fun makeReloadCircleButton(desc: String, onClick: () -> Unit): View = object : View(this) {
        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#17191F")
            style = Paint.Style.FILL
        }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#2C303A")
            style = Paint.Style.STROKE
            strokeWidth = dp(1).toFloat()
        }
        private val iconPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#CBD5E1")
            style = Paint.Style.STROKE
            strokeWidth = dp(1.7f.roundToInt()).coerceAtLeast(3).toFloat() * 0.7f
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
        }
        private val arrowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#CBD5E1")
            style = Paint.Style.FILL
        }
        private val arcRect = RectF()
        private val arrowPath = Path()

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 0f || h <= 0f) return
            val cx = w * 0.5f
            val cy = h * 0.5f
            val rad = minOf(w, h) * 0.46f
            canvas.drawCircle(cx, cy, rad, bgPaint)
            canvas.drawCircle(cx, cy, rad, borderPaint)

            val rIcon = minOf(w, h) * 0.24f
            arcRect.set(cx - rIcon, cy - rIcon, cx + rIcon, cy + rIcon)
            iconPaint.strokeWidth = rIcon * 0.25f
            canvas.drawArc(arcRect, -40f, 285f, false, iconPaint)

            // Small arrowhead at the -40 deg tip
            val tipRad = Math.toRadians(-38.0)
            val tx = cx + (kotlin.math.cos(tipRad) * rIcon).toFloat()
            val ty = cy + (kotlin.math.sin(tipRad) * rIcon).toFloat()
            val aw = rIcon * 0.46f
            arrowPath.reset()
            arrowPath.moveTo(tx + aw * 0.25f, ty + aw * 0.35f)
            arrowPath.lineTo(tx - aw * 0.65f, ty + aw * 0.10f)
            arrowPath.lineTo(tx + aw * 0.15f, ty - aw * 0.72f)
            arrowPath.close()
            canvas.drawPath(arrowPath, arrowPaint)
        }
    }.apply {
        contentDescription = desc
        isClickable = true
        isFocusable = true
        setOnClickListener { onClick() }
    }

    private fun createTabTransportIconView(kind: TabTransportKind, colorHex: String): View =
        object : View(this) {
            private val strokeW = TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, 1.5f, resources.displayMetrics
            )
            private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(colorHex)
                style = Paint.Style.STROKE
                strokeWidth = strokeW
                strokeCap = Paint.Cap.ROUND
                strokeJoin = Paint.Join.ROUND
            }
            private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(colorHex)
                style = Paint.Style.FILL
            }
            private val arcRect = RectF()
            private val plugRect = RectF()

            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                val w = width.toFloat()
                val h = height.toFloat()
                if (w <= 0f || h <= 0f) return
                val cx = w * 0.5f
                when (kind) {
                    TabTransportKind.USB -> {
                        val pxOffset = w * 0.14f
                        canvas.drawLine(cx - pxOffset, h * 0.10f, cx - pxOffset, h * 0.31f, strokePaint)
                        canvas.drawLine(cx + pxOffset, h * 0.10f, cx + pxOffset, h * 0.31f, strokePaint)
                        plugRect.set(cx - w * 0.28f, h * 0.31f, cx + w * 0.28f, h * 0.66f)
                        val r = dp(2).toFloat()
                        canvas.drawRoundRect(plugRect, r, r, strokePaint)
                        canvas.drawLine(cx, h * 0.66f, cx, h * 0.92f, strokePaint)
                    }
                    TabTransportKind.WIFI -> {
                        val baseY = h * 0.79f
                        canvas.drawCircle(cx, baseY, w * 0.095f, fillPaint)
                        val r1 = w * 0.26f
                        arcRect.set(cx - r1, baseY - r1, cx + r1, baseY + r1)
                        canvas.drawArc(arcRect, -135f, 90f, false, strokePaint)
                        val r2 = w * 0.44f
                        arcRect.set(cx - r2, baseY - r2, cx + r2, baseY + r2)
                        canvas.drawArc(arcRect, -135f, 90f, false, strokePaint)
                    }
                    TabTransportKind.NONE -> {}
                }
            }
        }.apply {
            layoutParams = LinearLayout.LayoutParams(dp(15), dp(15)).apply {
                rightMargin = dp(7)
            }
        }

    private fun createBrowserTabView(
        labelText: String,
        transportKind: TabTransportKind,
        iconColorHex: String,
        isActive: Boolean,
        isClickableTab: Boolean,
        onDisconnect: (() -> Unit)? = null,
        onClick: () -> Unit
    ): View {
        val flarePx = dp(6).toFloat()
        val topRadiusPx = dp(if (isActive) 10 else 8).toFloat()
        val tabStrokePx = TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_DIP,
            if (isActive) 1.1f else 1.0f,
            resources.displayMetrics
        )
        val tabInsetX = dp(2).toFloat()

        var closeBtnRef: View? = null
        var closeBtnHovered = false

        val container = object : LinearLayout(this) {
            private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(if (isActive) TAB_DECK_BG else TAB_INACTIVE_BG)
                style = Paint.Style.FILL
            }
            private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(if (isActive) TAB_ACTIVE_BORDER else TAB_INACTIVE_BORDER)
                style = Paint.Style.STROKE
                strokeWidth = tabStrokePx
            }
            private val fillPath = Path()
            private val strokePath = Path()

            override fun dispatchGenericMotionEvent(ev: MotionEvent): Boolean {
                val cb = closeBtnRef
                if (cb != null && onDisconnect != null) {
                    when (ev.actionMasked) {
                        MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                            if (cb.alpha != 1f) {
                                cb.alpha = 1f
                                cb.isClickable = true
                            }
                            val overClose = ev.x >= cb.left - dp(2) && ev.x <= cb.right + dp(4) &&
                                ev.y >= cb.top - dp(4) && ev.y <= cb.bottom + dp(4)
                            if (overClose != closeBtnHovered) {
                                closeBtnHovered = overClose
                                cb.invalidate()
                            }
                        }
                        MotionEvent.ACTION_HOVER_EXIT -> {
                            val outside = ev.x < 0f || ev.x >= width.toFloat() || ev.y < 0f || ev.y >= height.toFloat()
                            if (outside) {
                                cb.alpha = 0f
                                cb.isClickable = false
                                if (closeBtnHovered) {
                                    closeBtnHovered = false
                                    cb.invalidate()
                                }
                            }
                        }
                    }
                }
                return super.dispatchGenericMotionEvent(ev)
            }

            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                val w = width.toFloat()
                val h = height.toFloat()
                if (w <= flarePx * 2f + 4f || h <= 4f) return

                if (isActive) {
                    val f = flarePx
                    val tr = topRadiusPx.coerceAtMost((w - f * 2f) * 0.35f)
                    val topY = tabStrokePx * 0.55f
                    val botY = h

                    fillPath.reset()
                    fillPath.moveTo(0f, botY)
                    fillPath.quadTo(f, botY, f, botY - f)
                    fillPath.lineTo(f, topY + tr)
                    fillPath.quadTo(f, topY, f + tr, topY)
                    fillPath.lineTo(w - f - tr, topY)
                    fillPath.quadTo(w - f, topY, w - f, topY + tr)
                    fillPath.lineTo(w - f, botY - f)
                    fillPath.quadTo(w - f, botY, w, botY)
                    fillPath.close()
                    canvas.drawPath(fillPath, fillPaint)

                    strokePath.reset()
                    strokePath.moveTo(0f, botY - tabStrokePx * 0.4f)
                    strokePath.quadTo(f, botY - tabStrokePx * 0.4f, f, botY - f)
                    strokePath.lineTo(f, topY + tr)
                    strokePath.quadTo(f, topY, f + tr, topY)
                    strokePath.lineTo(w - f - tr, topY)
                    strokePath.quadTo(w - f, topY, w - f, topY + tr)
                    strokePath.lineTo(w - f, botY - f)
                    strokePath.quadTo(w - f, botY - tabStrokePx * 0.4f, w, botY - tabStrokePx * 0.4f)
                    canvas.drawPath(strokePath, borderPaint)
                } else {
                    val l = tabInsetX
                    val r = w - tabInsetX
                    val topY = dp(4).toFloat()
                    val botY = h - tabStrokePx
                    val tr = topRadiusPx.coerceAtMost((r - l) * 0.35f)

                    fillPath.reset()
                    fillPath.moveTo(l, botY)
                    fillPath.lineTo(l, topY + tr)
                    fillPath.quadTo(l, topY, l + tr, topY)
                    fillPath.lineTo(r - tr, topY)
                    fillPath.quadTo(r, topY, r, topY + tr)
                    fillPath.lineTo(r, botY)
                    fillPath.close()
                    canvas.drawPath(fillPath, fillPaint)

                    strokePath.reset()
                    strokePath.moveTo(l, botY)
                    strokePath.lineTo(l, topY + tr)
                    strokePath.quadTo(l, topY, l + tr, topY)
                    strokePath.lineTo(r - tr, topY)
                    strokePath.quadTo(r, topY, r, topY + tr)
                    strokePath.lineTo(r, botY)
                    canvas.drawPath(strokePath, borderPaint)
                }
            }
        }.apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setWillNotDraw(false)
            minimumHeight = dp(38)
            val topPad = dp(if (isActive) 8 else 10)
            val botPad = dp(if (isActive) 8 else 7)
            val rightPad = if (onDisconnect != null) dp(10) else dp(15)
            setPadding(dp(15), topPad, rightPad, botPad)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
            if (isClickableTab) {
                isClickable = true
                isFocusable = true
                setOnClickListener { onClick() }
            }
        }

        if (transportKind != TabTransportKind.NONE) {
            container.addView(createTabTransportIconView(transportKind, iconColorHex))
        }

        container.addView(TextView(this).apply {
            text = labelText
            textSize = 13f
            setTypeface(null, if (isActive) Typeface.BOLD else Typeface.NORMAL)
            setTextColor(
                Color.parseColor(
                    if (isActive) "#F8FAFC" else MonochromeTokens.TEXT_SECONDARY
                )
            )
            maxLines = 1
        })

        if (onDisconnect != null) {
            val closeBtn = object : View(this) {
                private val circlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#33FFFFFF")
                    style = Paint.Style.FILL
                }
                private val xPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor(if (isActive) "#CBD5E1" else "#94A3B8")
                    style = Paint.Style.STROKE
                    strokeWidth = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 1.6f, resources.displayMetrics)
                    strokeCap = Paint.Cap.ROUND
                }
                override fun onDraw(canvas: Canvas) {
                    super.onDraw(canvas)
                    val w = width.toFloat()
                    val h = height.toFloat()
                    if (w <= 0f || h <= 0f) return
                    val cx = w * 0.5f
                    val cy = h * 0.5f
                    if (closeBtnHovered) {
                        canvas.drawCircle(cx, cy, minOf(w, h) * 0.44f, circlePaint)
                    }
                    val arm = minOf(w, h) * 0.22f
                    xPaint.color = Color.parseColor(
                        if (closeBtnHovered) "#FFFFFF" else if (isActive) "#CBD5E1" else "#94A3B8"
                    )
                    canvas.drawLine(cx - arm, cy - arm, cx + arm, cy + arm, xPaint)
                    canvas.drawLine(cx - arm, cy + arm, cx + arm, cy - arm, xPaint)
                }
            }.apply {
                alpha = 0f
                isClickable = false
                isFocusable = false
                contentDescription = "Disconnect"
                layoutParams = LinearLayout.LayoutParams(dp(20), dp(20)).apply {
                    leftMargin = dp(6)
                }
                setOnClickListener {
                    onDisconnect.invoke()
                }
            }
            closeBtnRef = closeBtn
            container.addView(closeBtn)
        }
        return container
    }

    private fun createPlusTabButton(desc: String, onTap: () -> Unit, onLongPress: () -> Unit): View =
        object : View(this) {
            private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor("#181B22")
                style = Paint.Style.FILL
            }
            private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor("#2E323C")
                style = Paint.Style.STROKE
                strokeWidth = dp(1).toFloat()
            }
            private val plusPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor("#E2E8F0")
                style = Paint.Style.STROKE
                strokeWidth = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 1.8f, resources.displayMetrics)
                strokeCap = Paint.Cap.ROUND
            }
            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                val w = width.toFloat()
                val h = height.toFloat()
                if (w <= 0f || h <= 0f) return
                val cx = w * 0.5f
                val cy = h * 0.5f
                val rad = minOf(w, h) * 0.45f
                canvas.drawCircle(cx, cy, rad, bgPaint)
                canvas.drawCircle(cx, cy, rad, borderPaint)
                val arm = minOf(w, h) * 0.21f
                canvas.drawLine(cx - arm, cy, cx + arm, cy, plusPaint)
                canvas.drawLine(cx, cy - arm, cx, cy + arm, plusPaint)
            }
        }.apply {
            contentDescription = desc
            isClickable = true
            isFocusable = true
            layoutParams = LinearLayout.LayoutParams(dp(30), dp(30)).apply {
                leftMargin = dp(4)
                bottomMargin = dp(4)
            }
            setOnClickListener { onTap() }
            setOnLongClickListener {
                onLongPress()
                true
            }
        }

    private fun updateHostTabsUi() {
        if (!::hostTabsScroll.isInitialized || !::hostTabsRow.isInitialized) return
        val s = AppI18n.s(this)
        val onlineMap = LinkedHashMap<String, DiscoveredHost>()
        for (d in discoveredHosts) {
            onlineMap[d.hostId] = d
        }
        val curH = currentHost
        val curKey = currentHostKey()
        if (curH != null && curKey.isNotEmpty() && isCurrentHostConnected) {
            onlineMap[curKey] = curH
        }
        for (k in onlineMap.keys) {
            if (k !in tabOrderKeys) tabOrderKeys.add(k)
        }
        val orderedHosts = tabOrderKeys.mapNotNull { onlineMap[it] }

        hostTabsScroll.visibility = View.VISIBLE
        hostTabsRow.removeAllViews()

        if (orderedHosts.isEmpty()) {
            val emptyLabel = if (isInitialHostSearching) s.pcSearchingBtn else s.noOnlinePcTab
            hostTabsRow.addView(
                createBrowserTabView(
                    labelText = emptyLabel,
                    transportKind = TabTransportKind.NONE,
                    iconColorHex = "#94A3B8",
                    isActive = false,
                    isClickableTab = false
                ) {}
            )
        } else {
            for (disc in orderedHosts) {
                val key = disc.hostId
                val paired = !HostStore.findToken(prefs, disc).isNullOrEmpty()
                val isCur = (curKey == key && isCurrentHostConnected)
                val openCnt = StreamWindowRegistry.openCountForHost(key)
                val hasMediaOrInput = AudioBridge.isActiveForHost(key) ||
                    (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForHost(key))
                val isSessionActivated = isCur || openCnt > 0 || hasMediaOrInput || (key in activatedSessionHostKeys)

                val labelText = buildString {
                    append(disc.name)
                    if (!paired) append(" [${s.tabUnpairedSuffix}]")
                    if (openCnt > 0) append(" ($openCnt)")
                    if (hasMediaOrInput) append(" •")
                }

                val iconColorHex = when {
                    isCur || openCnt > 0 || paired -> HostColorStore.colorHexForHost(this, key)
                    else -> "#94A3B8"
                }
                val transportKind = if (disc.isUsbWired) TabTransportKind.USB else TabTransportKind.WIFI

                hostTabsRow.addView(
                    createBrowserTabView(
                        labelText = labelText,
                        transportKind = transportKind,
                        iconColorHex = iconColorHex,
                        isActive = isCur,
                        isClickableTab = !isCur,
                        onDisconnect = if (isSessionActivated) ({ disconnectHostTab(disc) }) else null
                    ) {
                        connectToHost(disc)
                    }
                )
            }
        }

        if (::displayCanvas.isInitialized && curKey.isNotEmpty()) {
            displayCanvas.setHostAccentColor(HostColorStore.colorIntForHost(this, curKey))
        }

        hostTabsRow.addView(
            createPlusTabButton(
                desc = s.qrPairBtn,
                onTap = { launchQrScanner() },
                onLongPress = { showHostPickerDialog(autoRescan = true) }
            )
        )
    }

    private fun maybeAutoCheckOlderHostUpdate() {
        if (isHostUpdatePolling || hostUpdateStatus.updateAvailable) return
        if (hostUpdateStatus.state == "checking" ||
            hostUpdateStatus.state == "downloading" ||
            hostUpdateStatus.state == "verifying" ||
            hostUpdateStatus.state == "installing"
        ) return
        val h = currentHost ?: return
        val tok = currentToken() ?: return
        val hostVer = hostUpdateStatus.version.ifEmpty { h.version }
        val appVer = installedAppVersionName()
        if (hostVer.isEmpty() || appVer.isEmpty()) return
        if (!Desk2XRProtocol.isNewerSemver(hostVer, appVer)) return

        val key = h.hostId.ifEmpty { h.ip }
        if (key.isEmpty()) return
        val now = System.currentTimeMillis()
        val lastMs = autoHostUpdateCheckMs[key] ?: 0L
        if (now - lastMs < 60_000L) return
        autoHostUpdateCheckMs[key] = now

        val snapIp = h.ip
        val snapPort = h.port
        scope.launch {
            try {
                val u = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.checkHostUpdate(snapIp, snapPort, tok)
                }
                val cur = currentHost
                val curKey = cur?.hostId?.ifEmpty { cur.ip } ?: ""
                if (!isHostUpdatePolling && curKey == key) {
                    hostUpdateStatus = u
                    updateHostUpdateBannerUi()
                }
            } catch (_: Exception) {
            }
        }
    }

    private fun updateHostUpdateBannerUi() {
        if (!::hostUpdateBanner.isInitialized) return
        maybeAutoCheckOlderHostUpdate()
        val s = AppI18n.s(this)
        val u = hostUpdateStatus
        val inProg = isHostUpdatePolling ||
            u.state == "downloading" || u.state == "verifying" || u.state == "installing"
        val show = u.updateAvailable || inProg || (u.state == "error" && u.error.isNotEmpty())
        if (!show) {
            hostUpdateBanner.visibility = View.GONE
        } else {
            hostUpdateBanner.visibility = View.VISIBLE
            val targetVer = u.latestVersion.ifEmpty { "?" }
            val curVer = u.version.ifEmpty { currentHost?.version ?: "?" }
            if (u.manualUpdateRequired && !inProg && u.state != "error") {
                hostUpdateBannerText.text = AppI18n.fmt(s.hostManualUpdateBannerFmt, targetVer, curVer)
                hostUpdateActionBtn.text = s.hostOpenOnPcBtn
                hostUpdateActionBtn.visibility = View.VISIBLE
                hostUpdateActionBtn.isEnabled = true
            } else {
                hostUpdateBannerText.text = when (u.state) {
                    "downloading" -> AppI18n.fmt(s.hostUpdateDownloadingFmt, targetVer, u.progress)
                    "verifying", "installing" -> s.hostUpdateInstallingMsg
                    "error" -> AppI18n.fmt(s.hostUpdateFailedFmt, u.error)
                    else -> AppI18n.fmt(s.hostUpdateBannerFmt, targetVer, curVer)
                }
                val canClick = u.updateAvailable && !inProg
                hostUpdateActionBtn.text = s.hostUpdateNowBtn
                hostUpdateActionBtn.visibility = if (canClick) View.VISIBLE else View.GONE
                hostUpdateActionBtn.isEnabled = canClick
            }
        }
        updateHostSetupBannerUi()
        updateAppUpdateBannerUi()
    }

    private fun updateHostSetupBannerUi() {
        if (!::hostSetupBanner.isInitialized) return
        val s = AppI18n.s(this)
        val u = hostUpdateStatus
        val hk = currentHostKey()
        val inProg = isHostUpdatePolling ||
            u.state == "downloading" || u.state == "verifying" || u.state == "installing"
        val issue = u.setupIssue
        if (currentHost == null ||
            isManuallyDisconnectedStandby ||
            hk.isEmpty() ||
            inProg ||
            issue.isEmpty() ||
            dismissedHostSetupIssues.contains("$hk:$issue")
        ) {
            currentHostSetupAction = ""
            hostSetupBanner.visibility = View.GONE
            return
        }
        when (issue) {
            "arm64_emulated" -> {
                hostSetupBannerText.text = s.hostSetupArm64Banner
                hostSetupActionBtn.text = s.hostSetupInstallArm64Btn
                currentHostSetupAction = "reinstall_setup"
            }
            "vdd_missing" -> {
                hostSetupBannerText.text = s.hostSetupVddMissingBanner
                hostSetupActionBtn.text = s.hostSetupInstallVddBtn
                currentHostSetupAction = "install_vdd"
            }
            "vdd_outdated" -> {
                val reqVer = u.requiredVddVersion.ifEmpty { "26.12.3" }
                val curVdd = u.vddVersion.ifEmpty { "?" }
                hostSetupBannerText.text = AppI18n.fmt(s.hostSetupVddOutdatedBannerFmt, reqVer, curVdd)
                hostSetupActionBtn.text = s.hostSetupInstallVddBtn
                currentHostSetupAction = "install_vdd"
            }
            "sys_service_mismatch" -> {
                hostSetupBannerText.text = s.hostSetupSysServiceBanner
                hostSetupActionBtn.text = s.hostSetupRepairServiceBtn
                currentHostSetupAction = "repair_service"
            }
            "adb_missing" -> {
                hostSetupBannerText.text = s.hostSetupAdbMissingBanner
                hostSetupActionBtn.text = s.hostOpenOnPcBtn
                currentHostSetupAction = "open_release_page"
            }
            else -> {
                currentHostSetupAction = ""
                hostSetupBanner.visibility = View.GONE
                return
            }
        }
        hostSetupBanner.visibility = View.VISIBLE
        hostSetupActionBtn.isEnabled = true
    }

    private fun isConnectedHostArm64(): Boolean =
        hostUpdateStatus.hostArch.equals("arm64", ignoreCase = true)

    private fun resurfaceVddSetupBanner() {
        val hk = currentHostKey()
        if (hk.isNotEmpty()) {
            dismissedHostSetupIssues.remove("$hk:vdd_missing")
            dismissedHostSetupIssues.remove("$hk:vdd_outdated")
        }
        updateHostSetupBannerUi()
    }

    private fun showVddRequiredToast(updateStatusBar: Boolean = false) {
        val s = AppI18n.s(this)
        val arm64 = isConnectedHostArm64()
        if (!arm64) {
            resurfaceVddSetupBanner()
        }
        val msg = if (arm64) s.vddArm64UnsupportedToast else s.vddRequiredForModeToast
        Toast.makeText(this, msg, Toast.LENGTH_LONG).show()
        if (updateStatusBar) {
            statusText.text = msg
        }
    }

    private fun showArOnlyVddFallbackDialog() {
        val s = AppI18n.s(this)
        val arm64 = isConnectedHostArm64()
        val cur = lastDisplayState
        if (!arm64) {
            resurfaceVddSetupBanner()
        }
        statusText.text = if (arm64) s.vddArm64UnsupportedToast else s.vddRequiredForModeToast
        val builder = MaterialAlertDialogBuilder(this)
            .setTitle(s.arOnlyFallbackDimDialogTitle)
            .setMessage(if (arm64) s.arOnlyFallbackDimArm64Body else s.arOnlyFallbackDimX64Body)
            .setNegativeButton(s.closeBtn, null)
        if (cur != null && cur.physicalActiveCount > 0 && !cur.physicalBlackout) {
            builder.setPositiveButton(s.arOnlyFallbackEnableDimBtn) { _, _ ->
                togglePhysicalBlackout()
            }
        }
        if (!arm64) {
            builder.setNeutralButton(s.hostSetupInstallVddBtn) { _, _ ->
                runRemoteHostSetupAction("install_vdd")
            }
        }
        builder.show()
    }

    private fun runRemoteHostSetupAction(action: String) {
        if (action == "reinstall_setup") {
            startRemoteHostUpdate(forceReinstallSetup = true)
            return
        }
        val h = currentHost ?: return
        val tok = currentToken() ?: return
        if (::hostSetupActionBtn.isInitialized) {
            hostSetupActionBtn.isEnabled = false
        }
        scope.launch {
            val uiS = AppI18n.s(this@LauncherActivity)
            try {
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.triggerHostSetupAction(h.ip, h.port, tok, action)
                }
                if (res.ok) {
                    Toast.makeText(this@LauncherActivity, uiS.hostSetupActionStartedToast, Toast.LENGTH_LONG).show()
                    if (action == "install_vdd" || action == "repair_service") {
                        delay(4000L)
                        val refreshed = withContext(Dispatchers.IO) {
                            Desk2XRProtocol.fetchHostInfo(h.ip, h.port, 1200, h.via)
                        }
                        if (refreshed != null && currentHost?.hostId == h.hostId) {
                            hostUpdateStatus = refreshed.updateStatus
                            updateHostUpdateBannerUi()
                        }
                    }
                } else {
                    Toast.makeText(
                        this@LauncherActivity,
                        AppI18n.fmt(uiS.hostSetupActionFailedFmt, res.error),
                        Toast.LENGTH_LONG
                    ).show()
                }
            } catch (e: Exception) {
                Toast.makeText(
                    this@LauncherActivity,
                    AppI18n.fmt(uiS.hostSetupActionFailedFmt, e.message ?: ""),
                    Toast.LENGTH_LONG
                ).show()
            } finally {
                if (::hostSetupActionBtn.isInitialized) {
                    hostSetupActionBtn.isEnabled = true
                }
            }
        }
    }

    private fun installedAppVersionName(): String {
        return try {
            packageManager.getPackageInfo(packageName, 0).versionName ?: ""
        } catch (_: Exception) {
            ""
        }
    }

    private fun isInstalledFromGooglePlay(): Boolean {
        return try {
            val src = packageManager.getInstallSourceInfo(packageName)
            src.installingPackageName == "com.android.vending" ||
                src.initiatingPackageName == "com.android.vending"
        } catch (_: Throwable) {
            false
        }
    }

    private fun resolveNewestKnownReleaseVer(): String {
        val candidates = listOf(
            hostUpdateStatus.latestVersion,
            hostUpdateStatus.version,
            currentHost?.version ?: "",
            githubLatestReleaseVer
        )
        var best = ""
        for (c in candidates) {
            if (Desk2XRProtocol.parseSemverTriple(c) == null) continue
            if (best.isEmpty() || Desk2XRProtocol.isNewerSemver(best, c)) {
                best = c.trim().removePrefix("v").removePrefix("V")
            }
        }
        return best
    }

    private fun refreshAppUpdateAvailability() {
        if (isInstalledFromGooglePlay()) {
            try {
                val mgr = appUpdateManager ?: AppUpdateManagerFactory.create(this).also {
                    appUpdateManager = it
                }
                mgr.appUpdateInfo.addOnSuccessListener { info ->
                    val avail = info.updateAvailability()
                    playAvailableUpdateInfo = if (
                        avail == UpdateAvailability.UPDATE_AVAILABLE ||
                        avail == UpdateAvailability.DEVELOPER_TRIGGERED_UPDATE_IN_PROGRESS
                    ) {
                        info
                    } else {
                        null
                    }
                    runOnUiThread { updateAppUpdateBannerUi() }
                }.addOnFailureListener {
                    playAvailableUpdateInfo = null
                    runOnUiThread { updateAppUpdateBannerUi() }
                }
            } catch (_: Throwable) {
                playAvailableUpdateInfo = null
                updateAppUpdateBannerUi()
            }
            return
        }

        val now = System.currentTimeMillis()
        if (now - lastGithubReleaseCheckMs > 30L * 60_000L) {
            lastGithubReleaseCheckMs = now
            scope.launch {
                val fetched = withContext(Dispatchers.IO) {
                    fetchGithubLatestReleaseVersion()
                }
                if (fetched.isNotEmpty()) {
                    githubLatestReleaseVer = fetched
                    updateAppUpdateBannerUi()
                }
            }
        }
    }

    private fun fetchGithubLatestReleaseVersion(): String {
        var conn: java.net.HttpURLConnection? = null
        return try {
            val url = java.net.URL("https://api.github.com/repos/Torch-Katsuragi/desk2xr/releases/latest")
            conn = (url.openConnection() as java.net.HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = 4000
                readTimeout = 4000
                setRequestProperty("Accept", "application/vnd.github+json")
                setRequestProperty("User-Agent", "Desk2XR-AndroidXR")
            }
            if (conn.responseCode != 200) return ""
            val body = conn.inputStream.bufferedReader(Charsets.UTF_8).use { it.readText() }
            val match = Regex("\"tag_name\"\\s*:\\s*\"([^\"]+)\"").find(body) ?: return ""
            val raw = match.groupValues[1].trim().removePrefix("v").removePrefix("V")
            if (Desk2XRProtocol.parseSemverTriple(raw) != null) raw else ""
        } catch (_: Throwable) {
            ""
        } finally {
            try {
                conn?.disconnect()
            } catch (_: Throwable) {
            }
        }
    }

    private fun openPlayStoreForAppUpdate() {
        val pkg = packageName
        try {
            startActivity(Intent(Intent.ACTION_VIEW, Uri.parse("market://details?id=$pkg")))
        } catch (_: Exception) {
            try {
                startActivity(Intent(Intent.ACTION_VIEW, Uri.parse("https://play.google.com/store/apps/details?id=$pkg")))
            } catch (_: Exception) {
            }
        }
    }

    private fun openGithubReleasesForAppUpdate() {
        try {
            startActivity(
                Intent(
                    Intent.ACTION_VIEW,
                    Uri.parse("https://github.com/Torch-Katsuragi/desk2xr/releases/latest")
                )
            )
        } catch (_: Exception) {
            Toast.makeText(this, AppI18n.s(this).browserOpenFailedToast, Toast.LENGTH_SHORT).show()
        }
    }

    private fun onAppUpdateActionClicked() {
        if (isInstalledFromGooglePlay()) {
            val mgr = appUpdateManager
            val info = playAvailableUpdateInfo
            if (mgr != null && info != null && info.isUpdateTypeAllowed(AppUpdateType.IMMEDIATE)) {
                try {
                    mgr.startUpdateFlowForResult(
                        info,
                        this,
                        AppUpdateOptions.defaultOptions(AppUpdateType.IMMEDIATE),
                        1009
                    )
                    return
                } catch (_: Throwable) {
                }
            }
            openPlayStoreForAppUpdate()
        } else {
            openGithubReleasesForAppUpdate()
        }
    }

    private fun onAppUpdateDismissClicked() {
        if (isInstalledFromGooglePlay()) {
            dismissedPlayUpdateVersionCode = playAvailableUpdateInfo?.availableVersionCode() ?: -1
        } else {
            dismissedAppUpdateVer = resolveNewestKnownReleaseVer()
        }
        updateAppUpdateBannerUi()
    }

    private fun updateAppUpdateBannerUi() {
        if (!::appUpdateBanner.isInitialized) return
        val s = AppI18n.s(this)
        val myVer = installedAppVersionName()
        if (isInstalledFromGooglePlay()) {
            val info = playAvailableUpdateInfo
            val show = info != null && info.availableVersionCode() != dismissedPlayUpdateVersionCode
            if (!show) {
                appUpdateBanner.visibility = View.GONE
                return
            }
            appUpdateBanner.visibility = View.VISIBLE
            appUpdateBannerText.text = AppI18n.fmt(s.appUpdatePlayBannerFmt, myVer.ifEmpty { "?" })
            appUpdateActionBtn.text = s.appUpdateOpenPlayBtn
            return
        }
        val newest = resolveNewestKnownReleaseVer()
        val show = myVer.isNotEmpty() &&
            newest.isNotEmpty() &&
            newest != dismissedAppUpdateVer &&
            Desk2XRProtocol.isNewerSemver(myVer, newest)
        if (!show) {
            appUpdateBanner.visibility = View.GONE
            return
        }
        appUpdateBanner.visibility = View.VISIBLE
        appUpdateBannerText.text = AppI18n.fmt(s.appUpdateBannerFmt, newest, myVer)
        appUpdateActionBtn.text = s.appUpdateOpenGithubBtn
    }

    private fun checkHostUpdateFromSettings() {
        val h = currentHost ?: return
        val tok = currentToken() ?: return
        scope.launch {
            val uiS = AppI18n.s(this@LauncherActivity)
            try {
                val u = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.checkHostUpdate(h.ip, h.port, tok)
                }
                hostUpdateStatus = u
                updateHostUpdateBannerUi()
                if (isAppSettingsOpen) {
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
                val verStr = if (u.version.isNotEmpty()) "v${u.version}" else "?"
                val msg = when {
                    u.updateAvailable -> AppI18n.fmt(uiS.hostUpdateBannerFmt, u.latestVersion, u.version)
                    u.state == "error" -> AppI18n.fmt(uiS.hostUpdateFailedFmt, u.error)
                    else -> AppI18n.fmt(uiS.hostUpdateUpToDateToastFmt, verStr)
                }
                Toast.makeText(this@LauncherActivity, msg, Toast.LENGTH_SHORT).show()
            } catch (e: Exception) {
                Toast.makeText(
                    this@LauncherActivity,
                    AppI18n.fmt(uiS.hostUpdateFailedFmt, e.message ?: ""),
                    Toast.LENGTH_SHORT
                ).show()
            }
        }
    }

    private fun startRemoteHostUpdate(forceReinstallSetup: Boolean = false) {
        val h = currentHost ?: return
        val tok = currentToken() ?: return
        if (isHostUpdatePolling) return
        val targetVer = hostUpdateStatus.latestVersion
        isHostUpdatePolling = true
        hostUpdateStatus = hostUpdateStatus.copy(state = "downloading", progress = 0, error = "")
        updateHostUpdateBannerUi()

        scope.launch {
            val uiS = AppI18n.s(this@LauncherActivity)
            try {
                val initRes = withContext(Dispatchers.IO) {
                    if (forceReinstallSetup) {
                        val actionRes = Desk2XRProtocol.triggerHostSetupAction(h.ip, h.port, tok, "reinstall_setup")
                        if (actionRes.ok) {
                            actionRes.updateStatus
                        } else {
                            actionRes.updateStatus.copy(
                                state = "error",
                                error = actionRes.error.ifEmpty { "reinstall_failed" }
                            )
                        }
                    } else {
                        Desk2XRProtocol.applyHostUpdate(h.ip, h.port, tok)
                    }
                }
                hostUpdateStatus = initRes
                updateHostUpdateBannerUi()
                if (initRes.state == "error") {
                    isHostUpdatePolling = false
                    Toast.makeText(
                        this@LauncherActivity,
                        AppI18n.fmt(uiS.hostUpdateFailedFmt, initRes.error),
                        Toast.LENGTH_LONG
                    ).show()
                    return@launch
                }

                var sawDrop = false
                var completedInfo: DiscoveredHost? = null
                val deadline = System.currentTimeMillis() + 90_000L
                while (isActive && System.currentTimeMillis() < deadline) {
                    delay(700L)
                    val info = withContext(Dispatchers.IO) {
                        Desk2XRProtocol.fetchHostInfo(h.ip, h.port, 900, h.via)
                    }
                    if (info == null) {
                        sawDrop = true
                        hostUpdateStatus = hostUpdateStatus.copy(state = "installing")
                        updateHostUpdateBannerUi()
                        continue
                    }
                    val u = info.updateStatus
                    if (!forceReinstallSetup && targetVer.isNotEmpty() && info.version == targetVer) {
                        completedInfo = info
                        break
                    }
                    if (sawDrop && u.state == "idle" && (forceReinstallSetup || !u.updateAvailable)) {
                        completedInfo = info
                        break
                    }
                    hostUpdateStatus = u
                    updateHostUpdateBannerUi()
                    if (u.state == "available" && u.error == "uac_cancelled") {
                        isHostUpdatePolling = false
                        updateHostUpdateBannerUi()
                        return@launch
                    }
                    if (u.state == "error") {
                        isHostUpdatePolling = false
                        updateHostUpdateBannerUi()
                        Toast.makeText(
                            this@LauncherActivity,
                            AppI18n.fmt(uiS.hostUpdateFailedFmt, u.error),
                            Toast.LENGTH_LONG
                        ).show()
                        return@launch
                    }
                }

                isHostUpdatePolling = false
                if (completedInfo != null) {
                    hostUpdateStatus = completedInfo.updateStatus
                    updateHostUpdateBannerUi()
                    Toast.makeText(
                        this@LauncherActivity,
                        AppI18n.fmt(
                            AppI18n.s(this@LauncherActivity).hostUpdateDoneToastFmt,
                            completedInfo.version.ifEmpty { targetVer }
                        ),
                        Toast.LENGTH_LONG
                    ).show()
                    connectToHost(completedInfo)
                } else {
                    updateHostUpdateBannerUi()
                }
            } catch (e: Exception) {
                isHostUpdatePolling = false
                hostUpdateStatus = hostUpdateStatus.copy(state = "error", error = e.message ?: "")
                updateHostUpdateBannerUi()
            }
        }
    }

    private fun refreshOrAutoConnect() {
        val h = currentHost
        if (h != null) {
            connectToHost(h)
            refreshOnlineHostsQuietly(includeSubnetSweep = true)
        } else {
            autoDiscoverAndLoad()
        }
    }

    private fun autoDiscoverAndLoad() {
        val s = AppI18n.s(this)
        HostStore.migrateLegacyPrefs(prefs)
        isInitialHostSearching = true
        updateHostTabsUi()
        statusText.text = s.searchingHosts
        scope.launch {
            val lastSaved = HostStore.getLastHost(prefs)
            if (lastSaved != null && !lastSaved.token.isNullOrEmpty()) {
                val fastHost = HostDiscovery.probeSavedHostFast(lastSaved, 650)
                if (fastHost != null) {
                    HostStore.upsertHost(prefs, fastHost, lastSaved.token, setAsLast = true)
                    upsertOnlineHost(fastHost)
                    connectToHost(fastHost)
                    refreshOnlineHostsQuietly(includeSubnetSweep = false)
                    return@launch
                }
            }

            val allSaved = HostStore.loadAll(prefs)
            val found = HostDiscovery.discoverAll(this@LauncherActivity, allSaved, includeSubnetSweepFallback = true)
            discoveredHosts = found
            isInitialHostSearching = false

            val st = AppI18n.s(this@LauncherActivity)
            if (found.isEmpty()) {
                updateHostSelectorUi(connected = false)
                showOnboardingCard(true)
                statusText.text = st.notConnectedHint
                return@launch
            }

            val pairedMatch = found.firstOrNull { !HostStore.findToken(prefs, it).isNullOrEmpty() }
            if (pairedMatch != null) {
                connectToHost(pairedMatch)
                return@launch
            }

            updateHostSelectorUi(connected = false)
            showOnboardingCard(true)
            if (found.size == 1) {
                val only = found.first()
                currentHost = only
                statusText.text = AppI18n.fmt(st.unpairedSingleFmt, only.name)
            } else {
                statusText.text = AppI18n.fmt(st.unpairedMultiFmt, found.size)
            }
        }
    }

    private fun disconnectHostTab(disc: DiscoveredHost) {
        val key = disc.hostId.ifEmpty { disc.ip }
        val wasCurrent = (currentHostKey() == key && isCurrentHostConnected)
        val tok = HostStore.findToken(prefs, disc) ?: (if (wasCurrent) currentToken() else null)
        val targetIp = (if (wasCurrent) currentHost?.ip else null)?.ifEmpty { disc.ip } ?: disc.ip

        activatedSessionHostKeys.remove(key)
        autoKbAttemptedTransportIsUsb.remove(key)
        if (wasCurrent) {
            closeAllMonitorSettings()
        }
        StreamWindowRegistry.closeAllForHost(this, key)
        AudioBridge.updatePrimaryMonitorForHost(key, null)
        if (AudioBridge.isActiveForHost(key)) {
            prefs.edit().putBoolean("speaker_on_$key", false).putBoolean("speaker_on", false).apply()
            AudioBridge.stopHost(key)
        }
        if (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForHost(key)) {
            PcKeyboardBridge.stop(restoreKeyboard = true)
        }

        if (wasCurrent) {
            isManuallyDisconnectedStandby = true
            isCurrentHostConnected = false
            currentHost = null
            lastConnectedIp = ""
            lastMonitors = emptyList()
            lastSources = null
            lastDisplayState = null
            hostUpdateStatus = HostUpdateStatus()
            updateHostUpdateBannerUi()
            displayCanvas.clearThumbnails()
            displayCanvas.setState(emptyList(), emptySet(), Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
            sourcesContainer.removeAllViews()
            val s = AppI18n.s(this)
            appWindowsToggleBtn.text = AppI18n.fmt(s.appWindowsToggleFmt, 0, if (isAppWindowsExpanded) "▴" else "▾")
            updateDisplayControlUi(
                DisplayState(vddAvailable = false, arOnlyMode = false, virtualCount = 0, physicalActiveCount = 1)
            )
            updateBulkMonitorButton()
            updateAudioControlUi()
            updatePcKbControlUi()
            val isJa = AppI18n.resolvedCode(this) == "ja"
            statusText.text = if (isJa) {
                "${disc.name} との接続を終了しました — 上のPCタブを選択すると接続します"
            } else {
                "Disconnected from ${disc.name} — select a PC tab above to connect"
            }
        }
        updateHostTabsUi()

        if (!tok.isNullOrEmpty() && targetIp.isNotEmpty()) {
            scope.launch(Dispatchers.IO) {
                try {
                    Desk2XRProtocol.disconnectHostSession(targetIp, disc.port, tok)
                } catch (_: Exception) {
                }
            }
        }
    }

    private fun connectToHost(host: DiscoveredHost) {
        isManuallyDisconnectedStandby = false
        val prevConnectedHost = if (isCurrentHostConnected) currentHost else null
        val prevHostKey = currentHostKey()
        currentHost = host
        val token = HostStore.findToken(prefs, host)
        if (token.isNullOrEmpty()) {
            updateHostSelectorUi(connected = false)
            promptForPin(host)
            return
        }

        statusText.text = AppI18n.fmt(AppI18n.s(this).connectingToFmt, host.name)
        scope.launch {
            try {
                var activeHost = host
                var activeToken = token
                val (res, st, pingUpd) = withContext(Dispatchers.IO) {
                    try {
                        val s = Desk2XRProtocol.fetchSources(activeHost.ip, activeHost.port, activeToken)
                        val d = try {
                            Desk2XRProtocol.fetchDisplayState(activeHost.ip, activeHost.port, activeToken)
                        } catch (_: Exception) {
                            null
                        }
                        val u = try {
                            Desk2XRProtocol.pingHost(activeHost.ip, activeHost.port, activeToken)
                        } catch (_: Exception) {
                            activeHost.updateStatus
                        }
                        Triple(s, d, u)
                    } catch (firstErr: Exception) {
                        val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == activeHost.hostId }
                        val altHost = if (saved != null) HostDiscovery.probeSavedHostFast(saved, 900) else null
                        if (altHost != null) {
                            val altTok = HostStore.findTokenByIdOrIp(prefs, altHost.hostId, altHost.ip, saved?.addresses ?: emptyList()) ?: activeToken
                            activeHost = altHost
                            activeToken = altTok
                            val s = Desk2XRProtocol.fetchSources(activeHost.ip, activeHost.port, activeToken)
                            val d = try {
                                Desk2XRProtocol.fetchDisplayState(activeHost.ip, activeHost.port, activeToken)
                            } catch (_: Exception) {
                                null
                            }
                            val u = try {
                                Desk2XRProtocol.pingHost(activeHost.ip, activeHost.port, activeToken)
                            } catch (_: Exception) {
                                activeHost.updateStatus
                            }
                            Triple(s, d, u)
                        } else {
                            throw firstErr
                        }
                    }
                }
                val activeHostKey = activeHost.hostId.ifEmpty { activeHost.ip }
                selectedCodec = resolveCodecForHost(activeHostKey, activeHost.recommendedCodec)
                var finalRes = res
                var finalSt = st
                var didAutoRestore = false
                if (finalSt != null && finalSt.vddAvailable && !isBusyTopology &&
                    activeHostKey !in restoringHostKeys &&
                    HostDisplayProfileStore.isAutoRestoreEnabled(this@LauncherActivity, activeHostKey)
                ) {
                    val prof = HostDisplayProfileStore.load(this@LauncherActivity, activeHostKey)
                    if (prof != null && HostDisplayProfileStore.needsRestore(prof, finalSt, finalRes.monitors)) {
                        restoringHostKeys.add(activeHostKey)
                        isBusyTopology = true
                        statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).restoringSavedProfileFmt, activeHost.name)
                        try {
                            val (rRes, rSt) = withContext(Dispatchers.IO) {
                                HostDisplayProfileStore.applyProfileToHost(
                                    this@LauncherActivity,
                                    activeHost.ip,
                                    activeHost.port,
                                    activeToken ?: "",
                                    prof,
                                    finalSt!!,
                                    finalRes.monitors
                                )
                            }
                            finalRes = rRes
                            finalSt = rSt
                            didAutoRestore = true
                        } catch (_: Exception) {
                        } finally {
                            isBusyTopology = false
                            restoringHostKeys.remove(activeHostKey)
                        }
                    }
                }

                currentHost = activeHost
                activatedSessionHostKeys.add(activeHostKey)
                HostStore.upsertHost(prefs, activeHost, activeToken, setAsLast = true)
                upsertOnlineHost(activeHost)
                lastMonitors = finalRes.monitors
                lastSources = finalRes
                lastConnectedIp = activeHost.ip
                lastSourcesSyncMs = System.currentTimeMillis()
                AudioBridge.updatePrimaryMonitorForHost(
                    activeHostKey,
                    finalRes.monitors.firstOrNull { it.isPrimary }?.id
                )
                currentHostVolumePercent(activeHostKey)
                val activeOtherAudio = AudioBridge.isActiveForOtherHost(activeHostKey)
                val savedHostSpk = if (prefs.contains("speaker_on_$activeHostKey")) {
                    prefs.getBoolean("speaker_on_$activeHostKey", false)
                } else {
                    !activeOtherAudio && prefs.getBoolean("speaker_on", false)
                }
                val wantSpk = AudioBridge.isSpeakerOn(activeHostKey) || savedHostSpk || (finalSt?.arOnlyMode == true)
                val curMic = AudioBridge.isMicOn(activeHostKey)
                if (wantSpk) {
                    prefs.edit().putBoolean("speaker_on_$activeHostKey", true).putBoolean("speaker_on", true).apply()
                }
                if (wantSpk || curMic) {
                    AudioBridge.updateConfig(
                        activeHost.ip, activeHost.port, activeToken ?: "",
                        wantSpk, curMic, AudioBridge.mutePcOn,
                        context = this@LauncherActivity, hostId = activeHostKey,
                        hostName = activeHost.name
                    )
                }
                if (!activeToken.isNullOrEmpty()) {
                    maybeAutoRestorePcKbForHost(activeHost, activeToken)
                }
                showOnboardingCard(false)
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, currentHostKey(), finalRes)
                if (didAutoRestore && finalSt?.arOnlyMode == true && StreamWindowRegistry.openMonitorCountForHost(activeHostKey) == 0) {
                    openMonitorBatch(activeHost.ip, activeHostKey, finalRes.monitors.filter { it.isVirtual }, finalRes.monitors)
                }
                if (finalSt != null) {
                    lastDisplayState = finalSt
                    updateDisplayControlUi(finalSt)
                }
                syncSettingsCoordinatorSnapshot()
                if (!isHostUpdatePolling && (pingUpd.version.isNotEmpty() || pingUpd.updateAvailable)) {
                    hostUpdateStatus = pingUpd
                    updateHostUpdateBannerUi()
                }
                if (activeHostKey != prevHostKey) {
                    displayCanvas.clearThumbnails()
                }
                renderSources(activeHost.ip, finalRes)
                updateBulkMonitorButton()
                updateHostSelectorUi(connected = true)
                updateAudioControlUi()
                updatePcKbControlUi()
                refreshToggleStates()
                refreshThumbnailsNow()
                val uiStr = AppI18n.s(this@LauncherActivity)
                val modeStr = if (finalSt?.arOnlyMode == true) uiStr.modeShortArOnly else uiStr.modeShortNormal
                statusText.text = AppI18n.fmt(
                    uiStr.connectedSummaryFmt,
                    activeHost.name,
                    AppI18n.localizeVia(uiStr, activeHost.via),
                    modeStr,
                    finalRes.monitors.size,
                    finalRes.windows.size
                )
            } catch (_: SecurityException) {
                HostStore.clearToken(prefs, host)
                updateHostSelectorUi(connected = false)
                promptForPin(host)
            } catch (e: Exception) {
                discoveredHosts = discoveredHosts.filterNot { it.hostId == host.hostId }
                val fallback = if (
                    prevConnectedHost != null &&
                    prevConnectedHost.hostId != host.hostId &&
                    discoveredHosts.any { it.hostId == prevConnectedHost.hostId }
                ) {
                    prevConnectedHost
                } else {
                    pickFallbackOnlinePairedHost(host.hostId)
                }
                val errMsg = AppI18n.fmt(AppI18n.s(this@LauncherActivity).connectErrorFmt, host.name, e.message ?: "")
                if (!isManuallyDisconnectedStandby && fallback != null) {
                    Toast.makeText(this@LauncherActivity, errMsg, Toast.LENGTH_SHORT).show()
                    connectToHost(fallback)
                } else {
                    lastMonitors = emptyList()
                    lastSources = null
                    displayCanvas.clearThumbnails()
                    displayCanvas.setState(emptyList(), emptySet(), Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
                    sourcesContainer.removeAllViews()
                    updateHostSelectorUi(connected = false)
                    refreshOnlineHostsQuietly(includeSubnetSweep = false)
                    showOnboardingCard(true)
                    statusText.text = errMsg
                }
            }
        }
    }

    private fun showHostPickerDialog(autoRescan: Boolean = true) {
        HostStore.migrateLegacyPrefs(prefs)
        val s = AppI18n.s(this)
        var dialogRef: androidx.appcompat.app.AlertDialog? = null
        var scanJob: Job? = null

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor(MonochromeTokens.BG_PANE_OPAQUE))
            setPadding(dp(18), dp(14), dp(18), dp(10))
        }

        val scanStatusView = TextView(this).apply {
            text = s.pcPickerScanningStatus
            textSize = 12.5f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            setPadding(0, 0, 0, dp(10))
        }
        root.addView(scanStatusView)

        val listScroll = ScrollView(this).apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                dp(340)
            )
        }
        val listContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        listScroll.addView(listContainer)
        root.addView(listScroll)

        lateinit var renderPickerLists: () -> Unit

        fun confirmForgetSavedHost(hostId: String, hostName: String, addresses: List<String>) {
            val uiS = AppI18n.s(this)
            MaterialAlertDialogBuilder(this)
                .setTitle(AppI18n.fmt(uiS.pcForgetConfirmTitleFmt, hostName))
                .setMessage(uiS.pcForgetConfirmMsg)
                .setPositiveButton(uiS.pcForgetBtn) { _, _ ->
                    HostStore.removeHost(prefs, hostId, addresses)
                    Toast.makeText(
                        this,
                        AppI18n.fmt(uiS.pcRemovedToastFmt, hostName),
                        Toast.LENGTH_SHORT
                    ).show()
                    updateHostTabsUi()
                    renderPickerLists()
                }
                .setNegativeButton(uiS.cancelBtn, null)
                .show()
        }

        fun addSectionHeader(label: String) {
            listContainer.addView(TextView(this).apply {
                text = label
                textSize = 11.5f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                setPadding(dp(2), dp(8), dp(2), dp(6))
            })
        }

        fun addHostRow(
            title: String,
            subtitle: String,
            isActiveHighlight: Boolean,
            dotColorHex: String,
            onForget: (() -> Unit)? = null,
            onSelect: () -> Unit
        ) {
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                background = GradientDrawable().apply {
                    setColor(
                        Color.parseColor(
                            if (isActiveHighlight) MonochromeTokens.SURFACE_CONTAINER_HIGH
                            else MonochromeTokens.SURFACE_CARD_OPAQUE
                        )
                    )
                    cornerRadius = dp(12).toFloat()
                    setStroke(
                        dp(1),
                        Color.parseColor(
                            if (isActiveHighlight) MonochromeTokens.ACCENT_LIGHT
                            else MonochromeTokens.BORDER_SUBTLE
                        )
                    )
                }
                setPadding(dp(12), dp(10), dp(10), dp(10))
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply { bottomMargin = dp(6) }
                setOnClickListener {
                    dialogRef?.dismiss()
                    onSelect()
                }
            }

            val dot = View(this).apply {
                background = GradientDrawable().apply {
                    shape = GradientDrawable.OVAL
                    setColor(Color.parseColor(dotColorHex))
                }
                layoutParams = LinearLayout.LayoutParams(dp(9), dp(9)).apply {
                    rightMargin = dp(10)
                }
            }
            row.addView(dot)

            val textCol = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
            textCol.addView(TextView(this).apply {
                text = title
                textSize = 14.5f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
            })
            textCol.addView(TextView(this).apply {
                text = subtitle
                textSize = 12f
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                maxLines = 2
                ellipsize = TextUtils.TruncateAt.END
            })
            row.addView(textCol)

            if (onForget != null) {
                row.addView(spacer(6))
                row.addView(
                    makeButton(
                        "✕",
                        MonochromeTokens.BG_PANE_OPAQUE,
                        Color.parseColor(MonochromeTokens.TEXT_SECONDARY),
                        cornerDp = 8,
                        strokeHex = MonochromeTokens.BORDER_SUBTLE
                    ) {
                        onForget()
                    }.apply {
                        minWidth = dp(34)
                        minimumWidth = dp(34)
                        setPadding(dp(8), dp(4), dp(8), dp(4))
                    }
                )
            }
            listContainer.addView(row)
        }

        renderPickerLists = {
            val uiS = AppI18n.s(this)
            listContainer.removeAllViews()

            data class PickerEntry(
                val key: String,
                val name: String,
                val disc: DiscoveredHost,
                val paired: Boolean,
                val isCur: Boolean,
                val openCnt: Int,
            )

            data class CandidateRowSpec(
                val recencyScore: Long,
                val title: String,
                val subtitle: String,
                val dotColorHex: String,
                val onForget: (() -> Unit)?,
                val onSelect: () -> Unit,
            )

            val savedList = HostStore.loadAll(prefs)
            val recencyRank = HashMap<String, Long>(savedList.size)
            savedList.forEachIndexed { idx, sh ->
                val score = if (sh.lastConnectedAtMs > 0L) sh.lastConnectedAtMs else (1_000_000L - idx)
                recencyRank[sh.hostId] = score
            }

            val merged = LinkedHashMap<String, PickerEntry>()
            for (d in discoveredHosts) {
                val paired = !HostStore.findToken(prefs, d).isNullOrEmpty()
                val isCur = currentHost?.hostId == d.hostId && (lastConnectedIp == d.ip || lastConnectedIp.isEmpty()) && isCurrentHostConnected
                val openCnt = StreamWindowRegistry.openCountForHost(d.hostId)
                merged[d.hostId] = PickerEntry(d.hostId, d.name, d, paired, isCur, openCnt)
            }

            val activeEntries = merged.values
                .filter { it.isCur || it.openCnt > 0 }
                .sortedByDescending { recencyRank[it.key] ?: 0L }
            val unpairedEntries = merged.values.filter { !it.isCur && it.openCnt == 0 && !it.paired }

            val pairedCandidates = ArrayList<CandidateRowSpec>()
            for (e in merged.values) {
                if (!e.isCur && e.openCnt == 0 && e.paired) {
                    val d = e.disc
                    val v = AppI18n.localizeVia(uiS, d.via)
                    val routeStr = if (d.ip.isNotEmpty()) "$v • ${d.ip}" else v
                    pairedCandidates.add(
                        CandidateRowSpec(
                            recencyScore = recencyRank[d.hostId] ?: 0L,
                            title = e.name,
                            subtitle = AppI18n.fmt(uiS.pcStatusOnlineReadyFmt, routeStr),
                            dotColorHex = HostColorStore.colorHexForHost(this, d.hostId.ifEmpty { d.ip }),
                            onForget = { confirmForgetSavedHost(d.hostId, d.name, d.addresses) },
                            onSelect = { connectToHost(d) },
                        )
                    )
                }
            }
            for (sh in savedList) {
                if (!sh.token.isNullOrEmpty() && !merged.containsKey(sh.hostId)) {
                    val lastAddr = sh.addresses.firstOrNull { !it.startsWith("100.") } ?: sh.addresses.firstOrNull() ?: "-"
                    pairedCandidates.add(
                        CandidateRowSpec(
                            recencyScore = recencyRank[sh.hostId] ?: 0L,
                            title = sh.name,
                            subtitle = AppI18n.fmt(uiS.pcStatusOfflineSavedFmt, lastAddr),
                            dotColorHex = "#64748B",
                            onForget = { confirmForgetSavedHost(sh.hostId, sh.name, sh.addresses) },
                            onSelect = { retrySavedHostFromPicker(sh) },
                        )
                    )
                }
            }
            pairedCandidates.sortByDescending { it.recencyScore }

            if (pairedCandidates.isNotEmpty()) {
                addSectionHeader(uiS.pcSecPaired)
                for (c in pairedCandidates) {
                    addHostRow(
                        title = c.title,
                        subtitle = c.subtitle,
                        isActiveHighlight = false,
                        dotColorHex = c.dotColorHex,
                        onForget = c.onForget,
                        onSelect = c.onSelect
                    )
                }
            }

            if (unpairedEntries.isNotEmpty()) {
                addSectionHeader(uiS.pcSecNearbyUnpaired)
                for (e in unpairedEntries) {
                    val d = e.disc
                    val v = AppI18n.localizeVia(uiS, d.via)
                    val routeStr = if (d.ip.isNotEmpty()) "$v • ${d.ip}" else v
                    addHostRow(
                        title = e.name,
                        subtitle = AppI18n.fmt(uiS.pcStatusUnpairedTapFmt, routeStr),
                        isActiveHighlight = false,
                        dotColorHex = "#FBBF24",
                        onForget = null
                    ) {
                        connectToHost(d)
                    }
                }
            }

            if (activeEntries.isNotEmpty()) {
                addSectionHeader(uiS.pcSecActive)
                for (e in activeEntries) {
                    val d = e.disc
                    val v = AppI18n.localizeVia(uiS, d.via)
                    val routeStr = if (d.ip.isNotEmpty()) "$v • ${d.ip}" else v
                    val statusParts = ArrayList<String>()
                    if (e.isCur) {
                        statusParts.add(AppI18n.fmt(uiS.pcStatusCurrentTargetFmt, routeStr))
                    } else {
                        statusParts.add(AppI18n.fmt(uiS.pcStatusOnlineReadyFmt, routeStr))
                    }
                    if (e.openCnt > 0) {
                        statusParts.add(AppI18n.fmt(uiS.pcStatusWindowsOpenFmt, e.openCnt))
                    }
                    addHostRow(
                        title = e.name,
                        subtitle = statusParts.joinToString("  |  "),
                        isActiveHighlight = e.isCur,
                        dotColorHex = HostColorStore.colorHexForHost(this, d.hostId.ifEmpty { d.ip }),
                        onForget = null
                    ) {
                        connectToHost(d)
                    }
                }
            }

            if (activeEntries.isEmpty() && pairedCandidates.isEmpty() && unpairedEntries.isEmpty()) {
                listContainer.addView(TextView(this).apply {
                    text = uiS.noHostFoundMsg
                    textSize = 13f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    setPadding(dp(4), dp(14), dp(4), dp(14))
                })
            }
        }

        fun runLiveScan() {
            val uiS = AppI18n.s(this)
            scanStatusView.text = uiS.pcPickerScanningStatus
            scanJob?.cancel()
            scanJob = scope.launch {
                val saved = HostStore.loadAll(prefs)
                discoveredHosts = HostDiscovery.discoverAll(
                    this@LauncherActivity,
                    saved,
                    includeSubnetSweepFallback = true
                )
                isInitialHostSearching = false
                updateHostTabsUi()
                scanStatusView.text = AppI18n.fmt(
                    AppI18n.s(this@LauncherActivity).pcPickerOnlineOnlyFmt,
                    discoveredHosts.size
                )
                renderPickerLists()
            }
        }

        val actionStrip = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(10), 0, 0)
        }
        actionStrip.addView(
            makeButton(
                s.qrScanPopupBtn,
                MonochromeTokens.ACCENT_LIGHT,
                Color.parseColor(MonochromeTokens.ON_ACCENT_DARK),
                cornerDp = 10
            ) {
                dialogRef?.dismiss()
                launchQrScanner()
            }.apply {
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
        )
        actionStrip.addView(spacer(6))
        actionStrip.addView(
            makeButton(
                s.rescanBtn,
                MonochromeTokens.SURFACE_CONTAINER_HIGH,
                Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                cornerDp = 10,
                strokeHex = MonochromeTokens.BORDER_SUBTLE
            ) {
                runLiveScan()
            }
        )
        actionStrip.addView(spacer(6))
        actionStrip.addView(
            makeButton(
                s.manualIpBtn,
                MonochromeTokens.SURFACE_CONTAINER_HIGH,
                Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                cornerDp = 10,
                strokeHex = MonochromeTokens.BORDER_SUBTLE
            ) {
                dialogRef?.dismiss()
                promptManualIpDialog()
            }
        )
        root.addView(actionStrip)

        renderPickerLists()

        val dlg = MaterialAlertDialogBuilder(this)
            .setTitle(s.selectPcTitle)
            .setView(root)
            .setPositiveButton(s.closeBtn, null)
            .create()
        dialogRef = dlg
        dlg.setOnDismissListener { scanJob?.cancel() }
        dlg.show()

        if (autoRescan || discoveredHosts.isEmpty()) {
            runLiveScan()
        } else {
            scanStatusView.text = AppI18n.fmt(s.pcPickerOnlineOnlyFmt, discoveredHosts.size)
            runLiveScan()
        }
    }

    private fun promptManualIpDialog() {
        val s = AppI18n.s(this)
        val ipInput = EditText(this).apply {
            hint = s.manualIpHint
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
            importantForAutofill = View.IMPORTANT_FOR_AUTOFILL_NO
        }
        MaterialAlertDialogBuilder(this)
            .setTitle(s.manualIpTitle)
            .setMessage(s.manualIpMsg)
            .setView(ipInput)
            .setPositiveButton(s.connectBtn) { _, _ ->
                val ip = ipInput.text.toString().trim()
                if (ip.isEmpty()) return@setPositiveButton
                if (!HostStore.isValidHostAddress(ip)) {
                    Toast.makeText(this, AppI18n.s(this).invalidIpFormatToast, Toast.LENGTH_SHORT).show()
                    return@setPositiveButton
                }
                statusText.text = AppI18n.fmt(AppI18n.s(this).checkingIpFmt, ip)
                scope.launch {
                    val info = withContext(Dispatchers.IO) {
                        Desk2XRProtocol.fetchHostInfo(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, 2500)
                    }
                    if (info != null) {
                        connectToHost(info)
                    } else {
                        statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).noResponseFromIpFmt, ip)
                    }
                }
            }
            .setNegativeButton(s.cancelBtn, null)
            .show()
    }

    private fun promptForPin(host: DiscoveredHost) {
        val s = AppI18n.s(this)
        val pinInput = EditText(this).apply {
            hint = s.pinHint
            inputType = InputType.TYPE_CLASS_NUMBER
            filters = arrayOf(InputFilter.LengthFilter(6))
        }
        MaterialAlertDialogBuilder(this)
            .setTitle(AppI18n.fmt(s.pairWithPcTitleFmt, host.name))
            .setMessage(s.pairPinMsg)
            .setView(pinInput)
            .setPositiveButton(s.pairBtn) { _, _ ->
                val pin = pinInput.text.toString().trim()
                scope.launch {
                    try {
                        val pr = withContext(Dispatchers.IO) {
                            Desk2XRProtocol.pair(host.ip, host.port, pin, Build.MODEL ?: "AndroidXR")
                        }
                        val updatedHost = host.copy(
                            hostId = pr.hostId,
                            name = pr.name,
                            addresses = (listOf(host.ip) + pr.addresses).distinct(),
                        )
                        HostStore.upsertHost(prefs, updatedHost, pr.token, setAsLast = true)
                        Toast.makeText(
                            this@LauncherActivity,
                            AppI18n.fmt(AppI18n.s(this@LauncherActivity).pairedToastFmt, pr.name),
                            Toast.LENGTH_SHORT
                        ).show()
                        connectToHost(updatedHost)
                    } catch (e: Exception) {
                        statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).pairFailedFmt, e.message ?: "")
                    }
                }
            }
            .setNegativeButton(s.cancelBtn, null)
            .show()
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        val s = AppI18n.s(this)
        if (requestCode == 1001 && grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
            applyAudioToggle(AudioBridge.isSpeakerOn(currentHostKey()), true, AudioBridge.mutePcOn)
        } else if (requestCode == 1001) {
            Toast.makeText(this, s.micPermDeniedToast, Toast.LENGTH_SHORT).show()
        } else if (requestCode == 1002 && grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
            QrScannerDialog(this, onManualIpRequested = { promptManualIpDialog() }) { payload ->
                pairWithQrPayload(payload)
            }.show()
        } else if (requestCode == 1002) {
            Toast.makeText(this, s.camPermRequiredToast, Toast.LENGTH_SHORT).show()
            promptManualIpDialog()
        } else if (requestCode == 1003) {
            if (ClipboardSyncCoordinator.hasMediaImagePermission(this)) {
                prefs.edit().putBoolean(ClipboardSyncCoordinator.PREF_AUTO_SYNC_SCREENSHOTS, true).apply()
                ClipboardSyncCoordinator.ensureScreenshotObserverRegistered(this)
                if (isAppSettingsOpen) {
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
            } else {
                Toast.makeText(this, s.xrScreenshotPermNeedAllowAllToast, Toast.LENGTH_LONG).show()
            }
        } else if (requestCode == 1004) {
            val granted = grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED
            if (::initialSetupOverlay.isInitialized) {
                initialSetupOverlay.refreshState(advanceIfPageCompleted = granted)
            }
        } else if (requestCode == 1005) {
            val granted = ClipboardSyncCoordinator.hasMediaImagePermission(this)
            if (granted) {
                prefs.edit()
                    .putBoolean(ClipboardSyncCoordinator.PREF_AUTO_SYNC_SCREENSHOTS, true)
                    .putBoolean("xr_screenshot_perm_prompted", true)
                    .apply()
                ClipboardSyncCoordinator.ensureScreenshotObserverRegistered(this)
            }
            if (::initialSetupOverlay.isInitialized) {
                initialSetupOverlay.refreshState(advanceIfPageCompleted = granted)
            }
        }
    }

    private fun openInitialSetupWizard(startPage: Int = 0) {
        if (!::initialSetupOverlay.isInitialized) return
        savedInitialSetupPage = startPage
        isInitialSetupOpen = true
        initialSetupOverlay.showWizard(startPage)
    }

    private fun completeInitialSetupWizard(launchQr: Boolean) {
        isInitialSetupOpen = false
        prefs.edit()
            .putBoolean("initial_setup_v1_completed", true)
            .putBoolean("xr_screenshot_perm_prompted", true)
            .apply()
        if (::initialSetupOverlay.isInitialized) {
            initialSetupOverlay.visibility = View.GONE
        }
        updatePcKbControlUi()
        if (launchQr) {
            launchQrScanner()
        }
    }

    private fun maybePromptScreenshotSyncPermission() {
        if (isFinishing || isDestroyed || isOnboardingShown || isInitialSetupOpen) return
        if (!prefs.getBoolean("initial_setup_v1_completed", false)) return
        if (!ClipboardSyncCoordinator.isAutoScreenshotSyncEnabled(this)) return
        if (ClipboardSyncCoordinator.hasMediaImagePermission(this)) return
        if (prefs.getBoolean("xr_screenshot_perm_prompted", false)) return
        prefs.edit().putBoolean("xr_screenshot_perm_prompted", true).apply()
        val s = AppI18n.s(this)
        MaterialAlertDialogBuilder(this)
            .setTitle(s.xrScreenshotPermDialogTitle)
            .setMessage(s.xrScreenshotPermDialogMsg)
            .setPositiveButton(s.xrScreenshotPermAllowBtn) { _, _ ->
                requestPermissions(arrayOf(ClipboardSyncCoordinator.mediaPermissionName()), 1003)
            }
            .setNegativeButton(s.xrScreenshotPermLaterBtn, null)
            .show()
    }

    private fun showOnboardingCard(show: Boolean) {
        isOnboardingShown = show
        if (::onboardingCard.isInitialized) {
            onboardingCard.visibility = if (show) View.VISIBLE else View.GONE
        }
    }

    private fun retrySavedHostFromPicker(sh: SavedHost) {
        val s = AppI18n.s(this)
        if (!isCurrentHostConnected) {
            statusText.text = AppI18n.fmt(s.tryingConnectFmt, sh.name)
        }
        scope.launch {
            val found = withContext(Dispatchers.IO) {
                HostDiscovery.probeSavedHostFast(sh, 1000)
            }
            if (found != null) {
                connectToHost(found)
            } else {
                val msg = AppI18n.fmt(AppI18n.s(this@LauncherActivity).connectFailedFmt, sh.name)
                if (!isCurrentHostConnected) {
                    statusText.text = msg
                } else {
                    Toast.makeText(this@LauncherActivity, msg, Toast.LENGTH_SHORT).show()
                }
            }
        }
    }

    private fun launchQrScanner() {
        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.CAMERA), 1002)
            return
        }
        QrScannerDialog(this, onManualIpRequested = { promptManualIpDialog() }) { payload ->
            pairWithQrPayload(payload)
        }.show()
    }

    private fun pairWithQrPayload(payload: QrPairPayload) {
        if (payload.recommendedCodec in listOf("av1", "hevc10", "hevc", "h264")) {
            selectedCodec = payload.recommendedCodec!!
            saveCodecPreference(payload.hostId, selectedCodec)
            syncSettingsCoordinatorSnapshot()
        }

        Log.i(
            "Desk2XR",
            "QR pair start: name=${payload.name}, id=${payload.hostId.ifEmpty { "<empty>" }}, ips=${payload.ips}, port=${payload.port}"
        )
        statusText.text = AppI18n.fmt(AppI18n.s(this).connectingFromQrFmt, payload.name)
        scope.launch {
            try {
                val cands = (listOf("127.0.0.1") + payload.ips).distinct()
                val reached = withContext(Dispatchers.IO) {
                    val found = ArrayList<DiscoveredHost>()
                    for (cand in cands) {
                        val info = Desk2XRProtocol.fetchHostInfo(cand, payload.port, 900)
                        if (info == null) {
                            Log.d("Desk2XR", "QR probe $cand:${payload.port} -> no response")
                            continue
                        }
                        val idMatches = if (payload.hostId.isNotEmpty()) {
                            info.hostId == payload.hostId
                        } else if (cand == "127.0.0.1") {
                            // Do not let another USB-tethered PC hijack QR pairing meant for a LAN PC
                            payload.ips.isEmpty() || info.addresses.any { it in payload.ips }
                        } else {
                            true
                        }
                        Log.i(
                            "Desk2XR",
                            "QR probe $cand -> host=${info.name} id=${info.hostId} addrs=${info.addresses} accepted=$idMatches"
                        )
                        if (idMatches) {
                            found.add(info)
                        }
                    }
                    found.minByOrNull { HostDiscovery.transportRank(it) }
                }

                val targetHost = reached ?: run {
                    val fallbackIp = payload.ips.firstOrNull()
                    if (fallbackIp.isNullOrEmpty()) {
                        Log.w("Desk2XR", "QR pair aborted: no reachable IP in payload")
                        statusText.text = AppI18n.s(this@LauncherActivity).qrIpUnreachableMsg
                        return@launch
                    }
                    Log.w("Desk2XR", "QR probe found no verified match; falling back to first QR IP $fallbackIp")
                    DiscoveredHost(
                        hostId = payload.hostId.ifEmpty { "ip:$fallbackIp" },
                        ip = fallbackIp,
                        name = payload.name,
                        port = payload.port,
                        addresses = payload.ips,
                    )
                }

                val useOtk = payload.otk.isNotEmpty()
                val secret = if (useOtk) payload.otk else payload.pin
                Log.i("Desk2XR", "QR pairing POST /api/pair to ${targetHost.ip}:${targetHost.port} (${targetHost.name})")
                val pr = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.pair(
                        targetHost.ip,
                        targetHost.port,
                        secret,
                        Build.MODEL ?: "AndroidXR",
                        isOneTimeKey = useOtk
                    )
                }
                val mergedAddrs = (listOf(targetHost.ip) + payload.ips + pr.addresses).distinct()
                val updatedHost = targetHost.copy(
                    hostId = pr.hostId,
                    name = pr.name,
                    addresses = mergedAddrs,
                )
                if (pr.recommendedCodec in listOf("av1", "hevc10", "hevc", "h264")) {
                    selectedCodec = pr.recommendedCodec!!
                    saveCodecPreference(updatedHost.hostId, selectedCodec)
                    syncSettingsCoordinatorSnapshot()
                }
                HostStore.upsertHost(prefs, updatedHost, pr.token, setAsLast = true)
                val uiS = AppI18n.s(this@LauncherActivity)
                if (pr.vddAvailable == false) {
                    Toast.makeText(
                        this@LauncherActivity,
                        uiS.pairedInstallVddToast,
                        Toast.LENGTH_LONG
                    ).show()
                }
                Toast.makeText(
                    this@LauncherActivity,
                    AppI18n.fmt(uiS.pairedToastFmt, pr.name),
                    Toast.LENGTH_SHORT
                ).show()
                connectToHost(updatedHost)
            } catch (e: Exception) {
                Log.w("Desk2XR", "QR pairing failed", e)
                statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).qrPairFailedFmt, e.message ?: "")
            }
        }
    }

    private fun applySavedProfileForCurrentHost() {
        val h = currentHost ?: return
        val ip = h.ip.ifEmpty { lastConnectedIp }
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty() || isBusyTopology) return
        val hKey = currentHostKey()
        val st = lastDisplayState
        val prof = HostDisplayProfileStore.load(this, hKey)
        val wantKb = HostDisplayProfileStore.isSavedKbShareEnabled(this, hKey)
        val canRestoreDisplay = (prof != null && st != null && st.vddAvailable)
        if (!canRestoreDisplay) {
            if (wantKb) {
                maybeAutoRestorePcKbForHost(h, token, forceRetry = true)
            }
            return
        }
        isBusyTopology = true
        restoringHostKeys.add(hKey)
        statusText.text = AppI18n.fmt(AppI18n.s(this).restoringSavedProfileFmt, h.name)
        scope.launch {
            try {
                val (rRes, rSt) = withContext(Dispatchers.IO) {
                    HostDisplayProfileStore.applyProfileToHost(
                        this@LauncherActivity, ip, h.port, token, prof!!, st!!, lastMonitors
                    )
                }
                if (rSt.arOnlyMode) {
                    for (m in lastMonitors.filter { !it.isVirtual }) {
                        StreamWindowRegistry.close(this@LauncherActivity, StreamWindowRegistry.buildUri(hKey, "monitor", m.id))
                    }
                }
                applyTopologyRefreshResult(ip, rSt, rRes)
                if (rSt.arOnlyMode) {
                    openMonitorBatch(ip, hKey, rRes.monitors.filter { it.isVirtual }, rRes.monitors)
                    refreshToggleStates()
                }
                maybeAutoRestorePcKbForHost(h, token, forceRetry = true)
            } catch (e: Exception) {
                statusText.text = formatModeSwitchError(e.message ?: "")
            } finally {
                isBusyTopology = false
                restoringHostKeys.remove(hKey)
            }
        }
    }

    private fun updateAudioControlUi() {
        if (!::spkBtn.isInitialized) return
        val s = AppI18n.s(this)
        val curKey = currentHostKey()
        val spkOnHere = AudioBridge.isSpeakerOn(curKey)
        val micOnHere = AudioBridge.isMicOn(curKey)
        val otherHosts = AudioBridge.otherActiveAudioHostNames(curKey)
        val anyOtherActive = otherHosts.isNotEmpty()
        val micElsewhere = AudioBridge.isMicActiveOnOtherHost(curKey)
        val curVol = currentHostVolumePercent(curKey)

        spkBtn.iconActive = spkOnHere
        spkBtn.activeOnOtherHost = !spkOnHere && anyOtherActive
        spkBtn.contentDescription = if (spkOnHere) s.pcAudioOn else s.pcAudioOff

        micBtn.iconActive = micOnHere
        micBtn.activeOnOtherHost = !micOnHere && micElsewhere
        micBtn.contentDescription = if (micOnHere) s.micQuickOn else s.micQuickOff

        if (::otherAudioHostLabel.isInitialized) {
            if (anyOtherActive) {
                otherAudioHostLabel.text = "↳ " + otherHosts.joinToString(", ")
                otherAudioHostLabel.visibility = View.VISIBLE
            } else {
                otherAudioHostLabel.visibility = View.GONE
            }
        }
        if (::volumeBarView.isInitialized) {
            volumeBarView.percent = curVol
            volumeBarView.highlighted = spkOnHere
        }
        if (::volumePctLabel.isInitialized) {
            volumePctLabel.text = "${curVol}%"
            volumePctLabel.setTextColor(
                Color.parseColor(if (spkOnHere) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_SECONDARY)
            )
        }
    }

    private fun onSpkButtonClicked() {
        val curKey = currentHostKey()
        val nextSpk = !AudioBridge.isSpeakerOn(curKey)
        if (nextSpk && currentHostVolumePercent(curKey) == 0) {
            AudioBridge.setVolumePercent(100, curKey)
            prefs.edit().apply {
                if (curKey.isNotEmpty()) putInt("audio_volume_pct_$curKey", 100)
                putInt("audio_volume_pct", 100)
                apply()
            }
        }
        applyAudioToggle(nextSpk, AudioBridge.isMicOn(curKey), AudioBridge.mutePcOn)
    }

    private fun onMicButtonClicked() {
        val curKey = currentHostKey()
        val micOnHere = AudioBridge.isMicOn(curKey)
        if (!micOnHere && checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), 1001)
            return
        }
        if (!micOnHere && AudioBridge.isMicActiveOnOtherHost(curKey)) {
            promptSwitchAudioSource(wantSpk = AudioBridge.isSpeakerOn(curKey), wantMic = true)
        } else {
            applyAudioToggle(AudioBridge.isSpeakerOn(curKey), !micOnHere, AudioBridge.mutePcOn)
        }
    }

    private fun promptSwitchAudioSource(wantSpk: Boolean, wantMic: Boolean) {
        val s = AppI18n.s(this)
        val otherName = AudioBridge.activeMicHostName().ifEmpty { AudioBridge.currentHostName.ifEmpty { "PC" } }
        val curName = currentHost?.name ?: currentHostKey()
        MaterialAlertDialogBuilder(this)
            .setTitle(AppI18n.fmt(s.switchAudioHostTitleFmt, otherName))
            .setItems(
                arrayOf(
                    AppI18n.fmt(s.switchAudioToThisPcFmt, curName),
                    s.stopAudioBtn
                )
            ) { _, idx ->
                when (idx) {
                    0 -> applyAudioToggle(wantSpk, wantMic, AudioBridge.mutePcOn)
                    1 -> {
                        val ed = prefs.edit().putBoolean("speaker_on", false)
                        for (k in prefs.all.keys) {
                            if (k.startsWith("speaker_on_")) ed.putBoolean(k, false)
                        }
                        ed.apply()
                        AudioBridge.stopAll()
                    }
                }
            }
            .setNegativeButton(s.cancelBtn, null)
            .show()
    }

    private fun updatePcKbControlUi() {
        if (!::pcKbBtn.isInitialized) return
        val devEnabled = XrDeveloperModeHelper.isDeveloperOptionsEnabled(this)
        val showBtn = devEnabled || PcKeyboardBridge.isRunning
        val vis = if (showBtn) View.VISIBLE else View.GONE
        if (::pcKbDivider.isInitialized) {
            pcKbDivider.visibility = vis
        }
        pcKbBtn.visibility = vis
        if (!showBtn) return

        val s = AppI18n.s(this)
        val curKey = currentHostKey()
        if (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForOtherHost(curKey)) {
            val otherName = PcKeyboardBridge.currentHostName.ifEmpty { "PC" }
            pcKbBtn.text = AppI18n.fmt(s.pcKbOtherShortFmt, otherName)
            stylePillButton(pcKbBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.ACCENT_LIGHT)
        } else if (PcKeyboardBridge.isRunning) {
            pcKbBtn.text = s.pcKbShareShortBtn
            stylePillButton(pcKbBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10)
        } else {
            pcKbBtn.text = s.pcKbShareShortBtn
            stylePillButton(pcKbBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        }
    }

    private fun startPcKbCapture(clipOnly: Boolean, adbPort: Int = 0) {
        val s = AppI18n.s(this)
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty()) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        val port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
        PcKeyboardBridge.start(
            ip, port, token, this, currentHostKey(),
            clipOnly = clipOnly, hostName = currentHost?.name ?: "",
            adbPort = adbPort
        )
        Toast.makeText(this, s.pcKbStartedToast, Toast.LENGTH_SHORT).show()
    }

    private fun onPcKbButtonClicked() {
        val s = AppI18n.s(this)
        val curKey = currentHostKey()
        if (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForOtherHost(curKey)) {
            val otherName = PcKeyboardBridge.currentHostName.ifEmpty { "PC" }
            val curName = currentHost?.name ?: curKey
            MaterialAlertDialogBuilder(this)
                .setTitle(AppI18n.fmt(s.switchRelayHostTitleFmt, otherName))
                .setItems(
                    arrayOf(
                        AppI18n.fmt(s.switchRelayToThisPcFmt, curName),
                        s.stopRelayBtn
                    )
                ) { _, idx ->
                    when (idx) {
                        0 -> activatePcKbForCurrentHost()
                        1 -> {
                            val prevKey = PcKeyboardBridge.currentHostId
                            if (prevKey.isNotEmpty()) {
                                HostDisplayProfileStore.setSavedKbShareEnabled(this, prevKey, false)
                            }
                            PcKeyboardBridge.stop(restoreKeyboard = true)
                        }
                    }
                }
                .setNegativeButton(s.cancelBtn, null)
                .show()
            return
        }
        if (PcKeyboardBridge.isRunning) {
            val prevKey = PcKeyboardBridge.currentHostId.ifEmpty { curKey }
            if (prevKey.isNotEmpty()) {
                HostDisplayProfileStore.setSavedKbShareEnabled(this, prevKey, false)
            }
            PcKeyboardBridge.stop(restoreKeyboard = true)
            return
        }
        activatePcKbForCurrentHost()
    }

    private fun maybeAutoRestorePcKbForHost(
        host: DiscoveredHost,
        token: String,
        forceRetry: Boolean = false,
    ) {
        val hKey = host.hostId.ifEmpty { host.ip }
        val ip = host.ip
        if (hKey.isEmpty() || ip.isEmpty() || token.isEmpty()) return
        if (!HostDisplayProfileStore.isAutoRestoreEnabled(this, hKey)) return
        if (!HostDisplayProfileStore.isSavedKbShareEnabled(this, hKey)) return
        if (PcKeyboardBridge.isRunning) return

        val isUsb = (host.isUsbWired || ip == "127.0.0.1")
        val prevAttemptUsb = autoKbAttemptedTransportIsUsb[hKey]
        if (!forceRetry && prevAttemptUsb != null) {
            if (prevAttemptUsb || !isUsb) return
        }
        if (hKey in autoKbRestoringKeys) return

        if (!XrDeveloperModeHelper.isDeveloperOptionsEnabled(this)) return
        if (isUsb && !XrDeveloperModeHelper.isUsbDebuggingEnabled(this)) return
        if (!isUsb && !XrDeveloperModeHelper.isWirelessDebuggingEnabled(this) &&
            !XrDeveloperModeHelper.isUsbDebuggingEnabled(this)
        ) {
            autoKbAttemptedTransportIsUsb[hKey] = false
            return
        }

        autoKbAttemptedTransportIsUsb[hKey] = isUsb
        autoKbRestoringKeys.add(hKey)
        scope.launch {
            try {
                val adbConnectPort = if (!isUsb && XrDeveloperModeHelper.isWirelessDebuggingEnabled(this@LauncherActivity)) {
                    withContext(Dispatchers.IO) {
                        XrDeveloperModeHelper.discoverLocalAdbPort(
                            this@LauncherActivity,
                            "_adb-tls-connect._tcp.",
                            700L
                        )
                    }
                } else {
                    0
                }
                if (isFinishing || isDestroyed || PcKeyboardBridge.isRunning) return@launch

                PcKeyboardBridge.saveCurrentImeIfExternal(this@LauncherActivity)
                PcKeyboardBridge.start(
                    ip = ip,
                    port = host.port,
                    token = token,
                    context = this@LauncherActivity,
                    hostId = hKey,
                    clipOnly = false,
                    hostName = host.name,
                    adbPort = adbConnectPort
                )
                if (isUsb) {
                    PcKeyboardBridge.trySelectImeSilently(this@LauncherActivity)
                }

                val deadlineMs = android.os.SystemClock.uptimeMillis() + 2800L
                while (!PcKeyboardBridge.capsReceived &&
                    PcKeyboardBridge.isRunning &&
                    PcKeyboardBridge.isActiveForHost(hKey) &&
                    android.os.SystemClock.uptimeMillis() < deadlineMs
                ) {
                    delay(150L)
                }
                if (isFinishing || isDestroyed) return@launch

                if (!isUsb && PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForHost(hKey) &&
                    PcKeyboardBridge.capsReceived && !PcKeyboardBridge.mouseActive
                ) {
                    PcKeyboardBridge.stop(restoreKeyboard = true, context = this@LauncherActivity, silent = true)
                    return@launch
                }

                if (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForHost(hKey) && PcKeyboardBridge.mouseActive) {
                    Toast.makeText(
                        this@LauncherActivity,
                        AppI18n.s(this@LauncherActivity).pcKbStartedToast,
                        Toast.LENGTH_SHORT
                    ).show()
                    if (!PcKeyboardBridge.isImeSelected(this@LauncherActivity)) {
                        PcKeyboardBridge.trySelectImeSilently(this@LauncherActivity)
                    }
                }
            } finally {
                autoKbRestoringKeys.remove(hKey)
            }
        }
    }

    private fun activatePcKbForCurrentHost() {
        val s = AppI18n.s(this)
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty()) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        val isUsb = (currentHost?.isUsbWired == true || ip == "127.0.0.1")
        autoKbAttemptedTransportIsUsb[currentHostKey()] = isUsb
        if (isUsb && !XrDeveloperModeHelper.isUsbDebuggingEnabled(this)) {
            MaterialAlertDialogBuilder(this)
                .setTitle(s.devModeNeedUsbTitle)
                .setMessage(s.devModeNeedUsbMsg)
                .setPositiveButton(s.setupDevOpenDevOptionsBtn) { _, _ ->
                    XrDeveloperModeHelper.openDeveloperOptionsSettings(this)
                }
                .setNegativeButton(s.cancelBtn, null)
                .show()
            return
        }
        if (!isUsb && !XrDeveloperModeHelper.isWirelessDebuggingEnabled(this) &&
            !XrDeveloperModeHelper.isUsbDebuggingEnabled(this)
        ) {
            MaterialAlertDialogBuilder(this)
                .setTitle(s.devModeNeedWifiTitle)
                .setMessage(s.devModeNeedWifiMsg)
                .setPositiveButton(s.setupDevOpenDevOptionsBtn) { _, _ ->
                    XrDeveloperModeHelper.openDeveloperOptionsSettings(this)
                }
                .setNegativeButton(s.cancelBtn, null)
                .show()
            return
        }

        val port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
        scope.launch {
            val adbConnectPort = if (!isUsb && XrDeveloperModeHelper.isWirelessDebuggingEnabled(this@LauncherActivity)) {
                withContext(Dispatchers.IO) {
                    XrDeveloperModeHelper.discoverLocalAdbPort(
                        this@LauncherActivity,
                        "_adb-tls-connect._tcp.",
                        700L
                    )
                }
            } else {
                0
            }
            if (isFinishing || isDestroyed) return@launch

            PcKeyboardBridge.saveCurrentImeIfExternal(this@LauncherActivity)
            startPcKbCapture(clipOnly = false, adbPort = adbConnectPort)
            if (isUsb) {
                PcKeyboardBridge.trySelectImeSilently(this@LauncherActivity)
            }

            val deadlineMs = android.os.SystemClock.uptimeMillis() + 2800L
            while (!PcKeyboardBridge.capsReceived &&
                PcKeyboardBridge.isRunning &&
                android.os.SystemClock.uptimeMillis() < deadlineMs
            ) {
                delay(150L)
            }
            if (isFinishing || isDestroyed) return@launch

            if (!isUsb && PcKeyboardBridge.isRunning && PcKeyboardBridge.capsReceived && !PcKeyboardBridge.mouseActive) {
                PcKeyboardBridge.stop(restoreKeyboard = true, context = this@LauncherActivity)
                if (!XrDeveloperModeHelper.isWirelessDebuggingEnabled(this@LauncherActivity)) {
                    MaterialAlertDialogBuilder(this@LauncherActivity)
                        .setTitle(s.devModeNeedWifiTitle)
                        .setMessage(s.devModeNeedWifiMsg)
                        .setPositiveButton(s.setupDevOpenDevOptionsBtn) { _, _ ->
                            XrDeveloperModeHelper.openDeveloperOptionsSettings(this@LauncherActivity)
                        }
                        .setNegativeButton(s.cancelBtn, null)
                        .show()
                } else {
                    showWirelessAdbPairingDialog(ip, port, token)
                }
                return@launch
            }

            if (PcKeyboardBridge.isRunning && PcKeyboardBridge.mouseActive) {
                if (!PcKeyboardBridge.isImeSelected(this@LauncherActivity)) {
                    PcKeyboardBridge.trySelectImeSilently(this@LauncherActivity)
                }
                delay(1200L)
                if (isFinishing || isDestroyed || !PcKeyboardBridge.isRunning || PcKeyboardBridge.clipboardOnly) {
                    return@launch
                }
                if (!PcKeyboardBridge.isImeSelected(this@LauncherActivity) &&
                    !PcKeyboardBridge.trySelectImeSilently(this@LauncherActivity)
                ) {
                    if (PcKeyboardBridge.isImeEnabled(this@LauncherActivity)) {
                        Toast.makeText(
                            this@LauncherActivity,
                            AppI18n.s(this@LauncherActivity).pcKbSelectPickerToast,
                            Toast.LENGTH_SHORT
                        ).show()
                    }
                }
            }
        }
    }

    private fun showWirelessAdbPairingDialog(hostIp: String, hostPort: Int, token: String) {
        val s = AppI18n.s(this)
        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(10), dp(20), dp(4))
        }

        val stepsTv = TextView(this).apply {
            text = s.wirelessAdbPairSteps
            textSize = 13f
            setTextColor(Color.parseColor("#CBD5E1"))
            setLineSpacing(dp(4).toFloat(), 1.0f)
        }
        container.addView(stepsTv)

        val openDevBtn = makeButton(
            s.wirelessAdbOpenDevBtn,
            MonochromeTokens.SURFACE_CONTAINER_HIGH,
            Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
            cornerDp = 10,
            strokeHex = MonochromeTokens.BORDER_SUBTLE
        ) {
            XrDeveloperModeHelper.openDeveloperOptionsSettings(this)
        }.apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(10)
            }
        }
        container.addView(openDevBtn)

        val portStatusTv = TextView(this).apply {
            text = s.wirelessAdbPortWait
            textSize = 12f
            setTextColor(Color.parseColor("#94A3B8"))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(12)
            }
        }
        container.addView(portStatusTv)

        val inputsRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(8)
            }
        }
        val portInput = EditText(this).apply {
            hint = s.wirelessAdbPortHint
            inputType = InputType.TYPE_CLASS_NUMBER
            filters = arrayOf(InputFilter.LengthFilter(5))
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val codeInput = EditText(this).apply {
            hint = s.wirelessAdbCodeHint
            inputType = InputType.TYPE_CLASS_NUMBER
            filters = arrayOf(InputFilter.LengthFilter(6))
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.3f).apply {
                leftMargin = dp(10)
            }
        }
        inputsRow.addView(portInput)
        inputsRow.addView(codeInput)
        container.addView(inputsRow)

        val errTv = TextView(this).apply {
            textSize = 12.5f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_DESTRUCTIVE))
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(8)
            }
        }
        container.addView(errTv)

        wirelessPairWatcherCleanup?.invoke()
        wirelessPairWatcherCleanup = XrDeveloperModeHelper.watchLocalPairingPort(this) { detectedPort ->
            portStatusTv.text = AppI18n.fmt(s.wirelessAdbPortFoundFmt, detectedPort)
            portStatusTv.setTextColor(Color.parseColor("#A7F3D0"))
            portInput.setText(detectedPort.toString())
        }

        val dlg = MaterialAlertDialogBuilder(this)
            .setTitle(s.wirelessAdbPairTitle)
            .setView(container)
            .setPositiveButton(s.wirelessAdbPairBtn, null)
            .setNegativeButton(s.cancelBtn, null)
            .setOnDismissListener {
                wirelessPairWatcherCleanup?.invoke()
                wirelessPairWatcherCleanup = null
            }
            .create()

        dlg.setOnShowListener {
            val posBtn = dlg.getButton(AlertDialog.BUTTON_POSITIVE)
            posBtn.setOnClickListener {
                val pVal = portInput.text.toString().trim().toIntOrNull() ?: 0
                val codeStr = codeInput.text.toString().trim()
                if (pVal !in 1024..65535 || codeStr.length != 6 || !codeStr.all { it.isDigit() }) {
                    errTv.text = s.wirelessAdbPairInvalidInput
                    errTv.visibility = View.VISIBLE
                    return@setOnClickListener
                }
                errTv.visibility = View.GONE
                posBtn.isEnabled = false
                posBtn.text = s.wirelessAdbPairingBusy
                scope.launch {
                    val res = withContext(Dispatchers.IO) {
                        val connectPort = XrDeveloperModeHelper.discoverLocalAdbPort(
                            this@LauncherActivity,
                            "_adb-tls-connect._tcp.",
                            500L
                        )
                        try {
                            Desk2XRProtocol.pairHostWirelessAdb(hostIp, hostPort, token, pVal, codeStr, connectPort)
                        } catch (e: Exception) {
                            AdbPairResult(ok = false, connected = false, error = e.message ?: "error")
                        }
                    }
                    if (!dlg.isShowing || isFinishing || isDestroyed) return@launch
                    if (res.ok) {
                        Toast.makeText(this@LauncherActivity, s.wirelessAdbPairSuccessToast, Toast.LENGTH_SHORT).show()
                        dlg.dismiss()
                        activatePcKbForCurrentHost()
                    } else {
                        val reason = res.detail.ifEmpty { res.error }.ifEmpty { "error" }
                        errTv.text = AppI18n.fmt(s.wirelessAdbPairFailedFmt, reason)
                        errTv.visibility = View.VISIBLE
                        posBtn.isEnabled = true
                        posBtn.text = s.wirelessAdbPairBtn
                    }
                }
            }
        }
        dlg.show()
    }

    private fun currentHostKey(): String {
        val hid = currentHost?.hostId
        if (!hid.isNullOrEmpty()) return hid
        return currentHost?.ip?.ifEmpty { lastConnectedIp } ?: lastConnectedIp
    }

    private fun currentToken(): String? {
        val h = currentHost
        if (h != null) {
            return HostStore.findToken(prefs, h)
        }
        if (lastConnectedIp.isNotEmpty()) {
            return prefs.getString("token_$lastConnectedIp", null)
        }
        return null
    }

    private fun currentHostVolumePercent(hostKey: String = currentHostKey()): Int {
        if (hostKey.isNotEmpty() && loadedHostVolumes.add(hostKey)) {
            val prefKey = "audio_volume_pct_$hostKey"
            if (prefs.contains(prefKey)) {
                AudioBridge.setVolumePercent(
                    prefs.getInt(prefKey, AudioBridge.getVolumePercent("")),
                    hostKey,
                    notify = false
                )
            }
        }
        return AudioBridge.getVolumePercent(hostKey)
    }

    private fun applyAudioToggle(spk: Boolean, mic: Boolean, mutePc: Boolean) {
        val hKey = currentHostKey()
        prefs.edit().apply {
            if (hKey.isNotEmpty()) putBoolean("speaker_on_$hKey", spk)
            putBoolean("speaker_on", spk)
            apply()
        }
        val ip = currentHost?.ip ?: lastConnectedIp
        if (ip.isEmpty()) return
        val token = currentToken() ?: ""
        AudioBridge.updateConfig(
            ip, currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT, token, spk, mic, mutePc,
            context = this, hostId = hKey, hostName = currentHost?.name ?: ""
        )
    }

    private fun syncSettingsCoordinatorSnapshot() {
        val ip = currentHost?.ip ?: lastConnectedIp
        val port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
        val token = currentToken() ?: ""
        val hKey = currentHostKey()
        ClipboardSyncCoordinator.setPrimaryHost(hKey, ip, port, token)
        val st = lastDisplayState
        MonitorSettingsCoordinator.updateSession(
            MonitorSettingsCoordinator.SessionSnapshot(
                ip = ip,
                port = port,
                token = token,
                hostKey = hKey,
                hostName = currentHost?.name ?: "",
                arOnlyMode = st?.arOnlyMode ?: false,
                virtualCount = st?.virtualCount ?: lastMonitors.count { it.isVirtual },
                selectedFps = selectedFps,
                selectedBitrateMbps = selectedBitrateMbps,
                selectedCodec = selectedCodec,
                monitors = lastMonitors,
            )
        )
    }

    private fun syncSourcesQuietly() {
        if (isManuallyDisconnectedStandby && currentHost == null) return
        if (!quietSyncInFlight.compareAndSet(false, true)) return
        scope.launch {
            try {
                var host = currentHost
                if (host == null) {
                    val saved = HostStore.getLastHost(prefs)
                    if (saved != null && !saved.token.isNullOrEmpty()) {
                        host = withContext(Dispatchers.IO) { HostDiscovery.probeSavedHostFast(saved, 900) }
                    }
                }
                val initialHost = host ?: return@launch
                val tok = HostStore.findToken(prefs, initialHost) ?: currentToken() ?: return@launch
                var activeHost = initialHost
                var activeTok = tok
                val (res, st) = withContext(Dispatchers.IO) {
                    try {
                        val s = Desk2XRProtocol.fetchSources(activeHost.ip, activeHost.port, activeTok)
                        val d = try {
                            Desk2XRProtocol.fetchDisplayState(activeHost.ip, activeHost.port, activeTok)
                        } catch (_: Exception) {
                            null
                        }
                        s to d
                    } catch (_: Exception) {
                        val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == activeHost.hostId }
                            ?: return@withContext (null to null)
                        val alt = HostDiscovery.probeSavedHostFast(saved, 900) ?: return@withContext (null to null)
                        val altTok = HostStore.findTokenByIdOrIp(prefs, alt.hostId, alt.ip, saved.addresses) ?: activeTok
                        activeHost = alt
                        activeTok = altTok
                        val s = Desk2XRProtocol.fetchSources(activeHost.ip, activeHost.port, activeTok)
                        val d = try {
                            Desk2XRProtocol.fetchDisplayState(activeHost.ip, activeHost.port, activeTok)
                        } catch (_: Exception) {
                            null
                        }
                        s to d
                    }
                }
                if (res == null) return@launch
                val prevIp = lastConnectedIp
                val geomChanged = lastMonitors.size != res.monitors.size ||
                    lastMonitors.zip(res.monitors).any { (a, b) ->
                        a.id != b.id || a.width != b.width || a.height != b.height || a.x != b.x || a.y != b.y
                    }
                currentHost = activeHost
                activatedSessionHostKeys.add(activeHost.hostId.ifEmpty { activeHost.ip })
                HostStore.upsertHost(prefs, activeHost, activeTok, setAsLast = true)
                upsertOnlineHost(activeHost)
                lastMonitors = res.monitors
                lastSources = res
                lastConnectedIp = activeHost.ip
                lastSourcesSyncMs = System.currentTimeMillis()
                maybeAutoRestorePcKbForHost(activeHost, activeTok)
                showOnboardingCard(false)
                if (prevIp != activeHost.ip) {
                    StreamWindowRegistry.notifyTransportChanged(currentHostKey(), activeHost.ip, activeTok, activeHost.isUsbWired)
                }
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, currentHostKey(), res)
                StreamWindowRegistry.notifyHostMonitorLayoutUpdated(currentHostKey(), res.monitors)
                if (st != null) {
                    lastDisplayState = st
                    updateDisplayControlUi(st)
                }
                syncSettingsCoordinatorSnapshot()
                if (!isHostUpdatePolling && activeHost.version.isNotEmpty()) {
                    hostUpdateStatus = activeHost.updateStatus
                    updateHostUpdateBannerUi()
                }
                renderSources(activeHost.ip, res)
                updateBulkMonitorButton()
                updateHostSelectorUi(connected = true)
                refreshToggleStates()
                if (geomChanged && isActivityVisible) {
                    refreshThumbnailsNow()
                }
            } catch (_: Exception) {
            } finally {
                quietSyncInFlight.set(false)
            }
        }
    }

    private fun startHeartbeatLoop() {
        scope.launch {
            var heartTick = 0
            while (isActive) {
                delay(4000)
                heartTick++
                val curKey = currentHostKey()
                if (heartTick % 3 == 0) {
                    if (isActivityVisible) {
                        val hasActiveStream = StreamWindowRegistry.activeHostKeys().isNotEmpty()
                        refreshOnlineHostsQuietly(
                            includeSubnetSweep = false,
                            unicastSavedOnly = hasActiveStream || isCurrentHostConnected
                        )
                    }
                    val bgKeys = StreamWindowRegistry.activeHostKeys().filter { it.isNotEmpty() && it != curKey }
                    if (bgKeys.isNotEmpty()) {
                        val allSaved = HostStore.loadAll(prefs)
                        withContext(Dispatchers.IO) {
                            for (bgKey in bgKeys) {
                                val sh = allSaved.firstOrNull { it.hostId == bgKey } ?: continue
                                val tok = sh.token ?: continue
                                for (addr in sh.addresses) {
                                    try {
                                        Desk2XRProtocol.pingHost(addr, sh.port, tok)
                                        break
                                    } catch (_: Exception) {
                                    }
                                }
                            }
                        }
                    }
                }
                val h = currentHost
                val ip = h?.ip ?: lastConnectedIp
                val token = currentToken()
                if (ip.isEmpty() || token.isNullOrEmpty()) {
                    if (!isManuallyDisconnectedStandby && HostStore.getLastHost(prefs)?.token != null) {
                        syncSourcesQuietly()
                    }
                    continue
                }

                if (h != null && !h.isUsbWired) {
                    val wired = withContext(Dispatchers.IO) {
                        HostDiscovery.probeUsbFast(h.hostId, h.port)
                    }
                    if (wired != null) {
                        HostStore.upsertHost(prefs, wired, token, setAsLast = true)
                        currentHost = wired
                        lastConnectedIp = wired.ip
                        StreamWindowRegistry.notifyTransportChanged(currentHostKey(), wired.ip, token, wired.isUsbWired)
                        if (AudioBridge.isActiveForHost(wired.hostId)) {
                            AudioBridge.notifyTransportSwitched(wired.ip, token, this@LauncherActivity, wired.hostId)
                        }
                        PcKeyboardBridge.notifyTransportSwitched(wired.ip, token, this@LauncherActivity, wired.hostId)
                        maybeAutoRestorePcKbForHost(wired, token)
                        updateHostSelectorUi(connected = true)
                        val uiS = AppI18n.s(this@LauncherActivity)
                        statusText.text = AppI18n.fmt(uiS.switchedToUsbFmt, wired.name, AppI18n.localizeVia(uiS, wired.via))
                        syncSourcesQuietly()
                        continue
                    }
                }

                val pingUpd = withContext(Dispatchers.IO) {
                    try {
                        Desk2XRProtocol.pingHost(ip, h?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                    } catch (_: Exception) {
                        null
                    }
                }
                if (pingUpd != null && !isHostUpdatePolling &&
                    (pingUpd.version.isNotEmpty() || pingUpd.updateAvailable || hostUpdateStatus.state != "idle")
                ) {
                    if (pingUpd != hostUpdateStatus) {
                        hostUpdateStatus = pingUpd
                        updateHostUpdateBannerUi()
                    }
                }
                val pingOk = (pingUpd != null)
                if (!pingOk && h != null) {
                    val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == h.hostId }
                    val fallback = if (saved != null) {
                        withContext(Dispatchers.IO) {
                            HostDiscovery.probeSavedHostFast(saved, 900)
                        }
                    } else {
                        null
                    }
                    if (fallback != null && fallback.ip != ip) {
                        HostStore.upsertHost(prefs, fallback, token, setAsLast = true)
                        currentHost = fallback
                        lastConnectedIp = fallback.ip
                        StreamWindowRegistry.notifyTransportChanged(currentHostKey(), fallback.ip, token, fallback.isUsbWired)
                        if (AudioBridge.isActiveForHost(fallback.hostId)) {
                            AudioBridge.notifyTransportSwitched(fallback.ip, token, this@LauncherActivity, fallback.hostId)
                        }
                        PcKeyboardBridge.notifyTransportSwitched(fallback.ip, token, this@LauncherActivity, fallback.hostId)
                        updateHostSelectorUi(connected = true)
                        val uiS = AppI18n.s(this@LauncherActivity)
                        statusText.text = AppI18n.fmt(uiS.switchedRouteFmt, fallback.name, AppI18n.localizeVia(uiS, fallback.via))
                        syncSourcesQuietly()
                    } else if (fallback == null && !isManuallyDisconnectedStandby) {
                        discoveredHosts = discoveredHosts.filterNot { it.hostId == h.hostId }
                        updateHostSelectorUi(connected = false)
                        val nextHost = pickFallbackOnlinePairedHost(h.hostId)
                        if (nextHost != null) {
                            connectToHost(nextHost)
                        }
                    }
                }
            }
        }
    }

    private fun formatBitrateLabel(mbps: Int): String {
        val s = AppI18n.s(this)
        return if (mbps >= 150) AppI18n.fmt(s.bitrateUsbFmt, mbps) else AppI18n.fmt(s.bitrateFmt, mbps)
    }

    private fun resolveCodecForHost(hostKey: String, recommended: String? = null): String {
        val valid = listOf("av1", "hevc10", "hevc", "h264")
        if (hostKey.isNotEmpty()) {
            val perHost = prefs.getString("selected_codec_$hostKey", null)
            if (perHost in valid) return perHost!!
            if (recommended in valid) {
                prefs.edit().putString("selected_codec_$hostKey", recommended!!).apply()
                return recommended
            }
        } else if (recommended in valid) {
            return recommended!!
        }
        val global = prefs.getString("selected_codec", "hevc10")
        return if (global in valid) global!! else "hevc10"
    }

    private fun saveCodecPreference(hostKey: String, codec: String) {
        val ed = prefs.edit().putString("selected_codec", codec)
        if (hostKey.isNotEmpty()) {
            ed.putString("selected_codec_$hostKey", codec)
        }
        ed.apply()
    }

    private fun formatCodecLabel(codec: String): String {
        val s = AppI18n.s(this)
        return when (codec) {
            "av1" -> s.codecAv1
            "hevc10" -> s.codecHevc10
            "hevc" -> s.codecHevc8
            else -> s.codecH264
        }
    }

    private fun updateDisplayControlUi(st: DisplayState) {
        val s = AppI18n.s(this)
        if (st.arOnlyMode) {
            modeBtn.text = s.modeQuickArOnlyBtn
            stylePillButton(modeBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10)
        } else if (st.vddAvailable) {
            modeBtn.text = s.modeQuickNormalBtn
            stylePillButton(modeBtn, MonochromeTokens.SURFACE_CARD_OPAQUE, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        } else {
            modeBtn.text = s.modeQuickNormalBtn
            stylePillButton(modeBtn, "#16171A", Color.parseColor(MonochromeTokens.TEXT_DISABLED), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        }
        modeBtn.isEnabled = true
        val canAddVirt = st.vddAvailable && st.virtualCount < 4
        addVirtMonBtn.text = s.sidebarAddVirtBtn
        addVirtMonBtn.isEnabled = true
        if (canAddVirt) {
            stylePillButton(addVirtMonBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = "#3A3D45")
        } else {
            stylePillButton(addVirtMonBtn, "#16171A", Color.parseColor(MonochromeTokens.TEXT_DISABLED), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        }

        if (::blackoutBtn.isInitialized) {
            val canBlackout = (currentHost != null && isCurrentHostConnected && !st.arOnlyMode && st.physicalActiveCount > 0)
            if (st.physicalBlackout && canBlackout) {
                blackoutBtn.text = s.sidebarBlackoutOnBtn
                stylePillButton(blackoutBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10)
            } else {
                blackoutBtn.text = s.sidebarBlackoutOffBtn
                stylePillButton(
                    blackoutBtn,
                    if (canBlackout) MonochromeTokens.SURFACE_CONTAINER_HIGH else "#16171A",
                    Color.parseColor(if (canBlackout) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_DISABLED),
                    cornerDp = 10,
                    strokeHex = MonochromeTokens.BORDER_SUBTLE
                )
            }
        }
        if (::presetsBtn.isInitialized) {
            val canPresets = (currentHost != null && isCurrentHostConnected && st.vddAvailable)
            presetsBtn.text = s.sidebarPresetsBtn
            stylePillButton(
                presetsBtn,
                if (canPresets) MonochromeTokens.SURFACE_CONTAINER_HIGH else "#16171A",
                Color.parseColor(if (canPresets) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_DISABLED),
                cornerDp = 10,
                strokeHex = MonochromeTokens.BORDER_SUBTLE
            )
        }
    }

    private fun togglePhysicalBlackout() {
        val ip = currentHost?.ip ?: lastConnectedIp
        val port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
        val token = currentToken()
        val s = AppI18n.s(this)
        if (ip.isEmpty() || token.isNullOrEmpty() || !isCurrentHostConnected) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        val stNow = lastDisplayState
        if (stNow != null && (stNow.arOnlyMode || stNow.physicalActiveCount <= 0)) {
            Toast.makeText(
                this,
                AppI18n.fmt(s.blackoutUnsupportedFmt, "AR Only / no physical monitor"),
                Toast.LENGTH_SHORT
            ).show()
            return
        }
        val nextEnable = !(stNow?.physicalBlackout ?: false)
        scope.launch {
            try {
                val resSt = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.setPhysicalBlackout(ip, port, token, nextEnable)
                }
                lastDisplayState = resSt
                updateDisplayControlUi(resSt)
                val uiS = AppI18n.s(this@LauncherActivity)
                if (resSt.physicalBlackout) {
                    statusText.text = AppI18n.fmt(uiS.blackoutActiveStatusFmt, currentHost?.name ?: ip)
                } else {
                    val src = lastSources
                    val h = currentHost
                    if (src != null && h != null) {
                        val modeStr = if (resSt.arOnlyMode) uiS.modeShortArOnly else uiS.modeShortNormal
                        statusText.text = AppI18n.fmt(
                            uiS.connectedSummaryFmt, h.name, AppI18n.localizeVia(uiS, h.via),
                            modeStr, src.monitors.size, src.windows.size
                        )
                    }
                }
            } catch (e: Exception) {
                Toast.makeText(
                    this@LauncherActivity,
                    AppI18n.fmt(AppI18n.s(this@LauncherActivity).blackoutUnsupportedFmt, e.message ?: ""),
                    Toast.LENGTH_LONG
                ).show()
            }
        }
    }

    private fun showLayoutPresetsDialog() {
        val h = currentHost
        val ip = h?.ip ?: lastConnectedIp
        val token = currentToken()
        val s = AppI18n.s(this)
        if (h == null || ip.isEmpty() || token.isNullOrEmpty() || !isCurrentHostConnected) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        val stCur = lastDisplayState
        if (stCur?.vddAvailable == false) {
            showVddRequiredToast(updateStatusBar = false)
            return
        }
        val hKey = currentHostKey()
        var dialogRef: androidx.appcompat.app.AlertDialog? = null
        var armedDeletePresetId: String? = null
        val deleteOverlaysById = HashMap<String, View>()

        fun spPx(v: Float): Float = TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_SP, v, resources.displayMetrics
        )

        fun setArmedDeleteId(nextId: String?) {
            armedDeletePresetId = nextId
            for ((pid, ov) in deleteOverlaysById) {
                ov.visibility = if (pid == nextId) View.VISIBLE else View.GONE
            }
        }

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor(MonochromeTokens.BG_PANE_OPAQUE))
            setPadding(dp(18), dp(10), dp(18), dp(10))
        }

        root.addView(TextView(this).apply {
            text = s.presetsDialogHint
            textSize = 12f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            setPadding(0, 0, 0, dp(10))
        })

        val listScroll = ScrollView(this).apply {
            isVerticalScrollBarEnabled = true
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                dp(340)
            )
        }
        val listCol = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        listScroll.addView(listCol)

        fun applyArLayoutPreset(preset: ArLayoutPreset) {
            val stNow = lastDisplayState ?: return
            if (isBusyTopology) return
            if (!stNow.vddAvailable) {
                showVddRequiredToast(updateStatusBar = false)
                return
            }
            isBusyTopology = true
            restoringHostKeys.add(hKey)
            statusText.text = AppI18n.fmt(AppI18n.s(this).restoringSavedProfileFmt, h.name)
            scope.launch {
                try {
                    val (rRes, rSt) = withContext(Dispatchers.IO) {
                        HostDisplayProfileStore.applyProfileToHost(
                            this@LauncherActivity, ip, h.port, token,
                            preset.toHostProfile(hKey), stNow, lastMonitors
                        )
                    }
                    if (rSt.arOnlyMode) {
                        for (m in lastMonitors.filter { !it.isVirtual }) {
                            StreamWindowRegistry.close(this@LauncherActivity, StreamWindowRegistry.buildUri(hKey, "monitor", m.id))
                        }
                    }
                    HostDisplayProfileStore.saveFromLiveState(this@LauncherActivity, hKey, rSt.arOnlyMode, rRes.monitors)
                    applyTopologyRefreshResult(ip, rSt, rRes)
                    if (rSt.arOnlyMode) {
                        openMonitorBatch(ip, hKey, rRes.monitors.filter { it.isVirtual }, rRes.monitors)
                        refreshToggleStates()
                    }
                    Toast.makeText(
                        this@LauncherActivity,
                        AppI18n.s(this@LauncherActivity).presetsAppliedCardToast,
                        Toast.LENGTH_SHORT
                    ).show()
                } catch (e: Exception) {
                    statusText.text = formatModeSwitchError(e.message ?: "")
                } finally {
                    isBusyTopology = false
                    restoringHostKeys.remove(hKey)
                }
            }
        }

        val accentColor = HostColorStore.colorIntForHost(this, hKey)
        val dashEffect = android.graphics.DashPathEffect(floatArrayOf(dp(7).toFloat(), dp(4).toFloat()), 0f)

        lateinit var renderPresets: () -> Unit

        fun createPresetTopologyCard(preset: ArLayoutPreset): View {
            val uiS = AppI18n.s(this)
            val isActiveMatch = HostDisplayProfileStore.matchesLiveArState(preset, lastDisplayState, lastMonitors)
            val cardCornerPx = dp(14).toFloat()

            val cardWrapper = FrameLayout(this).apply {
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    dp(152)
                ).apply { bottomMargin = dp(10) }
            }

            val canvasView = object : View(this) {
                private val cardBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor(if (isActiveMatch) "#1B2029" else "#14161C")
                    style = Paint.Style.FILL
                }
                private val cardBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = if (isActiveMatch) accentColor else Color.parseColor("#2E323C")
                    style = Paint.Style.STROKE
                    strokeWidth = dp(if (isActiveMatch) 2 else 1).toFloat()
                }
                private val monFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#20242E")
                    style = Paint.Style.FILL
                }
                private val monStrokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = if (isActiveMatch) accentColor else Color.argb(
                        210, Color.red(accentColor), Color.green(accentColor), Color.blue(accentColor)
                    )
                    style = Paint.Style.STROKE
                    strokeWidth = dp(2).toFloat()
                    pathEffect = dashEffect
                }
                private val resPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#F8FAFC")
                    typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
                    textAlign = Paint.Align.CENTER
                }
                private val subPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#94A3B8")
                    typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
                    textAlign = Paint.Align.CENTER
                }
                private val cardRect = RectF()
                private val boxRect = RectF()

                override fun onDraw(canvas: Canvas) {
                    super.onDraw(canvas)
                    val w = width.toFloat()
                    val hPx = height.toFloat()
                    if (w <= 0f || hPx <= 0f) return

                    val strokeInset = cardBorderPaint.strokeWidth * 0.5f
                    cardRect.set(strokeInset, strokeInset, w - strokeInset, hPx - strokeInset)
                    canvas.drawRoundRect(cardRect, cardCornerPx, cardCornerPx, cardBgPaint)
                    canvas.drawRoundRect(cardRect, cardCornerPx, cardCornerPx, cardBorderPaint)

                    val vms = preset.virtualMonitors
                    if (vms.isEmpty()) return
                    val posMap = preset.layoutPositions.associate { it.id to (it.x to it.y) }

                    var minX = Int.MAX_VALUE
                    var minY = Int.MAX_VALUE
                    var maxX = Int.MIN_VALUE
                    var maxY = Int.MIN_VALUE
                    for (vm in vms) {
                        val (px, py) = posMap[vm.id] ?: (0 to 0)
                        minX = minOf(minX, px)
                        minY = minOf(minY, py)
                        maxX = maxOf(maxX, px + vm.width)
                        maxY = maxOf(maxY, py + vm.height)
                    }
                    val totalW = (maxX - minX).coerceAtLeast(1).toFloat()
                    val totalH = (maxY - minY).coerceAtLeast(1).toFloat()

                    val padH = dp(16).toFloat()
                    val padV = dp(12).toFloat()
                    val availW = (w - padH * 2f).coerceAtLeast(24f)
                    val availH = (hPx - padV * 2f).coerceAtLeast(24f)
                    val scale = minOf(availW / totalW, availH / totalH)
                    val drawW = totalW * scale
                    val drawH = totalH * scale
                    val offX = (w - drawW) * 0.5f - minX * scale
                    val offY = (hPx - drawH) * 0.5f - minY * scale
                    val gapPx = if (vms.size > 1) dp(2).toFloat() else 0f
                    val boxRad = dp(8).toFloat()

                    for (vm in vms) {
                        val (px, py) = posMap[vm.id] ?: (0 to 0)
                        val l = offX + px * scale + gapPx
                        val t = offY + py * scale + gapPx
                        val r = offX + (px + vm.width) * scale - gapPx
                        val b = offY + (py + vm.height) * scale - gapPx
                        if (r - l < 12f || b - t < 12f) continue
                        boxRect.set(l, t, r, b)

                        canvas.drawRoundRect(boxRect, boxRad, boxRad, monFillPaint)
                        canvas.drawRoundRect(boxRect, boxRad, boxRad, monStrokePaint)

                        val boxW = boxRect.width()
                        val boxH = boxRect.height()
                        val resLabel = "${vm.width}×${vm.height}"
                        val hasExtraDetail = (vm.hz > 0 && vm.hz != 72) || (vm.dpiPercent in 100..300 && vm.dpiPercent != 100)
                        val showExtra = hasExtraDetail && boxH >= dp(52).toFloat() && boxW >= dp(64).toFloat()

                        var ts = spPx(if (vms.size <= 2) 18f else 15.5f)
                        val maxTextW = (boxW - dp(10).toFloat()).coerceAtLeast(16f)
                        val maxTextH = if (showExtra) (boxH * 0.48f) else (boxH - dp(8).toFloat())
                        resPaint.textSize = ts
                        val measW = resPaint.measureText(resLabel)
                        if (measW > maxTextW && measW > 0f) {
                            ts *= (maxTextW / measW)
                        }
                        resPaint.textSize = ts.coerceAtLeast(spPx(9f))
                        val fm = resPaint.fontMetrics
                        val resH = fm.descent - fm.ascent
                        if (resH > maxTextH && resH > 0f) {
                            ts = (resPaint.textSize * (maxTextH / resH)).coerceAtLeast(spPx(8.5f))
                            resPaint.textSize = ts
                        }
                        val fmFinal = resPaint.fontMetrics

                        if (showExtra) {
                            val subLabel = "${vm.hz}Hz • ${vm.dpiPercent}%"
                            var subTs = spPx(10.5f)
                            subPaint.textSize = subTs
                            val subMeasW = subPaint.measureText(subLabel)
                            if (subMeasW > maxTextW && subMeasW > 0f) {
                                subTs = (subTs * (maxTextW / subMeasW)).coerceAtLeast(spPx(8f))
                                subPaint.textSize = subTs
                            }
                            val resCenterY = boxRect.centerY() - dp(7).toFloat()
                            val resBase = resCenterY - (fmFinal.ascent + fmFinal.descent) * 0.5f
                            canvas.drawText(resLabel, boxRect.centerX(), resBase, resPaint)

                            val sfm = subPaint.fontMetrics
                            val subCenterY = boxRect.centerY() + dp(10).toFloat()
                            val subBase = subCenterY - (sfm.ascent + sfm.descent) * 0.5f
                            canvas.drawText(subLabel, boxRect.centerX(), subBase, subPaint)
                        } else {
                            val resBase = boxRect.centerY() - (fmFinal.ascent + fmFinal.descent) * 0.5f
                            canvas.drawText(resLabel, boxRect.centerX(), resBase, resPaint)
                        }
                    }
                }
            }.apply {
                isClickable = true
                isFocusable = true
                isLongClickable = true
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT
                )
                setOnLongClickListener {
                    setArmedDeleteId(preset.presetId)
                    true
                }
                setOnClickListener {
                    if (armedDeletePresetId != null) {
                        setArmedDeleteId(null)
                    } else {
                        dialogRef?.dismiss()
                        applyArLayoutPreset(preset)
                    }
                }
            }
            cardWrapper.addView(canvasView)

            val deleteOverlay = FrameLayout(this).apply {
                visibility = if (armedDeletePresetId == preset.presetId) View.VISIBLE else View.GONE
                isClickable = true
                isFocusable = true
                background = GradientDrawable().apply {
                    setColor(Color.parseColor("#D90D0F14"))
                    cornerRadius = cardCornerPx
                    setStroke(dp(1), Color.parseColor("#EF4444"))
                }
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT
                )
                setOnClickListener {
                    setArmedDeleteId(null)
                }
            }
            val deleteCenterBtn = makeButton(
                uiS.presetsDeleteCenterBtn,
                "#DC2626",
                Color.WHITE,
                cornerDp = 10
            ) {
                HostDisplayProfileStore.deleteGlobalArPreset(this, preset.presetId)
                armedDeletePresetId = null
                Toast.makeText(this, uiS.presetsDeletedCardToast, Toast.LENGTH_SHORT).show()
                renderPresets()
            }.apply {
                textSize = 14f
                setTypeface(null, Typeface.BOLD)
                setPadding(dp(26), dp(10), dp(26), dp(10))
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.WRAP_CONTENT,
                    FrameLayout.LayoutParams.WRAP_CONTENT,
                    Gravity.CENTER
                )
            }
            deleteOverlay.addView(deleteCenterBtn)
            deleteOverlaysById[preset.presetId] = deleteOverlay
            cardWrapper.addView(deleteOverlay)

            return cardWrapper
        }

        renderPresets = {
            val uiS = AppI18n.s(this)
            listCol.removeAllViews()
            deleteOverlaysById.clear()
            val items = HostDisplayProfileStore.listGlobalArPresets(this)
            if (items.isEmpty()) {
                listCol.addView(TextView(this).apply {
                    text = uiS.presetsEmptyArMsg
                    textSize = 13f
                    setLineSpacing(dp(4).toFloat(), 1.0f)
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    setPadding(dp(4), dp(20), dp(4), dp(20))
                })
            } else {
                for (item in items) {
                    listCol.addView(createPresetTopologyCard(item))
                }
            }
        }

        val canSaveAr = (stCur?.arOnlyMode == true && lastMonitors.any { it.isVirtual })
        val saveBtnLabel = if (canSaveAr) s.presetsSaveCurrentArBtn else s.presetsSaveNeedArBtn
        val saveBtnBg = if (canSaveAr) MonochromeTokens.SURFACE_CONTAINER_HIGH else "#16171A"
        val saveBtnFg = Color.parseColor(if (canSaveAr) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_DISABLED)
        val saveBtnStroke = if (canSaveAr) MonochromeTokens.ACCENT_LIGHT else MonochromeTokens.BORDER_SUBTLE
        val saveCurrentBtn = makeButton(
            saveBtnLabel,
            saveBtnBg,
            saveBtnFg,
            cornerDp = 10,
            strokeHex = saveBtnStroke
        ) {
            val uiS = AppI18n.s(this)
            val nowCanSave = (lastDisplayState?.arOnlyMode == true && lastMonitors.any { it.isVirtual })
            if (!nowCanSave) {
                Toast.makeText(this, uiS.presetsSaveNeedArToast, Toast.LENGTH_LONG).show()
                return@makeButton
            }
            val saved = HostDisplayProfileStore.saveGlobalArPreset(this, hKey, lastMonitors)
            if (saved != null) {
                armedDeletePresetId = null
                Toast.makeText(this, uiS.presetsSavedCardToast, Toast.LENGTH_SHORT).show()
                renderPresets()
                listScroll.post { listScroll.fullScroll(View.FOCUS_UP) }
            }
        }.apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = dp(10) }
        }

        root.addView(saveCurrentBtn)
        root.addView(listScroll)
        renderPresets()

        dialogRef = MaterialAlertDialogBuilder(this)
            .setTitle(s.presetsDialogTitle)
            .setView(root)
            .setPositiveButton(s.closeBtn, null)
            .show()
    }

    private fun toggleDisplayMode() {
        if (isBusyTopology) return
        val ip = currentHost?.ip ?: lastConnectedIp
        if (ip.isEmpty()) return
        val token = currentToken() ?: return
        val cur = lastDisplayState
        val s = AppI18n.s(this)
        if (cur?.vddAvailable == false && !cur.arOnlyMode) {
            showArOnlyVddFallbackDialog()
            return
        }
        val targetArOnly = !(cur?.arOnlyMode ?: false)
        val targetVirtCount = maxOf(1, cur?.virtualCount ?: 1)
        isBusyTopology = true
        statusText.text = if (targetArOnly) s.switchingToArOnly else s.restoringNormalMode
        val defPreset = MonitorControlPrefs.getDefaultVirtualPreset(this)
        val prevVirtualIds = lastMonitors.filter { it.isVirtual }.map { it.id }.toSet()
        val hadVirtualBefore = prevVirtualIds.isNotEmpty() || (cur?.virtualCount ?: 0) > 0
        scope.launch {
            try {
                val oldPhysicalIds = lastMonitors.filter { !it.isVirtual }.map { it.id }
                val st = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.setDisplayMode(
                        ip,
                        Desk2XRProtocol.DEFAULT_TCP_PORT,
                        token,
                        targetArOnly,
                        targetVirtCount,
                        defPreset.width,
                        defPreset.height,
                        defPreset.hz,
                        defPreset.dpi
                    )
                }
                lastDisplayState = st
                updateDisplayControlUi(st)
                if (targetArOnly) {
                    for (pid in oldPhysicalIds) {
                        StreamWindowRegistry.close(this@LauncherActivity, StreamWindowRegistry.buildUri(currentHostKey(), "monitor", pid))
                    }
                    val arAudioHostKey = currentHostKey()
                    if (!AudioBridge.isSpeakerOn(arAudioHostKey)) {
                        prefs.edit().apply {
                            if (arAudioHostKey.isNotEmpty()) putBoolean("speaker_on_$arAudioHostKey", true)
                            putBoolean("speaker_on", true)
                            apply()
                        }
                        AudioBridge.updateConfig(
                            ip, currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT, token, true, AudioBridge.isMicOn(arAudioHostKey), AudioBridge.mutePcOn,
                            context = this@LauncherActivity, hostId = arAudioHostKey,
                            hostName = currentHost?.name ?: ""
                        )
                    }
                }
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                }
                val hKey = currentHostKey()
                for (m in res.monitors) {
                    if (m.isVirtual && (m.id !in prevVirtualIds || (!hadVirtualBefore && targetArOnly))) {
                        MonitorControlPrefs.applyDefaultPresetToNewVirtualMonitor(
                            this@LauncherActivity, m.id, m.width, m.height, hKey
                        )
                    }
                }
                lastMonitors = res.monitors
                lastSources = res
                lastConnectedIp = ip
                HostDisplayProfileStore.saveFromLiveState(this@LauncherActivity, hKey, st.arOnlyMode, res.monitors)
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, hKey, res)
        if (targetArOnly) {
                    openMonitorBatch(ip, currentHostKey(), res.monitors.filter { it.isVirtual }, res.monitors)
                }
                syncSettingsCoordinatorSnapshot()
                renderSources(ip, res)
                updateBulkMonitorButton()
                refreshToggleStates()
                val uiS = AppI18n.s(this@LauncherActivity)
                statusText.text = if (st.arOnlyMode) {
                    AppI18n.fmt(uiS.arOnlyRunningFmt, ip, st.virtualCount)
                } else {
                    AppI18n.fmt(uiS.normalModeRunningFmt, ip, st.physicalActiveCount, st.virtualCount)
                }
            } catch (e: Exception) {
                statusText.text = formatModeSwitchError(e.message ?: "")
            } finally {
                isBusyTopology = false
            }
        }
    }

    private fun formatModeSwitchError(rawMsg: String): String {
        if (rawMsg.contains("secure_desktop_active") || rawMsg.contains("_failed_5")) {
            val isJa = AppI18n.resolvedCode(this) == "ja"
            return if (isJa) {
                "PC側でUACまたはロック画面が表示中のため、完了後にモードを切り替えてください"
            } else {
                "UAC or Lock Screen is active on PC — finish or dismiss it before switching display mode"
            }
        }
        return AppI18n.fmt(AppI18n.s(this).modeSwitchErrorFmt, rawMsg)
    }

    private fun applyTopologyRefreshResult(ip: String, st: DisplayState, res: SourcesResult) {
        lastDisplayState = st
        updateDisplayControlUi(st)
        lastMonitors = res.monitors
        lastSources = res
        lastConnectedIp = ip
        syncSettingsCoordinatorSnapshot()
        StreamWindowRegistry.reconcileWithSources(this, currentHostKey(), res)
        StreamWindowRegistry.notifyHostMonitorLayoutUpdated(currentHostKey(), res.monitors)
        renderSources(ip, res)
        updateBulkMonitorButton()
        refreshToggleStates()
        if (isActivityVisible) {
            refreshThumbnailsNow()
        }
        val h = currentHost
        val uiS = AppI18n.s(this)
        val modeStr = if (st.arOnlyMode) uiS.modeShortArOnly else uiS.modeShortNormal
        statusText.text = AppI18n.fmt(
            uiS.connectedSummaryFmt,
            h?.name ?: ip,
            AppI18n.localizeVia(uiS, h?.via ?: "LAN"),
            modeStr,
            res.monitors.size,
            res.windows.size
        )
    }

    private fun addVirtualMonitor() {
        if (isBusyTopology) return
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        val s = AppI18n.s(this)
        if (ip.isEmpty() || token.isNullOrEmpty()) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        if (lastDisplayState?.vddAvailable == false) {
            showVddRequiredToast(updateStatusBar = true)
            return
        }
        val curVirt = lastDisplayState?.virtualCount ?: lastMonitors.count { it.isVirtual }
        if (curVirt >= 4) {
            Toast.makeText(this, s.maxVirtualMonitorsToast, Toast.LENGTH_SHORT).show()
            return
        }

        isBusyTopology = true
        statusText.text = s.addingVirtualMonitor
        val defPreset = MonitorControlPrefs.getDefaultVirtualPreset(this)
        val prevVirtualIds = lastMonitors.filter { it.isVirtual }.map { it.id }.toSet()
        scope.launch {
            try {
                val st = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.addVirtualMonitor(
                        ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token,
                        defPreset.width, defPreset.height, defPreset.hz, defPreset.dpi
                    )
                }
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                }
                val hKey = currentHostKey()
                for (m in res.monitors) {
                    if (m.isVirtual && m.id !in prevVirtualIds) {
                        MonitorControlPrefs.applyDefaultPresetToNewVirtualMonitor(
                            this@LauncherActivity, m.id, m.width, m.height, hKey
                        )
                    }
                }
                HostDisplayProfileStore.saveFromLiveState(this@LauncherActivity, hKey, st.arOnlyMode, res.monitors)
                applyTopologyRefreshResult(ip, st, res)
            } catch (e: Exception) {
                statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).addVirtualMonitorErrorFmt, e.message ?: "")
            } finally {
                isBusyTopology = false
            }
        }
    }

    private fun deleteVirtualMonitor(monitorId: String) {
        if (isBusyTopology) return
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        val s = AppI18n.s(this)
        if (ip.isEmpty() || token.isNullOrEmpty()) return
        val stNow = lastDisplayState
        if (stNow?.arOnlyMode == true && stNow.virtualCount <= 1) {
            Toast.makeText(this, s.cannotDeleteLastArOnlyToast, Toast.LENGTH_SHORT).show()
            return
        }

        closeAllMonitorSettings()
        StreamWindowRegistry.close(this, StreamWindowRegistry.buildUri(currentHostKey(), "monitor", monitorId))
        isBusyTopology = true
        statusText.text = AppI18n.fmt(s.deletingVirtualMonitorFmt, monitorId)
        scope.launch {
            try {
                val st = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.removeVirtualMonitor(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, monitorId)
                }
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                }
                val hKey = currentHostKey()
                MonitorControlPrefs.clearVirtualMonitorPrefs(this@LauncherActivity, monitorId, hKey)
                HostDisplayProfileStore.saveFromLiveState(this@LauncherActivity, hKey, st.arOnlyMode, res.monitors)
                applyTopologyRefreshResult(ip, st, res)
            } catch (e: Exception) {
                statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).deleteVirtualMonitorErrorFmt, e.message ?: "")
            } finally {
                isBusyTopology = false
            }
        }
    }

    private fun applyMonitorLayoutFromCanvas(specs: List<MonitorPositionSpec>) {
        if (isBusyTopology) return
        val ip = currentHost?.ip ?: lastConnectedIp
        if (ip.isEmpty()) return
        val token = currentToken() ?: return

        closeAllMonitorSettings()
        isBusyTopology = true
        statusText.text = AppI18n.s(this).updatingLayout
        scope.launch {
            try {
                val st = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.setMonitorLayout(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, specs)
                }
                lastDisplayState = st
                updateDisplayControlUi(st)
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                }
                lastMonitors = res.monitors
                lastSources = res
                lastConnectedIp = ip
                HostDisplayProfileStore.saveFromLiveState(this@LauncherActivity, currentHostKey(), st.arOnlyMode, res.monitors)
                syncSettingsCoordinatorSnapshot()
                renderSources(ip, res)
                updateBulkMonitorButton()
                refreshToggleStates()
                val uiS = AppI18n.s(this@LauncherActivity)
                val h = currentHost
                val modeStr = if (st.arOnlyMode) uiS.modeShortArOnly else uiS.modeShortNormal
                statusText.text = AppI18n.fmt(
                    uiS.connectedSummaryFmt,
                    h?.name ?: ip,
                    AppI18n.localizeVia(uiS, h?.via ?: "LAN"),
                    modeStr,
                    res.monitors.size,
                    res.windows.size
                )
            } catch (e: Exception) {
                try {
                    val res = withContext(Dispatchers.IO) {
                        Desk2XRProtocol.fetchSources(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                    }
                    lastMonitors = res.monitors
                    lastSources = res
                    renderSources(ip, res)
                } catch (_: Exception) {
                }
                statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).layoutUpdateErrorFmt, e.message ?: "")
            } finally {
                isBusyTopology = false
            }
        }
    }

    private fun refreshThumbnailsNow() {
        if (!isActivityVisible) return
        val ip = lastConnectedIp
        val mons = lastMonitors
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty() || mons.isEmpty()) return
        scope.launch {
            val fetched = withContext(Dispatchers.IO) {
                val map = HashMap<String, Bitmap>()
                for (m in mons) {
                    val bytes = Desk2XRProtocol.fetchMonitorThumbnail(
                        ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, m.id, 256
                    ) ?: continue
                    val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
                    if (bmp != null) {
                        map[m.id] = bmp
                    }
                }
                map
            }
            if (fetched.isNotEmpty() && isActivityVisible) {
                displayCanvas.updateThumbnails(fetched)
            }
        }
    }

    private fun startThumbnailLoop() {
        scope.launch {
            var tick = 0
            while (isActive) {
                delay(3000)
                if (!isActivityVisible) continue
                tick++
                if (tick % 2 == 0 && !isBusyTopology && currentHost != null && !isManuallyDisconnectedStandby) {
                    syncSourcesQuietly()
                }
                val ip = lastConnectedIp
                val mons = lastMonitors
                val token = currentToken()
                if (ip.isEmpty() || token.isNullOrEmpty() || mons.isEmpty()) continue

                val fetched = withContext(Dispatchers.IO) {
                    val map = HashMap<String, Bitmap>()
                    for (m in mons) {
                        val bytes = Desk2XRProtocol.fetchMonitorThumbnail(
                            ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, m.id, 256
                        ) ?: continue
                        val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
                        if (bmp != null) {
                            map[m.id] = bmp
                        }
                    }
                    map
                }
                if (fetched.isNotEmpty() && isActivityVisible) {
                    displayCanvas.updateThumbnails(fetched)
                    val curStageId = openStageMonitorId
                    if (curStageId != null && fetched.containsKey(curStageId)) {
                        monitorPreviewImage.setImageBitmap(fetched[curStageId])
                    }
                }
            }
        }
    }

    private fun toggleMonitorSettings(monitor: MonitorItem) {
        if (MonitorSettingsCoordinator.activeMonitorId == monitor.id) {
            closeAllMonitorSettings()
        } else {
            openMonitorSettings(monitor)
        }
    }

    private fun openDefaultVirtualPresetSettings() {
        StreamWindowRegistry.closeAllSettingsOverlays()
        openStageMonitorId = MonitorSettingsPageController.PRESET_STAGE_ID
        monitorPreviewImage.setImageDrawable(null)
        monitorSettingsCtrl.bindDefaultVirtualPreset(resetScroll = true) {
            if (isAppSettingsOpen) {
                rebuildAppSettingsPage(preserveNavigation = true)
            }
        }
        monitorSettingsOverlay.visibility = View.VISIBLE
        monitorSettingsOverlay.bringToFront()
    }

    private fun openMonitorSettings(monitor: MonitorItem) {
        syncSettingsCoordinatorSnapshot()
        val uri = StreamWindowRegistry.buildUri(currentHostKey(), "monitor", monitor.id)
        val liveAct = StreamWindowRegistry.getActivity(uri)
        if (liveAct != null) {
            closeStageSettingsOverlay(clearCoordinator = false)
            StreamWindowRegistry.closeAllSettingsOverlays()
            liveAct.showSettingsOverlay(monitor)
            MonitorSettingsCoordinator.setActiveMonitor(monitor.id)
            return
        }

        StreamWindowRegistry.closeAllSettingsOverlays()
        openStageMonitorId = monitor.id
        val cachedBmp = displayCanvas.getThumbnail(monitor.id)
        monitorPreviewImage.setImageBitmap(cachedBmp)
        if (cachedBmp == null) {
            val ip = currentHost?.ip ?: lastConnectedIp
            val token = currentToken()
            if (ip.isNotEmpty() && !token.isNullOrEmpty()) {
                scope.launch {
                    val bmp = withContext(Dispatchers.IO) {
                        val bytes = Desk2XRProtocol.fetchMonitorThumbnail(
                            ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, monitor.id, 512
                        ) ?: return@withContext null
                        BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
                    }
                    if (bmp != null && openStageMonitorId == monitor.id) {
                        displayCanvas.updateThumbnails(mapOf(monitor.id to bmp))
                        monitorPreviewImage.setImageBitmap(bmp)
                    }
                }
            }
        }
        monitorSettingsCtrl.bind(monitor, null, resetScroll = true)
        monitorSettingsOverlay.visibility = View.VISIBLE
        monitorSettingsOverlay.bringToFront()
        MonitorSettingsCoordinator.setActiveMonitor(monitor.id)
    }

    private fun closeStageSettingsOverlay(clearCoordinator: Boolean = true) {
        val prevId = openStageMonitorId
        openStageMonitorId = null
        if (::monitorSettingsOverlay.isInitialized) {
            monitorSettingsOverlay.visibility = View.GONE
            monitorPreviewImage.setImageDrawable(null)
        }
        if (prevId == MonitorSettingsPageController.PRESET_STAGE_ID) {
            if (isAppSettingsOpen) {
                rebuildAppSettingsPage(preserveNavigation = true)
            }
            return
        }
        if (clearCoordinator && prevId != null) {
            MonitorSettingsCoordinator.clearIfMatches(prevId)
        }
    }

    private fun closeAllMonitorSettings() {
        closeStageSettingsOverlay(clearCoordinator = false)
        MonitorSettingsCoordinator.closeEverywhere()
    }

    private fun showAppWindowSettingsDialog(w: WindowItem) {
        val s = AppI18n.s(this)
        val hKey = currentHostKey()
        val uri = StreamWindowRegistry.buildUri(hKey, "window", w.id)
        val liveAct = StreamWindowRegistry.getActivity(uri)
        val touchOn = liveAct?.isTouchEnabled() ?: MonitorControlPrefs.isTouchEnabled(this, "window", w.id, hKey)
        val preferTouch = liveAct?.isPreferTouchModeNow() ?: MonitorControlPrefs.isPreferTouchMode(this, "window", w.id, hKey)
        val aspectLocked = liveAct?.isAspectLockedNow() ?: MonitorControlPrefs.isAspectLocked(this, "window", w.id, hKey)
        val items = arrayOf(
            if (aspectLocked) s.aspectLockOn else s.aspectLockOff,
            AppI18n.fmt(s.inputModeSwitchFmt, if (preferTouch) s.inputModeTouch else s.inputModeMouse),
            if (touchOn) s.screenCtrlOn else s.screenCtrlOff,
            s.native1To1Size,
            s.videoResyncItem
        )
        MaterialAlertDialogBuilder(this)
            .setTitle(AppI18n.fmt(s.winSettingsTitleFmt, w.title))
            .setItems(items) { _, idx ->
                when (idx) {
                    0 -> {
                        MonitorControlPrefs.setAspectLocked(this, "window", w.id, !aspectLocked, hKey)
                        liveAct?.setAspectLockedFromControl(!aspectLocked)
                    }
                    1 -> {
                        MonitorControlPrefs.setPreferTouchMode(this, "window", w.id, !preferTouch, hKey)
                        liveAct?.setPreferTouchModeFromControl(!preferTouch)
                    }
                    2 -> {
                        MonitorControlPrefs.setTouchEnabled(this, "window", w.id, !touchOn, hKey)
                        liveAct?.setTouchEnabledFromControl(!touchOn)
                    }
                    3 -> liveAct?.applyNative1To1FromControl()
                    4 -> liveAct?.requestIdrFromControl()
                }
            }
            .show()
    }

    private fun refreshToggleStates() {
        val src = lastSources ?: return
        if (lastConnectedIp.isEmpty()) return
        syncSettingsCoordinatorSnapshot()
        renderSources(lastConnectedIp, src)
        updateBulkMonitorButton()
        val stageId = openStageMonitorId
        if (stageId != null && stageId != MonitorSettingsPageController.PRESET_STAGE_ID) {
            val mon = src.monitors.firstOrNull { it.id == stageId }
            val uri = StreamWindowRegistry.buildUri(currentHostKey(), "monitor", stageId)
            if (mon == null || StreamWindowRegistry.getActivity(uri) != null) {
                closeStageSettingsOverlay()
            } else {
                monitorSettingsCtrl.bind(mon, null, resetScroll = false)
            }
        }
        val activeId = MonitorSettingsCoordinator.activeMonitorId
        val activeHKey = MonitorSettingsCoordinator.activeHostKey
        if (activeId != null && (activeHKey.isNullOrEmpty() || activeHKey == currentHostKey())) {
            val uri = StreamWindowRegistry.buildUri(currentHostKey(), "monitor", activeId)
            val liveAct = StreamWindowRegistry.getActivity(uri)
            if (liveAct != null) {
                liveAct.refreshSettingsOverlayIfOpen(src.monitors)
            } else if (stageId != activeId) {
                MonitorSettingsCoordinator.clearIfMatches(activeId, currentHostKey())
            }
        }
    }

    private fun renderSources(ip: String, res: SourcesResult) {
        val hostKey = currentHostKey()
        AudioBridge.updatePrimaryMonitorForHost(
            hostKey,
            res.monitors.firstOrNull { it.isPrimary }?.id
        )
        val openMonIds = res.monitors
            .filter { StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(hostKey, "monitor", it.id)) }
            .map { it.id }
            .toSet()
        val accentColor = HostColorStore.colorIntForHost(this, hostKey)
        displayCanvas.setState(res.monitors, openMonIds, accentColor)

        val s = AppI18n.s(this)
        appWindowsToggleBtn.text = AppI18n.fmt(s.appWindowsToggleFmt, res.windows.size, if (isAppWindowsExpanded) "▴" else "▾")

        sourcesContainer.removeAllViews()
        for (w in res.windows) {
            val uri = StreamWindowRegistry.buildUri(hostKey, "window", w.id)
            val isOpen = StreamWindowRegistry.isOpen(this, uri)
            addSourceCard(
                title = w.title,
                sub = w.process,
                isOpen = isOpen,
                extraBtnLabel = s.settingsBtn,
                onExtraClick = { showAppWindowSettingsDialog(w) }
            ) {
                toggleStreamWindow(ip, "window", w.id, w.title, w.width, w.height)
            }
        }
    }

    private fun addSectionTitle(textStr: String) {
        val tv = TextView(this).apply {
            text = textStr
            textSize = 14f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#94A3B8"))
            setPadding(0, dp(10), 0, dp(6))
        }
        sourcesContainer.addView(tv)
    }

    private fun addSourceCard(
        title: String,
        sub: String,
        isOpen: Boolean,
        extraBtnLabel: String? = null,
        onExtraClick: (() -> Unit)? = null,
        onClick: () -> Unit
    ) {
        val card = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = GradientDrawable().apply {
                setColor(Color.parseColor(if (isOpen) MonochromeTokens.SURFACE_CONTAINER_HIGH else MonochromeTokens.SURFACE_CARD_OPAQUE))
                cornerRadius = dp(12).toFloat()
                setStroke(dp(1), Color.parseColor(if (isOpen) "#4A4E58" else MonochromeTokens.BORDER_SUBTLE))
            }
            setPadding(dp(14), dp(10), dp(14), dp(10))
            val lp = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = dp(6) }
            layoutParams = lp
            setOnClickListener { onClick() }
        }
        val textCol = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val tvTitle = TextView(this).apply {
            text = title
            textSize = 15f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
            maxLines = 1
        }
        val tvSub = TextView(this).apply {
            text = sub
            textSize = 12f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
        }
        textCol.addView(tvTitle)
        textCol.addView(tvSub)

        val s = AppI18n.s(this)
        val btnToggle = if (isOpen) {
            makeButton(s.showingOnBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10) { onClick() }
        } else {
            makeButton(s.showingOffBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE) { onClick() }
        }
        card.addView(textCol)
        if (extraBtnLabel != null && onExtraClick != null) {
            card.addView(spacer(8))
            card.addView(makeButton(extraBtnLabel, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE) { onExtraClick() })
        }
        card.addView(spacer(8))
        card.addView(btnToggle)
        sourcesContainer.addView(card)
    }

    private fun areAllMonitorsOpen(ip: String): Boolean {
        if (lastMonitors.isEmpty() || ip.isEmpty()) return false
        val hostKey = currentHostKey()
        return lastMonitors.all { m ->
            StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(hostKey, "monitor", m.id))
        }
    }

    private fun updateBulkMonitorButton() {
        val s = AppI18n.s(this)
        val ip = currentHost?.ip ?: lastConnectedIp
        if (areAllMonitorsOpen(ip)) {
            btnAllMons.text = s.sidebarCloseAllBtn
            stylePillButton(btnAllMons, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10)
        } else {
            btnAllMons.text = s.sidebarOpenAllBtn
            stylePillButton(btnAllMons, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        }
    }

    private fun toggleAllMonitors() {
        val ip = currentHost?.ip ?: lastConnectedIp
        if (lastMonitors.isEmpty() || ip.isEmpty()) {
            Toast.makeText(this, AppI18n.s(this).connectHostFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        val hostKey = currentHostKey()
        if (areAllMonitorsOpen(ip)) {
            for (m in lastMonitors) {
                StreamWindowRegistry.close(this, StreamWindowRegistry.buildUri(hostKey, "monitor", m.id))
            }
        } else {
            openMonitorBatch(ip, hostKey, lastMonitors, lastMonitors)
        }
        refreshToggleStates()
    }

    private fun toggleStreamWindow(ip: String, type: String, id: String, label: String, srcW: Int, srcH: Int) {
        val liveIp = currentHost?.ip?.takeIf { it.isNotEmpty() } ?: ip
        val uri = StreamWindowRegistry.buildUri(currentHostKey(), type, id)
        if (StreamWindowRegistry.isOpen(this, uri)) {
            StreamWindowRegistry.close(this, uri)
        } else {
            openStreamWindow(liveIp, type, id, label, srcW, srcH)
        }
        refreshToggleStates()
    }

    private fun clampNativeBounds(srcW: Int, srcH: Int): Pair<Int, Int> {
        var w = srcW.coerceAtLeast(480)
        var h = srcH.coerceAtLeast(480)
        val minEdge = 480
        if (srcW > 0 && srcH > 0 && (srcW < minEdge || srcH < minEdge)) {
            val up = maxOf(minEdge.toFloat() / srcW.toFloat(), minEdge.toFloat() / srcH.toFloat())
            w = (srcW * up).toInt().coerceAtLeast(minEdge)
            h = (srcH * up).toInt().coerceAtLeast(minEdge)
        }
        val maxW = if (w >= h * 2) 4096 else 3408
        val maxH = 2396
        if (w > maxW || h > maxH) {
            val scale = minOf(maxW.toFloat() / w.toFloat(), maxH.toFloat() / h.toFloat())
            w = (w * scale).toInt().coerceAtLeast(minEdge)
            h = (h * scale).toInt().coerceAtLeast(minEdge)
        }
        return w to h
    }

    private fun encodeOverlayMonitorsJson(monitors: List<MonitorItem>): String {
        val arr = org.json.JSONArray()
        for (m in monitors) {
            arr.put(
                org.json.JSONObject().apply {
                    put("id", m.id)
                    put("x", m.x)
                    put("y", m.y)
                    put("w", m.width)
                    put("h", m.height)
                }
            )
        }
        return arr.toString()
    }

    private fun openMonitorBatch(
        ip: String,
        hostKey: String,
        targetsToOpen: List<MonitorItem>,
        allHostMonitors: List<MonitorItem>,
    ) {
        val pendingTargets = targetsToOpen.filter {
            !StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(hostKey, "monitor", it.id))
        }
        if (pendingTargets.isEmpty()) return
        val resultingCount = StreamWindowRegistry.openMonitorCountForHost(hostKey) + pendingTargets.size
        for (m in pendingTargets) {
            val lbl = "Monitor ${m.id}: ${m.name}"
            openStreamWindow(
                ip = ip,
                type = "monitor",
                id = m.id,
                label = lbl,
                srcW = m.width,
                srcH = m.height,
                batchResultingMonitorCount = resultingCount,
                overlayMonitors = allHostMonitors,
            )
        }
    }

    private fun openStreamWindow(
        ip: String,
        type: String,
        id: String,
        label: String,
        srcW: Int,
        srcH: Int,
        batchResultingMonitorCount: Int? = null,
        overlayMonitors: List<MonitorItem> = lastMonitors,
    ) {
        val liveIp = currentHost?.ip?.takeIf { it.isNotEmpty() } ?: ip
        val token = currentToken() ?: return
        val hKey = currentHostKey()
        val uri = StreamWindowRegistry.buildUri(hKey, type, id)
        if (StreamWindowRegistry.isOpen(this, uri)) return
        val alreadyOpenMons = StreamWindowRegistry.openMonitorCountForHost(hKey)
        val resultingMons = batchResultingMonitorCount ?: (if (type == "monitor") alreadyOpenMons + 1 else 0)
        val showPlacementOverlay = (type == "monitor" && resultingMons >= 2 && overlayMonitors.size >= 2)
        val (boundW, boundH) = clampNativeBounds(srcW, srcH)
        val seq = StreamWindowRegistry.markLaunching(uri)
        val intent = Intent(this, StreamWindowActivity::class.java).apply {
            data = uri
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            putExtra("launchSeq", seq)
            putExtra("ip", liveIp)
            putExtra("hostId", currentHost?.hostId ?: "")
            putExtra("hostName", currentHost?.name ?: "")
            putExtra("isUsbWired", currentHost?.isUsbWired == true || liveIp == "127.0.0.1")
            putExtra("port", currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT)
            putExtra("token", token)
            putExtra("type", type)
            putExtra("id", id)
            putExtra("label", label)
            putExtra("fps", selectedFps)
            putExtra("bitrate", selectedBitrateMbps * 1_000_000)
            putExtra("codec", selectedCodec)
            putExtra("srcWidth", srcW)
            putExtra("srcHeight", srcH)
            putExtra("is_primary", type == "monitor" && overlayMonitors.firstOrNull { it.id == id }?.isPrimary == true)
            putExtra("showPlacementOverlay", showPlacementOverlay)
            if (showPlacementOverlay) {
                putExtra("overlayMonitorsJson", encodeOverlayMonitorsJson(overlayMonitors))
            }
        }
        val opts = android.app.ActivityOptions.makeBasic().apply {
            launchBounds = android.graphics.Rect(0, 0, boundW, boundH)
        }
        startActivity(intent, opts.toBundle())
    }
}
