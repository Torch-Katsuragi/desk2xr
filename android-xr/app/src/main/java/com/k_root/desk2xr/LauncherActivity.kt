package com.k_root.desk2xr

import android.Manifest
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.media.AudioManager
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
import androidx.appcompat.app.AppCompatActivity
import com.google.android.material.dialog.MaterialAlertDialogBuilder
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
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private lateinit var prefs: android.content.SharedPreferences

    private lateinit var hostSelectorBtn: Button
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
    private lateinit var spkBtn: Button
    private lateinit var micBtn: Button
    private lateinit var pcKbBtn: Button
    private lateinit var hostUpdateBanner: LinearLayout
    private lateinit var hostUpdateBannerText: TextView
    private lateinit var hostUpdateActionBtn: Button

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
    private var isBusyTopology = false
    private var isAppWindowsExpanded = false
    private var isActivityVisible = false
    private var isAppSettingsOpen = false
    private var savedAppSettingsCatId: String = "display"
    private var savedAppSettingsSubPageId: String? = null
    private var openStageMonitorId: String? = null
    private var isOnboardingShown = false
    private var pendingImePickerOnResume = false
    private val quietSyncInFlight = java.util.concurrent.atomic.AtomicBoolean(false)
    private var lastSourcesSyncMs = 0L
    private val restoringHostKeys = HashSet<String>()

    private val registryListener: () -> Unit = {
        refreshToggleStates()
        updateHostSwitcherChipsUi()
    }
    private val audioListener: () -> Unit = {
        updateAudioControlUi()
        updateHostSwitcherChipsUi()
    }
    private val pcKbListener: () -> Unit = {
        updatePcKbControlUi()
        updateHostSwitcherChipsUi()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences("desk2xr_prefs", MODE_PRIVATE)
        AppI18n.init(this)
        AudioBridge.setBoostDb(prefs.getInt("audio_boost_db", 6))
        AudioBridge.setMutePcPref(prefs.getBoolean("mute_pc_on", true))
        selectedBitrateMbps = prefs.getInt("selected_bitrate_mbps", 50)
        selectedCodec = prefs.getString("selected_codec", "hevc10") ?: "hevc10"
        StreamWindowRegistry.purgeZombieTasks(this)
        handleControlIntent(intent)
        buildUi()
        StreamWindowRegistry.addListener(registryListener)
        StreamWindowRegistry.onSourceInvalidated = { invalidatedKey ->
            updateHostSwitcherChipsUi()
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
                openStreamWindow(ip, "monitor", m.id, "Monitor ${m.id}: ${m.name}", m.width, m.height)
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
    }

    override fun onResume() {
        super.onResume()
        isActivityVisible = true
        StreamWindowRegistry.purgeZombieTasks(this)
        refreshToggleStates()
        updateAudioControlUi()
        updatePcKbControlUi()
        if (currentHost != null && System.currentTimeMillis() - lastSourcesSyncMs > 2500L) {
            syncSourcesQuietly()
        }
        if (isAppSettingsOpen) {
            rebuildAppSettingsPage(preserveNavigation = true)
        }
        if (pendingImePickerOnResume) {
            pendingImePickerOnResume = false
            if (PcKeyboardBridge.isImeEnabled(this)) {
                PcKeyboardBridge.saveCurrentImeIfExternal(this)
                val switched = PcKeyboardBridge.trySelectImeSilently(this)
                startPcKbCapture(clipOnly = false)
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
        }
    }

    override fun onStop() {
        super.onStop()
        isActivityVisible = false
    }

    override fun onDestroy() {
        super.onDestroy()
        MonitorSettingsCoordinator.onActiveMonitorChanged = null
        MonitorSettingsCoordinator.onRequestOpenDisplay = null
        MonitorSettingsCoordinator.onRequestDeleteVirtual = null
        MonitorSettingsCoordinator.onStatusMessage = null
        StreamWindowRegistry.onSourceInvalidated = null
        StreamWindowRegistry.removeListener(registryListener)
        AudioBridge.removeListener(audioListener)
        PcKeyboardBridge.removeListener(pcKbListener)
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

        // Connection bar (PC Selector - no manual IP entry required)
        val connRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(10), 0, dp(8))
        }
        hostSelectorBtn = makeButton(
            s.pcSearchingBtn,
            MonochromeTokens.SURFACE_CARD_OPAQUE,
            Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
            cornerDp = 12,
            strokeHex = MonochromeTokens.BORDER_SUBTLE
        ) {
            showHostPickerDialog()
        }.apply {
            gravity = Gravity.START or Gravity.CENTER_VERTICAL
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val btnQr = makeButton(
            s.qrPairBtn,
            MonochromeTokens.SURFACE_CONTAINER_HIGH,
            Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
            cornerDp = 12,
            strokeHex = MonochromeTokens.BORDER_SUBTLE
        ) { launchQrScanner() }
        val btnConnect = makeButton(
            s.reloadBtn,
            MonochromeTokens.SURFACE_CARD_OPAQUE,
            Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
            cornerDp = 12,
            strokeHex = MonochromeTokens.BORDER_SUBTLE
        ) { refreshOrAutoConnect() }
        connRow.addView(hostSelectorBtn)
        connRow.addView(spacer(8))
        connRow.addView(btnQr)
        connRow.addView(spacer(8))
        connRow.addView(btnConnect)
        root.addView(connRow)

        hostTabsRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        hostTabsScroll = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            visibility = View.GONE
            setPadding(0, 0, 0, dp(6))
            addView(hostTabsRow)
        }
        root.addView(hostTabsScroll)
        updateHostSwitcherChipsUi()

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
            startRemoteHostUpdate()
        }
        hostUpdateBanner.addView(hostUpdateBannerText)
        hostUpdateBanner.addView(spacer(8))
        hostUpdateBanner.addView(hostUpdateActionBtn)
        root.addView(hostUpdateBanner)
        updateHostUpdateBannerUi()

        // Single Quick Settings Row (live session controls only)
        val quickRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(2), 0, dp(8))
        }
        modeBtn = makeButton(s.modeQuickNormalBtn, MonochromeTokens.SURFACE_CARD_OPAQUE, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE) {
            toggleDisplayMode()
        }
        addVirtMonBtn = makeButton(s.addVirtualMonitorBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE) {
            addVirtualMonitor()
        }
        btnAllMons = makeButton(s.expandAllMonitorsBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE) {
            toggleAllMonitors()
        }
        spkBtn = makeButton(s.pcAudioOff, MonochromeTokens.SURFACE_CARD_OPAQUE, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE) {
            onSpkButtonClicked()
        }
        micBtn = makeButton(s.micQuickOff, MonochromeTokens.SURFACE_CARD_OPAQUE, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE) {
            onMicButtonClicked()
        }
        pcKbBtn = makeButton(s.pcKbOffBtn, MonochromeTokens.SURFACE_CARD_OPAQUE, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE) {
            onPcKbButtonClicked()
        }
        quickRow.addView(modeBtn)
        quickRow.addView(spacer(6))
        quickRow.addView(addVirtMonBtn)
        quickRow.addView(spacer(6))
        quickRow.addView(btnAllMons)
        quickRow.addView(spacer(6))
        quickRow.addView(spkBtn)
        quickRow.addView(spacer(6))
        quickRow.addView(micBtn)
        quickRow.addView(spacer(6))
        quickRow.addView(pcKbBtn)
        val quickScroll = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            addView(quickRow)
        }
        root.addView(quickScroll)

        statusText = TextView(this).apply {
            text = s.searchingHosts
            textSize = 12.5f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            setPadding(0, 0, 0, dp(8))
        }
        root.addView(statusText)

        // Main Centerpiece: 2D Spatial Display Topology Canvas + Onboarding Card
        displayStageFrame = FrameLayout(this).apply {
            minimumHeight = dp(260)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f
            )
        }
        displayCanvas = DisplayCanvasView(this).apply {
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
        root.addView(displayStageFrame)

        // Collapsible bottom strip for individual App Windows
        appWindowsToggleBtn = makeButton(
            AppI18n.fmt(s.appWindowsToggleFmt, 0, "▾"),
            MonochromeTokens.SURFACE_CARD_OPAQUE,
            Color.parseColor(MonochromeTokens.TEXT_SECONDARY),
            cornerDp = 10,
            strokeHex = MonochromeTokens.BORDER_SUBTLE
        ) {
            val st = AppI18n.s(this)
            isAppWindowsExpanded = !isAppWindowsExpanded
            appWindowsScroll.visibility = if (isAppWindowsExpanded) View.VISIBLE else View.GONE
            val cnt = lastSources?.windows?.size ?: 0
            appWindowsToggleBtn.text = AppI18n.fmt(st.appWindowsToggleFmt, cnt, if (isAppWindowsExpanded) "▴" else "▾")
        }.apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = dp(8) }
        }
        root.addView(appWindowsToggleBtn)

        appWindowsScroll = ScrollView(this).apply {
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(150)
            ).apply { topMargin = dp(6) }
        }
        sourcesContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        appWindowsScroll.addView(sourcesContainer)
        root.addView(appWindowsScroll)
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

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_BACK) {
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
        return super.dispatchKeyEvent(event)
    }

    private fun openAppSettings(initialCategoryId: String? = null) {
        closeAllMonitorSettings()
        isAppSettingsOpen = true
        rebuildAppSettingsPage(preserveNavigation = false, initialCategoryId = initialCategoryId)
        appSettingsPage.rootLayout.visibility = View.VISIBLE
        appSettingsPage.rootLayout.bringToFront()
    }

    private fun closeAppSettings() {
        isAppSettingsOpen = false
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
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                    )
                    val codecs = listOf("hevc10", "hevc", "h264")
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
                                prefs.edit().putString("selected_codec", selectedCodec).apply()
                                syncSettingsCoordinatorSnapshot()
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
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
                summary = formatBoostLabel(AudioBridge.boostDb)
            ) { pane ->
                pane.addSection(s.appSettingsSecAudio) {
                    val dbs = listOf(0, 6, 12)
                    addExpandableChoiceRow(
                        id = "audio_boost",
                        title = s.pcAudioBoostTitle,
                        summary = formatBoostLabel(AudioBridge.boostDb),
                        choices = dbs.map { dbVal ->
                            ExpandableChoiceItem(
                                title = formatBoostLabel(dbVal),
                                selected = (dbVal == AudioBridge.boostDb)
                            ) {
                                prefs.edit().putInt("audio_boost_db", dbVal).apply()
                                AudioBridge.setBoostDb(dbVal)
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                    )
                    addSwitchRow(
                        title = s.mutePcWhenPlayingTitle,
                        summary = s.mutePcWhenPlayingSummary,
                        checked = AudioBridge.mutePcOn
                    ) { next ->
                        prefs.edit().putBoolean("mute_pc_on", next).apply()
                        AudioBridge.setMutePcPref(next)
                        if (AudioBridge.speakerOn || AudioBridge.micOn) {
                            applyAudioToggle(AudioBridge.speakerOn, AudioBridge.micOn, next)
                        }
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
                }
                pane.addSection(s.appSettingsSecKeyboard) {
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
            },
            SettingsTwoPaneView.CategorySpec(
                id = "connection",
                icon = SettingsIcon.CONNECTION,
                title = s.appSettingsCatConnection,
                summary = hostSummary
            ) { pane ->
                val saved = HostStore.loadAll(prefs)
                val onlineIds = discoveredHosts.map { it.hostId }.toSet()
                val offlineSaved = saved.filter { sh ->
                    sh.hostId !in onlineIds && discoveredHosts.none { d -> sh.addresses.any { it in d.addresses } }
                }
                pane.addSection(s.appSettingsSecPcs) {
                    if (discoveredHosts.isEmpty() && offlineSaved.isEmpty()) {
                        addActionRow(
                            title = s.connectedPcNotConnected,
                            summary = s.noHostFoundMsg,
                            enabled = false
                        ) {}
                    } else {
                        for (h in discoveredHosts) {
                            val paired = !HostStore.findToken(prefs, h).isNullOrEmpty()
                            val isCur = currentHost?.hostId == h.hostId && lastConnectedIp == h.ip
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
                        for (sh in offlineSaved) {
                            addActionRow(
                                title = sh.name,
                                summary = AppI18n.fmt(
                                    s.pcStatusOfflineSavedFmt,
                                    sh.addresses.firstOrNull() ?: sh.hostId
                                )
                            ) {
                                scope.launch {
                                    val uiS = AppI18n.s(this@LauncherActivity)
                                    statusText.text = AppI18n.fmt(uiS.tryingConnectFmt, sh.name)
                                    val probed = HostDiscovery.probeSavedHostFast(sh, 1000)
                                    if (probed != null) {
                                        connectToHost(probed)
                                        rebuildAppSettingsPage(preserveNavigation = true)
                                    } else {
                                        val failMsg = AppI18n.fmt(uiS.connectFailedFmt, sh.name)
                                        statusText.text = failMsg
                                        MaterialAlertDialogBuilder(this@LauncherActivity)
                                            .setTitle(AppI18n.fmt(uiS.pcForgetConfirmTitleFmt, sh.name))
                                            .setMessage(uiS.pcForgetConfirmMsg)
                                            .setPositiveButton(uiS.pcForgetBtn) { _, _ ->
                                                HostStore.removeHost(prefs, sh.hostId, sh.addresses)
                                                Toast.makeText(
                                                    this@LauncherActivity,
                                                    AppI18n.fmt(uiS.pcRemovedToastFmt, sh.name),
                                                    Toast.LENGTH_SHORT
                                                ).show()
                                                updateHostSwitcherChipsUi()
                                                rebuildAppSettingsPage(preserveNavigation = true)
                                            }
                                            .setNegativeButton(uiS.cancelBtn, null)
                                            .show()
                                    }
                                }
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
                }
                if (currentHost != null || lastConnectedIp.isNotEmpty()) {
                    val hKey = currentHostKey()
                    val hName = currentHost?.name ?: hKey
                    val savedProf = HostDisplayProfileStore.load(this@LauncherActivity, hKey)
                    val autoRestoreOn = HostDisplayProfileStore.isAutoRestoreEnabled(this@LauncherActivity, hKey)
                    val profSummary = if (savedProf == null) {
                        s.autoRestoreProfileNone
                    } else {
                        val modeShort = if (savedProf.arOnlyMode) s.modeShortArOnly else s.modeShortNormal
                        val resDetail = if (savedProf.virtualMonitors.isEmpty()) {
                            ""
                        } else {
                            " (" + savedProf.virtualMonitors.joinToString(", ") { "${it.width}×${it.height}" } + ")"
                        }
                        AppI18n.fmt(s.autoRestoreProfileSavedFmt, modeShort, savedProf.virtualMonitors.size, resDetail)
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
                            HostDisplayProfileStore.saveFromLiveState(
                                this@LauncherActivity,
                                hKey,
                                lastDisplayState?.arOnlyMode ?: false,
                                lastMonitors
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
                            enabled = (savedProf != null && lastDisplayState?.vddAvailable == true && !isBusyTopology)
                        ) {
                            closeAppSettings()
                            applySavedProfileForCurrentHost()
                        }
                        addActionRow(
                            title = s.clearSavedProfileBtn,
                            summary = hName,
                            destructive = true,
                            enabled = (savedProf != null)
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
        updateAudioControlUi()
        updatePcKbControlUi()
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
    }

    private fun updateHostSelectorUi(connected: Boolean) {
        val s = AppI18n.s(this)
        val h = currentHost
        hostSelectorBtn.text = when {
            h != null && connected -> AppI18n.fmt(s.pcConnectedFmt, h.name, AppI18n.localizeVia(s, h.via))
            h != null -> AppI18n.fmt(s.pcDisconnectedFmt, h.name, AppI18n.localizeVia(s, h.via))
            else -> s.pcSelectPromptBtn
        }
        updateHostSwitcherChipsUi()
    }

    private fun updateHostSwitcherChipsUi() {
        if (!::hostTabsScroll.isInitialized || !::hostTabsRow.isInitialized) return
        val s = AppI18n.s(this)
        val savedPaired = HostStore.loadAll(prefs).filter { !it.token.isNullOrEmpty() }
        val merged = LinkedHashMap<String, Pair<DiscoveredHost?, SavedHost?>>()
        val curH = currentHost
        val curKey = currentHostKey()
        if (curH != null && curKey.isNotEmpty() && !HostStore.findToken(prefs, curH).isNullOrEmpty()) {
            merged[curKey] = curH to savedPaired.firstOrNull { it.hostId == curKey }
        }
        for (d in discoveredHosts) {
            if (HostStore.findToken(prefs, d).isNullOrEmpty()) continue
            val prev = merged[d.hostId]
            merged[d.hostId] = d to (prev?.second ?: savedPaired.firstOrNull { it.hostId == d.hostId })
        }
        for (sh in savedPaired) {
            if (!merged.containsKey(sh.hostId)) {
                merged[sh.hostId] = null to sh
            }
        }
        val activeKeys = StreamWindowRegistry.activeHostKeys()
        if (merged.size < 2 && activeKeys.size < 2) {
            hostTabsScroll.visibility = View.GONE
            return
        }
        hostTabsScroll.visibility = View.VISIBLE
        hostTabsRow.removeAllViews()
        var first = true
        for ((key, pair) in merged) {
            if (!first) hostTabsRow.addView(spacer(6))
            first = false
            val disc = pair.first
            val sav = pair.second
            val baseName = disc?.name ?: sav?.name ?: key
            val openCnt = StreamWindowRegistry.openCountForHost(key)
            val hasMediaOrInput = (AudioBridge.isActiveForHost(key) && (AudioBridge.speakerOn || AudioBridge.micOn)) ||
                (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForHost(key))
            val isCur = (curKey == key)
            val label = buildString {
                append(baseName)
                if (openCnt > 0) append(" ($openCnt)")
                if (hasMediaOrInput) append(" •")
            }
            val bgHex = when {
                isCur -> MonochromeTokens.ACCENT_LIGHT
                openCnt > 0 || hasMediaOrInput -> MonochromeTokens.SURFACE_CONTAINER_HIGH
                else -> MonochromeTokens.SURFACE_CARD_OPAQUE
            }
            val fgColor = when {
                isCur -> Color.parseColor(MonochromeTokens.ON_ACCENT_DARK)
                openCnt > 0 || hasMediaOrInput -> Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
                else -> Color.parseColor(MonochromeTokens.TEXT_SECONDARY)
            }
            val strokeHex = when {
                isCur -> MonochromeTokens.ACCENT_LIGHT
                openCnt > 0 || hasMediaOrInput -> MonochromeTokens.ACCENT_LIGHT
                else -> MonochromeTokens.BORDER_SUBTLE
            }
            val chip = makeButton(label, bgHex, fgColor, cornerDp = 10, strokeHex = strokeHex) {
                if (isCur) return@makeButton
                if (disc != null) {
                    connectToHost(disc)
                } else if (sav != null) {
                    scope.launch {
                        statusText.text = AppI18n.fmt(s.tryingConnectFmt, sav.name)
                        val probed = HostDiscovery.probeSavedHostFast(sav, 900)
                        if (probed != null) {
                            connectToHost(probed)
                        } else {
                            val failMsg = AppI18n.fmt(AppI18n.s(this@LauncherActivity).connectFailedFmt, sav.name)
                            statusText.text = failMsg
                            Toast.makeText(this@LauncherActivity, failMsg, Toast.LENGTH_SHORT).show()
                        }
                    }
                }
            }
            hostTabsRow.addView(chip)
        }
    }

    private fun updateHostUpdateBannerUi() {
        if (!::hostUpdateBanner.isInitialized) return
        val s = AppI18n.s(this)
        val u = hostUpdateStatus
        val inProg = isHostUpdatePolling ||
            u.state == "downloading" || u.state == "verifying" || u.state == "installing"
        val show = u.updateAvailable || inProg || (u.state == "error" && u.error.isNotEmpty())
        if (!show) {
            hostUpdateBanner.visibility = View.GONE
            return
        }
        hostUpdateBanner.visibility = View.VISIBLE
        val targetVer = u.latestVersion.ifEmpty { "?" }
        val curVer = u.version.ifEmpty { currentHost?.version ?: "?" }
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

    private fun startRemoteHostUpdate() {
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
                    Desk2XRProtocol.applyHostUpdate(h.ip, h.port, tok)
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
                    if (targetVer.isNotEmpty() && info.version == targetVer) {
                        completedInfo = info
                        break
                    }
                    if (sawDrop && u.state == "idle" && !u.updateAvailable) {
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
        } else {
            autoDiscoverAndLoad()
        }
    }

    private fun autoDiscoverAndLoad() {
        val s = AppI18n.s(this)
        HostStore.migrateLegacyPrefs(prefs)
        hostSelectorBtn.text = s.pcSearchingBtn
        statusText.text = s.searchingHosts
        scope.launch {
            val lastSaved = HostStore.getLastHost(prefs)
            if (lastSaved != null && !lastSaved.token.isNullOrEmpty()) {
                val fastHost = HostDiscovery.probeSavedHostFast(lastSaved, 650)
                if (fastHost != null) {
                    HostStore.upsertHost(prefs, fastHost, lastSaved.token, setAsLast = true)
                    connectToHost(fastHost)
                    // Quietly refresh nearby hosts cache for picker
                    launch {
                        val allSaved = HostStore.loadAll(prefs)
                        val found = HostDiscovery.discoverAll(this@LauncherActivity, allSaved, includeSubnetSweepFallback = false)
                        if (found.isNotEmpty()) {
                            discoveredHosts = found
                        }
                    }
                    return@launch
                }
            }

            val allSaved = HostStore.loadAll(prefs)
            val found = HostDiscovery.discoverAll(this@LauncherActivity, allSaved, includeSubnetSweepFallback = true)
            discoveredHosts = found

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

    private fun connectToHost(host: DiscoveredHost) {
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
                HostStore.upsertHost(prefs, activeHost, activeToken, setAsLast = true)
                lastMonitors = finalRes.monitors
                lastSources = finalRes
                lastConnectedIp = activeHost.ip
                lastSourcesSyncMs = System.currentTimeMillis()
                val activeOtherAudio = AudioBridge.isActiveForOtherHost(activeHostKey)
                if (!activeOtherAudio) {
                    val wantSpk = AudioBridge.speakerOn || prefs.getBoolean("speaker_on", false) || (finalSt?.arOnlyMode == true)
                    if (wantSpk) {
                        prefs.edit().putBoolean("speaker_on", true).apply()
                    }
                    if (wantSpk || AudioBridge.micOn) {
                        AudioBridge.updateConfig(
                            activeHost.ip, activeHost.port, activeToken ?: "",
                            wantSpk, AudioBridge.micOn, AudioBridge.mutePcOn,
                            context = this@LauncherActivity, hostId = activeHostKey,
                            hostName = activeHost.name
                        )
                        if (wantSpk) warnIfHeadsetMediaVolumeLow()
                    }
                }
                showOnboardingCard(false)
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, currentHostKey(), finalRes)
                if (didAutoRestore && finalSt?.arOnlyMode == true && StreamWindowRegistry.openCountForHost(activeHostKey) == 0) {
                    for (m in finalRes.monitors.filter { it.isVirtual }) {
                        val uri = StreamWindowRegistry.buildUri(activeHostKey, "monitor", m.id)
                        if (!StreamWindowRegistry.isOpen(this@LauncherActivity, uri)) {
                            openStreamWindow(activeHost.ip, "monitor", m.id, "Monitor ${m.id}: ${m.name}", m.width, m.height)
                        }
                    }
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
                renderSources(activeHost.ip, finalRes)
                updateBulkMonitorButton()
                updateHostSelectorUi(connected = true)
                updateAudioControlUi()
                updatePcKbControlUi()
                refreshToggleStates()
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
                updateHostSelectorUi(connected = false)
                if (lastMonitors.isEmpty()) showOnboardingCard(true)
                statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).connectErrorFmt, host.name, e.message ?: "")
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
                    updateHostSwitcherChipsUi()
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
            val saved = HostStore.loadAll(prefs)
            val savedById = saved.associateBy { it.hostId }
            val onlineIds = discoveredHosts.map { it.hostId }.toSet()
            val curKey = currentHostKey()

            val offlineSaved = saved.filter { sh ->
                sh.hostId !in onlineIds && discoveredHosts.none { d -> sh.addresses.any { it in d.addresses } }
            }

            data class PickerEntry(
                val key: String,
                val name: String,
                val disc: DiscoveredHost?,
                val sav: SavedHost?,
                val paired: Boolean,
                val isCur: Boolean,
                val openCnt: Int,
            )

            val merged = LinkedHashMap<String, PickerEntry>()
            for (d in discoveredHosts) {
                val sav = savedById[d.hostId] ?: saved.firstOrNull { sh -> d.addresses.any { it in sh.addresses } }
                val paired = !HostStore.findToken(prefs, d).isNullOrEmpty()
                val isCur = currentHost?.hostId == d.hostId && (lastConnectedIp == d.ip || lastConnectedIp.isEmpty())
                val openCnt = StreamWindowRegistry.openCountForHost(d.hostId)
                merged[d.hostId] = PickerEntry(d.hostId, d.name, d, sav, paired, isCur, openCnt)
            }
            for (sh in offlineSaved) {
                val paired = !sh.token.isNullOrEmpty()
                val isCur = curKey == sh.hostId && currentHost != null
                val openCnt = StreamWindowRegistry.openCountForHost(sh.hostId)
                merged[sh.hostId] = PickerEntry(sh.hostId, sh.name, null, sh, paired, isCur, openCnt)
            }

            val activeEntries = merged.values.filter { it.isCur || it.openCnt > 0 }
            val pairedEntries = merged.values.filter { !it.isCur && it.openCnt == 0 && it.paired }
            val unpairedEntries = merged.values.filter { !it.isCur && it.openCnt == 0 && !it.paired }

            if (activeEntries.isNotEmpty()) {
                addSectionHeader(uiS.pcSecActive)
                for (e in activeEntries) {
                    val d = e.disc
                    val ipPart = d?.ip ?: e.sav?.addresses?.firstOrNull() ?: ""
                    val routeStr = if (d != null) {
                        val v = AppI18n.localizeVia(uiS, d.via)
                        if (ipPart.isNotEmpty()) "$v • $ipPart" else v
                    } else ipPart
                    val statusParts = ArrayList<String>()
                    if (e.isCur) {
                        statusParts.add(AppI18n.fmt(uiS.pcStatusCurrentTargetFmt, routeStr))
                    } else if (d != null) {
                        statusParts.add(AppI18n.fmt(uiS.pcStatusOnlineReadyFmt, routeStr))
                    } else {
                        statusParts.add(AppI18n.fmt(uiS.pcStatusOfflineSavedFmt, ipPart))
                    }
                    if (e.openCnt > 0) {
                        statusParts.add(AppI18n.fmt(uiS.pcStatusWindowsOpenFmt, e.openCnt))
                    }
                    addHostRow(
                        title = e.name,
                        subtitle = statusParts.joinToString("  |  "),
                        isActiveHighlight = e.isCur,
                        dotColorHex = if (d != null) "#34D399" else "#94A3B8",
                        onForget = null
                    ) {
                        if (d != null) {
                            connectToHost(d)
                        } else if (e.sav != null) {
                            scope.launch {
                                statusText.text = AppI18n.fmt(uiS.tryingConnectFmt, e.sav.name)
                                val probed = HostDiscovery.probeSavedHostFast(e.sav, 1000)
                                if (probed != null) connectToHost(probed)
                                else statusText.text = AppI18n.fmt(uiS.connectFailedFmt, e.sav.name)
                            }
                        }
                    }
                }
            }

            if (pairedEntries.isNotEmpty()) {
                addSectionHeader(uiS.pcSecPaired)
                for (e in pairedEntries) {
                    val d = e.disc
                    val sav = e.sav
                    val ipPart = d?.ip ?: sav?.addresses?.firstOrNull() ?: ""
                    val sub = if (d != null) {
                        val v = AppI18n.localizeVia(uiS, d.via)
                        val routeStr = if (ipPart.isNotEmpty()) "$v • $ipPart" else v
                        AppI18n.fmt(uiS.pcStatusOnlineReadyFmt, routeStr)
                    } else {
                        AppI18n.fmt(uiS.pcStatusOfflineSavedFmt, ipPart.ifEmpty { e.key })
                    }
                    val forgetFn: (() -> Unit)? = if (sav != null || !e.key.isEmpty()) {
                        {
                            confirmForgetSavedHost(
                                e.key,
                                e.name,
                                ((sav?.addresses ?: emptyList()) + listOfNotNull(d?.ip)).distinct()
                            )
                        }
                    } else null
                    addHostRow(
                        title = e.name,
                        subtitle = sub,
                        isActiveHighlight = false,
                        dotColorHex = if (d != null) "#38BDF8" else "#64748B",
                        onForget = forgetFn
                    ) {
                        if (d != null) {
                            connectToHost(d)
                        } else if (sav != null) {
                            scope.launch {
                                val uS = AppI18n.s(this@LauncherActivity)
                                statusText.text = AppI18n.fmt(uS.tryingConnectFmt, sav.name)
                                val probed = HostDiscovery.probeSavedHostFast(sav, 1000)
                                if (probed != null) {
                                    connectToHost(probed)
                                } else {
                                    statusText.text = AppI18n.fmt(uS.connectFailedFmt, sav.name)
                                }
                            }
                        }
                    }
                }
            }

            if (unpairedEntries.isNotEmpty()) {
                addSectionHeader(uiS.pcSecNearbyUnpaired)
                for (e in unpairedEntries) {
                    val d = e.disc ?: continue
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

            if (activeEntries.isEmpty() && pairedEntries.isEmpty() && unpairedEntries.isEmpty()) {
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
                val updatedSaved = HostStore.loadAll(prefs)
                scanStatusView.text = AppI18n.fmt(
                    AppI18n.s(this@LauncherActivity).pcPickerScanDoneFmt,
                    discoveredHosts.size,
                    updatedSaved.size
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
                s.qrPairBtn,
                MonochromeTokens.ACCENT_LIGHT,
                Color.parseColor(MonochromeTokens.ON_ACCENT_DARK),
                cornerDp = 10
            ) {
                dialogRef?.dismiss()
                launchQrScanner()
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
            val savedNow = HostStore.loadAll(prefs)
            scanStatusView.text = AppI18n.fmt(s.pcPickerScanDoneFmt, discoveredHosts.size, savedNow.size)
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
            applyAudioToggle(AudioBridge.speakerOn, true, AudioBridge.mutePcOn)
        } else if (requestCode == 1001) {
            Toast.makeText(this, s.micPermDeniedToast, Toast.LENGTH_SHORT).show()
        } else if (requestCode == 1002 && grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
            QrScannerDialog(this) { payload -> pairWithQrPayload(payload) }.show()
        } else if (requestCode == 1002) {
            Toast.makeText(this, s.camPermRequiredToast, Toast.LENGTH_SHORT).show()
        }
    }

    private fun showOnboardingCard(show: Boolean) {
        isOnboardingShown = show
        if (::onboardingCard.isInitialized) {
            onboardingCard.visibility = if (show) View.VISIBLE else View.GONE
        }
    }

    private fun launchQrScanner() {
        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.CAMERA), 1002)
            return
        }
        QrScannerDialog(this) { payload ->
            pairWithQrPayload(payload)
        }.show()
    }

    private fun pairWithQrPayload(payload: QrPairPayload) {
        if (payload.recommendedCodec in listOf("hevc10", "hevc", "h264")) {
            selectedCodec = payload.recommendedCodec!!
            prefs.edit().putString("selected_codec", selectedCodec).apply()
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
                if (pr.recommendedCodec in listOf("hevc10", "hevc", "h264")) {
                    selectedCodec = pr.recommendedCodec!!
                    prefs.edit().putString("selected_codec", selectedCodec).apply()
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
        val st = lastDisplayState
        if (ip.isEmpty() || token.isNullOrEmpty() || st == null || isBusyTopology) return
        val hKey = currentHostKey()
        val prof = HostDisplayProfileStore.load(this, hKey) ?: return
        isBusyTopology = true
        restoringHostKeys.add(hKey)
        statusText.text = AppI18n.fmt(AppI18n.s(this).restoringSavedProfileFmt, h.name)
        scope.launch {
            try {
                val (rRes, rSt) = withContext(Dispatchers.IO) {
                    HostDisplayProfileStore.applyProfileToHost(
                        this@LauncherActivity, ip, h.port, token, prof, st, lastMonitors
                    )
                }
                if (rSt.arOnlyMode) {
                    for (m in lastMonitors.filter { !it.isVirtual }) {
                        StreamWindowRegistry.close(this@LauncherActivity, StreamWindowRegistry.buildUri(hKey, "monitor", m.id))
                    }
                }
                applyTopologyRefreshResult(ip, rSt, rRes)
                if (rSt.arOnlyMode) {
                    for (m in rRes.monitors.filter { it.isVirtual }) {
                        val uri = StreamWindowRegistry.buildUri(hKey, "monitor", m.id)
                        if (!StreamWindowRegistry.isOpen(this@LauncherActivity, uri)) {
                            openStreamWindow(ip, "monitor", m.id, "Monitor ${m.id}: ${m.name}", m.width, m.height)
                        }
                    }
                    refreshToggleStates()
                }
            } catch (e: Exception) {
                statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).modeSwitchErrorFmt, e.message ?: "")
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
        val otherAudio = AudioBridge.isActiveForOtherHost(curKey)
        if (AudioBridge.speakerOn && otherAudio) {
            val otherName = AudioBridge.currentHostName.ifEmpty { "PC" }
            spkBtn.text = AppI18n.fmt(s.pcAudioOtherHostFmt, otherName)
            stylePillButton(spkBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.ACCENT_LIGHT)
        } else if (AudioBridge.speakerOn) {
            spkBtn.text = s.pcAudioOn
            stylePillButton(spkBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10)
        } else {
            spkBtn.text = s.pcAudioOff
            stylePillButton(spkBtn, MonochromeTokens.SURFACE_CARD_OPAQUE, Color.parseColor(MonochromeTokens.TEXT_SECONDARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        }
        if (AudioBridge.micOn && otherAudio) {
            val otherName = AudioBridge.currentHostName.ifEmpty { "PC" }
            micBtn.text = AppI18n.fmt(s.pcMicOtherHostFmt, otherName)
            stylePillButton(micBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.ACCENT_LIGHT)
        } else if (AudioBridge.micOn) {
            micBtn.text = s.micQuickOn
            stylePillButton(micBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10)
        } else {
            micBtn.text = s.micQuickOff
            stylePillButton(micBtn, MonochromeTokens.SURFACE_CARD_OPAQUE, Color.parseColor(MonochromeTokens.TEXT_SECONDARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        }
    }

    private fun onSpkButtonClicked() {
        val curKey = currentHostKey()
        if (AudioBridge.isActiveForOtherHost(curKey)) {
            promptSwitchAudioSource(wantSpk = true, wantMic = AudioBridge.micOn)
        } else {
            applyAudioToggle(!AudioBridge.speakerOn, AudioBridge.micOn, AudioBridge.mutePcOn)
        }
    }

    private fun onMicButtonClicked() {
        if (!AudioBridge.micOn && checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), 1001)
            return
        }
        val curKey = currentHostKey()
        if (AudioBridge.isActiveForOtherHost(curKey)) {
            promptSwitchAudioSource(wantSpk = AudioBridge.speakerOn, wantMic = true)
        } else {
            applyAudioToggle(AudioBridge.speakerOn, !AudioBridge.micOn, AudioBridge.mutePcOn)
        }
    }

    private fun promptSwitchAudioSource(wantSpk: Boolean, wantMic: Boolean) {
        val s = AppI18n.s(this)
        val otherName = AudioBridge.currentHostName.ifEmpty { "PC" }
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
                        prefs.edit().putBoolean("speaker_on", false).apply()
                        AudioBridge.stopAll()
                    }
                }
            }
            .setNegativeButton(s.cancelBtn, null)
            .show()
    }

    private fun updatePcKbControlUi() {
        if (!::pcKbBtn.isInitialized) return
        val s = AppI18n.s(this)
        val curKey = currentHostKey()
        if (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForOtherHost(curKey)) {
            val otherName = PcKeyboardBridge.currentHostName.ifEmpty { "PC" }
            pcKbBtn.text = AppI18n.fmt(s.pcKbOtherHostFmt, otherName)
            stylePillButton(pcKbBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.ACCENT_LIGHT)
        } else if (PcKeyboardBridge.isRunning) {
            pcKbBtn.text = if (PcKeyboardBridge.mouseActive) s.pcKbMouseOnBtn else s.pcKbOnBtn
            stylePillButton(pcKbBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10)
        } else {
            pcKbBtn.text = s.pcKbOffBtn
            stylePillButton(pcKbBtn, MonochromeTokens.SURFACE_CARD_OPAQUE, Color.parseColor(MonochromeTokens.TEXT_SECONDARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        }
    }

    private fun startPcKbCapture(clipOnly: Boolean) {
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
            clipOnly = clipOnly, hostName = currentHost?.name ?: ""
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
                        1 -> PcKeyboardBridge.stop(restoreKeyboard = true)
                    }
                }
                .setNegativeButton(s.cancelBtn, null)
                .show()
            return
        }
        if (PcKeyboardBridge.isRunning) {
            PcKeyboardBridge.stop(restoreKeyboard = true)
            return
        }
        activatePcKbForCurrentHost()
    }

    private fun activatePcKbForCurrentHost() {
        val s = AppI18n.s(this)
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty()) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        PcKeyboardBridge.saveCurrentImeIfExternal(this)
        val switchedNow = PcKeyboardBridge.trySelectImeSilently(this)
        startPcKbCapture(clipOnly = false)
        if (!switchedNow && !PcKeyboardBridge.isImeSelected(this)) {
            displayStageFrame.postDelayed({
                if (isFinishing || isDestroyed || !PcKeyboardBridge.isRunning || PcKeyboardBridge.clipboardOnly) {
                    return@postDelayed
                }
                if (PcKeyboardBridge.isImeSelected(this) || PcKeyboardBridge.trySelectImeSilently(this)) {
                    return@postDelayed
                }
                if (!PcKeyboardBridge.isImeEnabled(this)) {
                    PcKeyboardBridge.stop(restoreKeyboard = false)
                    MaterialAlertDialogBuilder(this)
                        .setTitle(s.pcKbSetupTitle)
                        .setMessage(s.pcKbSetupMsg)
                        .setPositiveButton(s.pcKbOpenSettingsBtn) { _, _ ->
                            pendingImePickerOnResume = true
                            try {
                                startActivity(Intent(Settings.ACTION_INPUT_METHOD_SETTINGS))
                            } catch (_: Exception) {
                                pendingImePickerOnResume = false
                            }
                        }
                        .setNeutralButton(s.pcKbClipOnlyBtn) { _, _ ->
                            startPcKbCapture(clipOnly = true)
                        }
                        .setNegativeButton(s.cancelBtn, null)
                        .show()
                } else {
                    Toast.makeText(this, s.pcKbSelectPickerToast, Toast.LENGTH_LONG).show()
                    val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
                    imm?.showInputMethodPicker()
                }
            }, 750L)
        }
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

    private fun warnIfHeadsetMediaVolumeLow() {
        val am = getSystemService(AudioManager::class.java) ?: return
        val vol = am.getStreamVolume(AudioManager.STREAM_MUSIC)
        val max = am.getStreamMaxVolume(AudioManager.STREAM_MUSIC)
        if (max > 0 && vol <= (max / 5).coerceAtLeast(3)) {
            val msg = AppI18n.fmt(AppI18n.s(this).headsetLowVolumeToastFmt, vol, max)
            Toast.makeText(this, msg, Toast.LENGTH_LONG).show()
        }
    }

    private fun applyAudioToggle(spk: Boolean, mic: Boolean, mutePc: Boolean) {
        prefs.edit().putBoolean("speaker_on", spk).apply()
        val ip = currentHost?.ip ?: lastConnectedIp
        if (ip.isEmpty()) return
        val token = currentToken() ?: ""
        AudioBridge.updateConfig(
            ip, currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT, token, spk, mic, mutePc,
            context = this, hostId = currentHostKey(), hostName = currentHost?.name ?: ""
        )
        if (spk) warnIfHeadsetMediaVolumeLow()
    }

    private fun syncSettingsCoordinatorSnapshot() {
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken() ?: ""
        val st = lastDisplayState
        MonitorSettingsCoordinator.updateSession(
            MonitorSettingsCoordinator.SessionSnapshot(
                ip = ip,
                port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT,
                token = token,
                hostKey = currentHostKey(),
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
                HostStore.upsertHost(prefs, activeHost, activeTok, setAsLast = true)
                lastMonitors = res.monitors
                lastSources = res
                lastConnectedIp = activeHost.ip
                lastSourcesSyncMs = System.currentTimeMillis()
                showOnboardingCard(false)
                if (prevIp != activeHost.ip) {
                    StreamWindowRegistry.notifyTransportChanged(currentHostKey(), activeHost.ip, activeTok, activeHost.isUsbWired)
                }
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, currentHostKey(), res)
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
                    if (HostStore.getLastHost(prefs)?.token != null) {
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
                        if (AudioBridge.speakerOn || AudioBridge.micOn) {
                            AudioBridge.notifyTransportSwitched(wired.ip, token, this@LauncherActivity, wired.hostId)
                        }
                        PcKeyboardBridge.notifyTransportSwitched(wired.ip, token, this@LauncherActivity, wired.hostId)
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
                    if (saved != null) {
                        val fallback = withContext(Dispatchers.IO) {
                            HostDiscovery.probeSavedHostFast(saved, 900)
                        }
                        if (fallback != null && fallback.ip != ip) {
                            HostStore.upsertHost(prefs, fallback, token, setAsLast = true)
                            currentHost = fallback
                            lastConnectedIp = fallback.ip
                            StreamWindowRegistry.notifyTransportChanged(currentHostKey(), fallback.ip, token, fallback.isUsbWired)
                            if (AudioBridge.speakerOn || AudioBridge.micOn) {
                                AudioBridge.notifyTransportSwitched(fallback.ip, token, this@LauncherActivity, fallback.hostId)
                            }
                            PcKeyboardBridge.notifyTransportSwitched(fallback.ip, token, this@LauncherActivity, fallback.hostId)
                            updateHostSelectorUi(connected = true)
                            val uiS = AppI18n.s(this@LauncherActivity)
                            statusText.text = AppI18n.fmt(uiS.switchedRouteFmt, fallback.name, AppI18n.localizeVia(uiS, fallback.via))
                            syncSourcesQuietly()
                        }
                    }
                }
            }
        }
    }

    private fun formatBoostLabel(db: Int): String {
        val s = AppI18n.s(this)
        return if (db <= 0) s.boostStandard else AppI18n.fmt(s.boostPlusFmt, db)
    }

    private fun formatBitrateLabel(mbps: Int): String {
        val s = AppI18n.s(this)
        return if (mbps >= 150) AppI18n.fmt(s.bitrateUsbFmt, mbps) else AppI18n.fmt(s.bitrateFmt, mbps)
    }

    private fun formatCodecLabel(codec: String): String {
        val s = AppI18n.s(this)
        return when (codec) {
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
        } else {
            modeBtn.text = s.modeQuickNormalBtn
            stylePillButton(modeBtn, MonochromeTokens.SURFACE_CARD_OPAQUE, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        }
        modeBtn.isEnabled = st.vddAvailable
        val canAddVirt = st.vddAvailable && st.virtualCount < 4
        addVirtMonBtn.text = s.addVirtualMonitorBtn
        addVirtMonBtn.isEnabled = st.vddAvailable
        if (canAddVirt) {
            stylePillButton(addVirtMonBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = "#3A3D45")
        } else {
            stylePillButton(addVirtMonBtn, "#16171A", Color.parseColor(MonochromeTokens.TEXT_DISABLED), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        }
    }

    private fun toggleDisplayMode() {
        if (isBusyTopology) return
        val ip = currentHost?.ip ?: lastConnectedIp
        if (ip.isEmpty()) return
        val token = currentToken() ?: return
        val cur = lastDisplayState
        val targetArOnly = !(cur?.arOnlyMode ?: false)
        val targetVirtCount = maxOf(1, cur?.virtualCount ?: 1)

        val s = AppI18n.s(this)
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
                    if (!AudioBridge.speakerOn && !AudioBridge.isActiveForOtherHost(currentHostKey())) {
                        prefs.edit().putBoolean("speaker_on", true).apply()
                        AudioBridge.updateConfig(
                            ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, true, AudioBridge.micOn, true,
                            context = this@LauncherActivity, hostId = currentHostKey(),
                            hostName = currentHost?.name ?: ""
                        )
                        warnIfHeadsetMediaVolumeLow()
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
                    for (m in res.monitors.filter { it.isVirtual }) {
                        val uri = StreamWindowRegistry.buildUri(currentHostKey(), "monitor", m.id)
                        if (!StreamWindowRegistry.isOpen(this@LauncherActivity, uri)) {
                            openStreamWindow(ip, "monitor", m.id, "Monitor ${m.id}: ${m.name}", m.width, m.height)
                        }
                    }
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
                statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).modeSwitchErrorFmt, e.message ?: "")
            } finally {
                isBusyTopology = false
            }
        }
    }

    private fun applyTopologyRefreshResult(ip: String, st: DisplayState, res: SourcesResult) {
        lastDisplayState = st
        updateDisplayControlUi(st)
        lastMonitors = res.monitors
        lastSources = res
        lastConnectedIp = ip
        syncSettingsCoordinatorSnapshot()
        StreamWindowRegistry.reconcileWithSources(this, currentHostKey(), res)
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
                if (tick % 2 == 0 && !isBusyTopology && currentHost != null) {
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
        val openMonIds = res.monitors
            .filter { StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(hostKey, "monitor", it.id)) }
            .map { it.id }
            .toSet()
        displayCanvas.setState(res.monitors, openMonIds)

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
            btnAllMons.text = s.closeAllMonitorsBtn
            stylePillButton(btnAllMons, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10)
        } else {
            btnAllMons.text = s.expandAllMonitorsBtn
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
            for (m in lastMonitors) {
                val uri = StreamWindowRegistry.buildUri(hostKey, "monitor", m.id)
                if (!StreamWindowRegistry.isOpen(this, uri)) {
                    openStreamWindow(ip, "monitor", m.id, "Monitor ${m.id}: ${m.name}", m.width, m.height)
                }
            }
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
        val maxW = 3408
        val maxH = 2396
        if (w > maxW || h > maxH) {
            val scale = minOf(maxW.toFloat() / w.toFloat(), maxH.toFloat() / h.toFloat())
            w = (w * scale).toInt().coerceAtLeast(minEdge)
            h = (h * scale).toInt().coerceAtLeast(minEdge)
        }
        return w to h
    }

    private fun openStreamWindow(ip: String, type: String, id: String, label: String, srcW: Int, srcH: Int) {
        val liveIp = currentHost?.ip?.takeIf { it.isNotEmpty() } ?: ip
        val token = currentToken() ?: return
        val uri = StreamWindowRegistry.buildUri(currentHostKey(), type, id)
        if (StreamWindowRegistry.isOpen(this, uri)) return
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
            putExtra("port", Desk2XRProtocol.DEFAULT_TCP_PORT)
            putExtra("token", token)
            putExtra("type", type)
            putExtra("id", id)
            putExtra("label", label)
            putExtra("fps", selectedFps)
            putExtra("bitrate", selectedBitrateMbps * 1_000_000)
            putExtra("codec", selectedCodec)
            putExtra("srcWidth", srcW)
            putExtra("srcHeight", srcH)
        }
        val opts = android.app.ActivityOptions.makeBasic().apply {
            launchBounds = android.graphics.Rect(0, 0, boundW, boundH)
        }
        startActivity(intent, opts.toBundle())
    }
}
