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
import android.widget.RadioButton
import android.widget.RadioGroup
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

open class LauncherActivity : AppCompatActivity() {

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
        internal val INTERNAL_SUMMON_TOKEN: String = java.util.UUID.randomUUID().toString()
        internal const val EXTRA_INTERNAL_SUMMON_TOKEN = "internal_summon_token"
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private lateinit var prefs: android.content.SharedPreferences

    private lateinit var hostTabsScroll: HorizontalScrollView
    private var outerFrameView: FrameLayout? = null
    private var fullSpaceChromeMenuHost: FrameLayout? = null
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
    private lateinit var fullSpaceBtn: Button
    private lateinit var addVirtMonBtn: Button
    private lateinit var blackoutBtn: Button
    private lateinit var presetsBtn: Button
    private lateinit var xrViewBtn: Button
    private lateinit var spkBtn: AudioIconButtonView
    private lateinit var micBtn: AudioIconButtonView
    private lateinit var pcKbDivider: View
    private lateinit var pcKbBtn: Button
    private lateinit var quickAdjustHud: QuickAdjustHudOverlay
    private lateinit var initialSetupOverlay: InitialSetupOverlayView
    private var devModeObserver: ContentObserver? = null
    private var wirelessPairWatcherCleanup: (() -> Unit)? = null
    private val fullSpaceListener: (Boolean) -> Unit = { _ ->
        updateFullSpaceControlUi()
        onGroupPlacementStateChanged()
    }

    internal fun onGroupPlacementStateChanged() {
        if (!::hostTabsRow.isInitialized) return
        lastRenderedTabsSig = ""
        updateHostTabsUi()
    }

    internal fun currentDisplayStateForHost(hostKey: String): DisplayState? =
        if (hostKey.isNotEmpty() && hostKey == currentHostKey()) lastDisplayState else null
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
    private var selectedFps = 72
    private var selectedCodec = "hevc10"
    private var lastMonitors: List<MonitorItem> = emptyList()
    private val knownMonitorsByHost = java.util.concurrent.ConcurrentHashMap<String, List<MonitorItem>>()
    private var lastSources: SourcesResult? = null
    private var currentHost: DiscoveredHost? = null
    private var discoveredHosts: List<DiscoveredHost> = emptyList()
    private var lastConnectedIp: String = ""
    private var lastDisplayState: DisplayState? = null
    private var hostUpdateStatus: HostUpdateStatus = HostUpdateStatus()
    private var isHostUpdatePolling = false
    private var userInitiatedUpdateHostKey: String = ""
    private val autoHostUpdateCheckMs = HashMap<String, Long>()
    private var isBusyTopology = false
    private var isAppWindowsExpanded = false
    private var lastRenderedWindowsSig: String = ""
    private var lastRenderedTabsSig: String = ""
    private var isActivityVisible = false
    private var isAppSettingsOpen = false
    private var suppressStartupAutoOpenFromFullSpaceExit = false
    private var proxySoftKbEditText: EditText? = null
    private var proxySoftKbTarget: StreamPanelSession? = null
    private var isResettingProxyIme = false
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
    private val pendingOnlineRescan = java.util.concurrent.atomic.AtomicBoolean(false)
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
    private val loadedHostMicGains = HashSet<String>()
    private val audioListener: () -> Unit = {
        updateAudioControlUi()
        updateHostTabsUi()
    }
    private val pcKbListener: () -> Unit = {
        updatePcKbControlUi()
        updateHostTabsUi()
    }
    private val xrViewListener: () -> Unit = {
        updateXrViewControlUi()
        updateHostTabsUi()
    }
    private val xrViewNotifPermLauncher = registerForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.RequestPermission()
    ) { _ ->
        proceedStartXrViewForCurrentHost()
    }
    private val xrViewMediaProjLauncher = registerForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.StartActivityForResult()
    ) { result ->
        XrViewShareController.onMediaProjectionResult(this, result.resultCode, result.data)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences("desk2xr_prefs", MODE_PRIVATE)
        AppI18n.init(this)
        ClipboardSyncCoordinator.init(this)
        PcKeyboardBridge.init(this)
        PcKeyboardBridge.ensureRestoredIfInactive(this)
        XrViewShareController.cleanupStaleLeaseFile(this)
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
        AudioBridge.setMicGainPercent(prefs.getInt("audio_mic_gain_pct", 100).coerceIn(0, 200))
        AudioBridge.setMutePcPref(prefs.getBoolean("mute_pc_on", true))
        AudioBridge.setAutoNormalizePref(prefs.getBoolean("audio_auto_normalize_on", true))
        selectedBitrateMbps = prefs.getInt("selected_bitrate_mbps", 50)
        selectedCodec = prefs.getString("selected_codec", "hevc10") ?: "hevc10"
        StreamWindowRegistry.purgeZombieTasks(this)
        handlePublicLauncherIntent(intent)
        buildUi()
        FullSpaceSessionController.consumeRecycledLauncherSnapshot()?.let { snap ->
            suppressStartupAutoOpenFromFullSpaceExit = true
            FullSpaceSessionController.suppressAutoOpenAfterFullSpaceExit = false
            applyRecycleSnapshotIfPresent(snap)
        }
        if (FullSpaceSessionController.suppressAutoOpenAfterFullSpaceExit) {
            suppressStartupAutoOpenFromFullSpaceExit = true
            FullSpaceSessionController.suppressAutoOpenAfterFullSpaceExit = false
        }
        FullSpaceSessionController.attachLauncher(this)
        FullSpaceSessionController.addSpaceListener(fullSpaceListener)
        updateFullSpaceControlUi()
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
        XrViewShareController.addListener(xrViewListener)
        updateAudioControlUi()
        updatePcKbControlUi()
        updateXrViewControlUi()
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
        handlePublicLauncherIntent(intent)
    }

    private fun handlePublicLauncherIntent(inIntent: Intent?) {
        if (inIntent == null) return
        if (inIntent.getBooleanExtra("summon_launcher", false) &&
            inIntent.getStringExtra(EXTRA_INTERNAL_SUMMON_TOKEN) == INTERNAL_SUMMON_TOKEN
        ) {
            FullSpaceSessionController.showAndRecenterLauncherPanel()
        }
        val uri = inIntent.data
        if (inIntent.action == Intent.ACTION_VIEW && uri != null &&
            uri.scheme.equals("desk2xr", ignoreCase = true) &&
            uri.host.equals("pair", ignoreCase = true)
        ) {
            Desk2XRProtocol.parsePairingQr(uri.toString())?.let { payload ->
                pairWithQrPayload(payload)
            }
        }
    }

    internal fun handleTestControlIntent(ctrlIntent: Intent?) {
        if (ctrlIntent?.getBooleanExtra("summon_launcher", false) == true) {
            FullSpaceSessionController.showAndRecenterLauncherPanel()
        }
        if (ctrlIntent?.getBooleanExtra("enter_full_space", false) == true) {
            FullSpaceSessionController.switchToFullSpace()
        }
        if (ctrlIntent?.getBooleanExtra("exit_full_space", false) == true) {
            FullSpaceSessionController.switchToHomeSpace()
        }
        if (ctrlIntent?.getBooleanExtra("open_all_monitors", false) == true) {
            toggleAllMonitors()
        }
        if (ctrlIntent?.getBooleanExtra("recenter_panels", false) == true) {
            FullSpaceSessionController.recenterAllPanels()
        }
        if (ctrlIntent?.getBooleanExtra("nudge_first_panel", false) == true) {
            FullSpaceSessionController.nudgeFirstPanelForTest(0.32f, 0.14f, -0.08f)
        }
        if (ctrlIntent?.getBooleanExtra("overlap_first_two_panels", false) == true) {
            FullSpaceSessionController.overlapFirstTwoPanelsForTest()
        }
        val focusIdx = ctrlIntent?.getIntExtra("focus_panel_index", Int.MIN_VALUE) ?: Int.MIN_VALUE
        if (focusIdx != Int.MIN_VALUE) {
            FullSpaceSessionController.focusPanelByIndexForTest(focusIdx)
        }
        if (ctrlIntent?.getBooleanExtra("test_halo_proxy_drag", false) == true) {
            FullSpaceSessionController.runHaloProxySelfTest()
        }
        if (ctrlIntent?.getBooleanExtra("overlap_alpha_selftest", false) == true ||
            ctrlIntent?.getStringExtra("cmd") == "overlap_alpha_selftest"
        ) {
            FullSpaceSessionController.runOverlapAlphaSelfTest()
        }
        if (ctrlIntent?.getBooleanExtra("viewer_rel_preset_selftest", false) == true ||
            ctrlIntent?.getStringExtra("cmd") == "viewer_rel_preset_selftest"
        ) {
            FullSpaceSessionController.runViewerRelPresetSelfTest()
        }
        if (ctrlIntent?.getStringExtra("cmd") == "halo_proxy_selftest" ||
            ctrlIntent?.getStringExtra("cmd") == "native_halo_depth_selftest"
        ) {
            FullSpaceSessionController.runNativeHaloDepthSelfTest()
        }
        if (ctrlIntent?.getStringExtra("cmd") == "group_move_selftest") {
            FullSpaceSessionController.runGroupDragAndTapLockSelfTest()
        }
        if (ctrlIntent?.getStringExtra("cmd") == "audio_latency_selftest") {
            AudioBridge.runLowLatencySelfTest()
        }
        val saveCfgName = ctrlIntent?.getStringExtra("save_test_config_preset")
        if (!saveCfgName.isNullOrEmpty()) {
            val hKey = currentHostKey()
            if (hKey.isNotEmpty() && lastMonitors.isNotEmpty()) {
                val seedSpatial = if (FullSpaceSessionController.isFullSpaceActive) {
                    FullSpaceSessionController.captureHostSpatialPoses(hKey)?.let { (poses, yawOff) ->
                        SpatialLayoutPreset(
                            layoutId = HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID,
                            name = "",
                            isAutosave = true,
                            panels = poses,
                            updatedAtMs = System.currentTimeMillis(),
                            groupYawOffsetDeg = yawOff,
                            viewerRelative = true,
                        )
                    }
                } else null
                HostDisplayProfileStore.saveManualConfigPreset(
                    context = this,
                    hostKey = hKey,
                    customName = saveCfgName,
                    arOnlyMode = lastDisplayState?.arOnlyMode ?: false,
                    monitors = lastMonitors,
                    openMonitorIds = StreamWindowRegistry.openMonitorIdsForHost(hKey),
                    seedAutosaveSpatial = seedSpatial,
                )
            }
        }
        val saveSpName = ctrlIntent?.getStringExtra("save_test_spatial_preset")
        if (!saveSpName.isNullOrEmpty() && FullSpaceSessionController.isFullSpaceActive) {
            val hKey = currentHostKey()
            if (hKey.isNotEmpty()) {
                val cfgId = HostDisplayProfileStore.resolveActiveConfigId(
                    context = this,
                    hostKey = hKey,
                    arOnlyMode = lastDisplayState?.arOnlyMode ?: false,
                    monitors = lastMonitors,
                    preferredConfigId = null,
                )
                FullSpaceSessionController.saveManualSpatialPresetForHost(hKey, cfgId, saveSpName)
            }
        }
        if (ctrlIntent?.getBooleanExtra("apply_test_spatial_autosave", false) == true &&
            FullSpaceSessionController.isFullSpaceActive
        ) {
            val h = currentHost
            val hKey = currentHostKey()
            val ip = h?.ip?.takeIf { it.isNotEmpty() } ?: lastConnectedIp
            val tok = currentToken()
            if (h != null && hKey.isNotEmpty() && ip.isNotEmpty() && !tok.isNullOrEmpty()) {
                val openIds = StreamWindowRegistry.openMonitorIdsForHost(hKey).ifEmpty { lastMonitors.map { it.id } }
                val auto = HostDisplayProfileStore.findLatestAutosaveSpatialLayout(this, hKey, openIds)
                val targetMons = lastMonitors.filter { it.id in openIds }.ifEmpty { lastMonitors }
                val specs = buildFullSpaceSpecsForMonitors(ip, h, hKey, tok, targetMons, lastMonitors)
                FullSpaceSessionController.applySpatialLayoutPresetAndStartGroupMove(
                    hostKey = hKey,
                    configId = HostDisplayProfileStore.AUTOSAVE_CONFIG_ID,
                    layout = auto,
                    specsToOpen = specs,
                    hostTopology = lastMonitors,
                )
            }
        }
        if (ctrlIntent?.getBooleanExtra("toggle_group_move_current_host", false) == true) {
            FullSpaceSessionController.toggleGroupPlacementMode(currentHostKey())
        }
        if (ctrlIntent?.getBooleanExtra("test_group_drag_and_tap_lock", false) == true) {
            FullSpaceSessionController.runGroupDragAndTapLockSelfTest()
        }
        if (ctrlIntent?.getBooleanExtra("test_focus_no_move", false) == true) {
            FullSpaceSessionController.runFocusNoMoveSelfTest()
        }
        val selectHostIdx = ctrlIntent?.getIntExtra("select_host_index", -1) ?: -1
        if (selectHostIdx >= 0) {
            discoveredHosts.getOrNull(selectHostIdx)?.let { targetHost ->
                connectToHost(targetHost)
            }
        }
        val openMonIdx = ctrlIntent?.getIntExtra("open_monitor_index", -1) ?: -1
        if (openMonIdx >= 0) {
            val openIdxAction = {
                val h = currentHost
                val ip = h?.ip?.takeIf { it.isNotEmpty() } ?: lastConnectedIp
                val mon = lastMonitors.getOrNull(openMonIdx)
                if (ip.isNotEmpty() && mon != null) {
                    val lbl = "Monitor ${mon.id}: ${mon.name}"
                    openStreamWindow(ip, "monitor", mon.id, lbl, mon.width, mon.height)
                    refreshToggleStates()
                    true
                } else {
                    false
                }
            }
            if (!openIdxAction()) {
                displayStageFrame.postDelayed({ openIdxAction() }, 1500L)
            }
        }
        val openWinIdx = ctrlIntent?.getIntExtra("open_app_window_index", -1) ?: -1
        if (openWinIdx >= 0) {
            val openWinAction = {
                val h = currentHost
                val ip = h?.ip?.takeIf { it.isNotEmpty() } ?: lastConnectedIp
                val w = lastSources?.windows?.getOrNull(openWinIdx)
                if (ip.isNotEmpty() && w != null) {
                    openStreamWindow(ip, "window", w.id, w.title, w.width.coerceAtLeast(800), w.height.coerceAtLeast(600))
                    refreshToggleStates()
                    true
                } else {
                    false
                }
            }
            if (!openWinAction() && ::displayStageFrame.isInitialized) {
                displayStageFrame.postDelayed({ openWinAction() }, 1500L)
            }
        }
        val chromeAction = ctrlIntent?.getStringExtra("test_chrome_action")
        if (!chromeAction.isNullOrEmpty()) {
            val chromeTarget = ctrlIntent.getStringExtra("test_chrome_target") ?: "first_stream"
            FullSpaceSessionController.driveChromeForTest(chromeTarget, chromeAction)
        }
        if (ctrlIntent?.hasExtra("set_spatial_audio_enabled") == true) {
            val enabled = ctrlIntent.getBooleanExtra("set_spatial_audio_enabled", true)
            FullSpaceSessionController.setSpatialAudioEnabled(enabled)
        }
        if (ctrlIntent?.getBooleanExtra("cleanup_test_presets", false) == true) {
            val hostKeys = (discoveredHosts.map { it.hostId.ifEmpty { it.ip } } + currentHostKey())
                .filter { it.isNotEmpty() }
                .distinct()
            for (hk in hostKeys) {
                for (cfg in HostDisplayProfileStore.listHostConfigPresets(this, hk)) {
                    if (!cfg.isAutosave && cfg.name == "TestConfig") {
                        HostDisplayProfileStore.deleteManualConfigPreset(this, hk, cfg.configId)
                    } else {
                        for (sp in cfg.spatialLayouts) {
                            if (!sp.isAutosave && sp.name == "TestSpatial") {
                                HostDisplayProfileStore.deleteSpatialLayoutPreset(this, hk, cfg.configId, sp.layoutId)
                            }
                        }
                    }
                }
            }
        }
        if (ctrlIntent?.getBooleanExtra("dump_test_state", false) == true) {
            writeTestStateDump()
        }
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
        FullSpaceSessionController.onLauncherResumed(this)
        ClipboardSyncCoordinator.ensureScreenshotObserverRegistered(this)
        maybePromptScreenshotSyncPermission()
        StreamWindowRegistry.purgeZombieTasks(this)
        refreshToggleStates()
        updateAudioControlUi()
        updatePcKbControlUi()
        updateXrViewControlUi()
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

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        val handled = super.dispatchTouchEvent(ev)
        if (ev.actionMasked == MotionEvent.ACTION_DOWN) {
            val f = currentFocus
            if (f is EditText && f !== proxySoftKbEditText) {
                StreamWindowRegistry.notifyNonStreamWindowFocused()
            }
        }
        return handled
    }

    internal fun openProxySoftKeyboardForStream(target: StreamPanelSession) {
        val outer = outerFrameView ?: return
        proxySoftKbTarget = target
        val edit = proxySoftKbEditText ?: EditText(this).apply {
            layoutParams = FrameLayout.LayoutParams(1, 1)
            alpha = 0f
            setBackgroundColor(Color.TRANSPARENT)
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            imeOptions = android.view.inputmethod.EditorInfo.IME_FLAG_NO_EXTRACT_UI or
                android.view.inputmethod.EditorInfo.IME_ACTION_NONE
            isFocusable = true
            isFocusableInTouchMode = true
            isResettingProxyIme = true
            setText(" ")
            setSelection(1)
            isResettingProxyIme = false
            setOnKeyListener { _, keyCode, event ->
                val cur = proxySoftKbTarget
                if (cur != null && cur.isAlive && event.action == KeyEvent.ACTION_DOWN && keyCode == KeyEvent.KEYCODE_ENTER) {
                    cur.handleProxySoftKeyboardEnter()
                    return@setOnKeyListener true
                }
                false
            }
            addTextChangedListener(object : android.text.TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
                override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {}
                override fun afterTextChanged(s: android.text.Editable?) {
                    if (isResettingProxyIme || s == null) return
                    val cur = proxySoftKbTarget
                    val str = s.toString()
                    if (str.isEmpty()) {
                        if (cur != null && cur.isAlive) {
                            cur.handleProxySoftKeyboardBackspace()
                        }
                        isResettingProxyIme = true
                        s.replace(0, s.length, " ")
                        setSelection(1)
                        isResettingProxyIme = false
                    } else if (str != " ") {
                        val committed = if (str.startsWith(" ")) str.substring(1) else str
                        if (cur != null && cur.isAlive) {
                            cur.handleProxySoftKeyboardText(committed)
                        }
                        isResettingProxyIme = true
                        s.replace(0, s.length, " ")
                        setSelection(1)
                        isResettingProxyIme = false
                    }
                }
            })
        }.also {
            proxySoftKbEditText = it
            outer.addView(it)
        }
        isResettingProxyIme = true
        edit.setText(" ")
        edit.setSelection(1)
        isResettingProxyIme = false
        edit.requestFocus()
        edit.postDelayed({
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                edit.windowInsetsController?.show(android.view.WindowInsets.Type.ime())
            }
            val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
            imm?.showSoftInput(edit, InputMethodManager.SHOW_IMPLICIT)
        }, 120L)
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            val suppressed = FullSpaceSessionController.isFullSpaceActive &&
                FullSpaceSessionController.shouldSuppressAutoWindowFocus(FullSpaceSessionController.LAUNCHER_TARGET_KEY_PUBLIC)
            if (suppressed) {
                return
            }
            StreamWindowRegistry.notifyNonStreamWindowFocused()
            ClipboardSyncCoordinator.checkLocalXrClipboardNow(this)
        }
    }

    override fun onStop() {
        super.onStop()
        isActivityVisible = false
        telemetryRefreshHandler.removeCallbacks(telemetryRefreshRunnable)
        StreamWindowRegistry.setLauncherStarted(false, this)
    }

    override fun onDestroy() {
        super.onDestroy()
        proxySoftKbTarget = null
        StreamWindowRegistry.setLauncherStarted(false, this)
        MonitorSettingsCoordinator.onActiveMonitorChanged = null
        MonitorSettingsCoordinator.onRequestOpenDisplay = null
        MonitorSettingsCoordinator.onRequestDeleteVirtual = null
        MonitorSettingsCoordinator.onStatusMessage = null
        StreamWindowRegistry.onSourceInvalidated = null
        StreamWindowRegistry.removeListener(registryListener)
        AudioBridge.removeListener(audioListener)
        PcKeyboardBridge.removeListener(pcKbListener)
        XrViewShareController.removeListener(xrViewListener)
        FullSpaceSessionController.removeSpaceListener(fullSpaceListener)
        FullSpaceSessionController.detachLauncher(this)
        XrDeveloperModeHelper.unregisterSettingsObserver(this, devModeObserver)
        devModeObserver = null
        wirelessPairWatcherCleanup?.invoke()
        wirelessPairWatcherCleanup = null
        scope.cancel()
    }

    private fun dp(v: Int): Int = dpPx(v)

    private fun buildUi() {
        val s = AppI18n.s(this)
        val outerFrame = FrameLayout(this).apply {
            setBackgroundColor(Color.parseColor(MonochromeTokens.BG_PAGE_OPAQUE))
        }
        outerFrameView = outerFrame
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
                color = Color.parseColor(LauncherTabColors.TAB_DECK_BORDER)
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
        val btnReloadIcon = makeReloadCircleButton(this, s.reloadBtn) {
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
                color = Color.parseColor(LauncherTabColors.TAB_DECK_BG)
                style = Paint.Style.FILL
            }
            private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(LauncherTabColors.TAB_DECK_BORDER)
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
            setBackgroundColor(Color.parseColor(LauncherTabColors.TAB_DECK_BG))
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
        fullSpaceBtn = makeSidebarBtn(s.sidebarFullSpaceOffBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            FullSpaceSessionController.toggleSpaceMode()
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
        xrViewBtn = makeSidebarBtn(s.sidebarXrViewOffBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            onXrViewButtonClicked()
        }.apply {
            setOnLongClickListener {
                openAppSettings("xr_view")
                true
            }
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
        spkBtn = AudioIconButtonView(this, isMic = false, hasActiveVolume = { currentHostVolumePercent() > 0 }).apply {
            contentDescription = s.pcAudioOn
            layoutParams = LinearLayout.LayoutParams(0, dp(42), 1f)
            setOnClickListener { onSpkButtonClicked() }
        }
        micBtn = AudioIconButtonView(this, isMic = true).apply {
            contentDescription = s.micQuickOn
            layoutParams = LinearLayout.LayoutParams(0, dp(42), 1f)
            setOnClickListener { onMicButtonClicked() }
        }
        audioIconRow.addView(spkBtn)
        audioIconRow.addView(spacer(8))
        audioIconRow.addView(micBtn)

        sidebarCol.addView(modeBtn)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(fullSpaceBtn)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(addVirtMonBtn)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(btnAllMons)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(blackoutBtn)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(presetsBtn)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(xrViewBtn)
        pcKbDivider = sidebarDivider()
        sidebarCol.addView(pcKbDivider)
        sidebarCol.addView(pcKbBtn)
        sidebarCol.addView(sidebarDivider())
        sidebarCol.addView(audioIconRow)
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
                showHostPickerDialog()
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
            if (isAppWindowsExpanded) {
                lastSources?.let { renderSources(currentHost?.ip ?: lastConnectedIp, it) }
            }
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

        quickAdjustHud = QuickAdjustHudOverlay(this).apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
        }
        outerFrame.addView(quickAdjustHud)

        // Unified hover-instant + horizontal-drag + mouse-wheel quick adjustment HUD:
        // 1. "KB & Mouse" button: Mouse Pointer Speed (Shift: Scroll Wheel Speed)
        quickAdjustHud.bindQuickControl(
            targetView = pcKbBtn,
            settingKey = { ev ->
                if (ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0) "wheel_speed" else "mouse_speed"
            },
            labelProvider = { ev ->
                val st = AppI18n.s(this)
                if (ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0) st.pcKbWheelSpeedTitle else st.pcKbMouseSpeedTitle
            },
            minProvider = { 25 },
            maxProvider = { ev ->
                if (ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0) 250 else 300
            },
            stepProvider = { 5 },
            refProvider = { 100 },
            getCurrentValue = { ev ->
                if (ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0) {
                    PcKeyboardBridge.getWheelSpeedPct(this)
                } else {
                    PcKeyboardBridge.getMouseSpeedPct(this)
                }
            },
            onApplyValue = { ev, nextPct, persist ->
                if (ev != null && (ev.metaState and KeyEvent.META_SHIFT_ON) != 0) {
                    val curM = PcKeyboardBridge.getMouseSpeedPct(this)
                    PcKeyboardBridge.setSensitivityPrefs(this, curM, nextPct, persist = persist)
                } else {
                    val curW = PcKeyboardBridge.getWheelSpeedPct(this)
                    PcKeyboardBridge.setSensitivityPrefs(this, nextPct, curW, persist = persist)
                }
            }
        )

        // 2. Speaker button: Speaker Volume (0%..200%, 100% unity notch, live Windows 11-style output waveform bar)
        quickAdjustHud.bindQuickControl(
            targetView = spkBtn,
            settingKey = { "pc_audio_volume" },
            labelProvider = { AppI18n.s(this).spkVolumeShortTitle },
            minProvider = { 0 },
            maxProvider = { 200 },
            stepProvider = { 5 },
            refProvider = { 100 },
            meterProvider = { { AudioBridge.getSpeakerMeterLevel(currentHostKey()) } },
            getCurrentValue = { currentHostVolumePercent() },
            onApplyValue = { _, nextPct, persist ->
                applyHostVolumePercent(nextPct, persist)
            }
        )

        // 3. Mic button: Mic Sensitivity (0%..200%, 100% unity notch, live Windows 11-style input waveform bar)
        quickAdjustHud.bindQuickControl(
            targetView = micBtn,
            settingKey = { "pc_mic_sensitivity" },
            labelProvider = { AppI18n.s(this).micSensitivityTitle },
            minProvider = { 0 },
            maxProvider = { 200 },
            stepProvider = { 5 },
            refProvider = { 100 },
            meterProvider = { { AudioBridge.getMicMeterLevel(currentHostKey()) } },
            getCurrentValue = { currentHostMicGainPercent() },
            onApplyValue = { _, nextPct, persist ->
                applyHostMicGainPercent(nextPct, persist)
            }
        )

        fullSpaceChromeMenuHost = FrameLayout(this).apply {
            visibility = View.GONE
            clipChildren = false
            clipToPadding = false
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
        }.also { outerFrame.addView(it) }

        setContentView(outerFrame)
    }

    private fun applyHostVolumePercent(pct: Int, persist: Boolean) {
        val clamped = pct.coerceIn(0, 200)
        val hKey = currentHostKey()
        if (hKey.isNotEmpty()) loadedHostVolumes.add(hKey)
        AudioBridge.setVolumePercent(clamped, hKey)
        spkBtn.invalidate()
        if (persist) {
            prefs.edit().apply {
                if (hKey.isNotEmpty()) putInt("audio_volume_pct_$hKey", clamped)
                putInt("audio_volume_pct", clamped)
                apply()
            }
        }
    }

    private fun applyHostMicGainPercent(pct: Int, persist: Boolean) {
        val clamped = pct.coerceIn(0, 200)
        val hKey = currentHostKey()
        if (hKey.isNotEmpty()) loadedHostMicGains.add(hKey)
        AudioBridge.setMicGainPercent(clamped, hKey)
        micBtn.invalidate()
        if (persist) {
            prefs.edit().apply {
                if (hKey.isNotEmpty()) putInt("audio_mic_gain_pct_$hKey", clamped)
                putInt("audio_mic_gain_pct", clamped)
                apply()
            }
        }
    }

    private fun stylePillButton(
        btn: Button,
        bgHex: String,
        fgColor: Int,
        cornerDp: Int = 10,
        strokeHex: String? = null
    ) = applyPillButtonStyle(btn, bgHex, fgColor, cornerDp, strokeHex)

    private fun makeButton(
        label: String,
        bgHex: String,
        fgColor: Int = Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
        cornerDp: Int = 10,
        strokeHex: String? = null,
        onClick: () -> Unit
    ): Button = buildPillButton(label, bgHex, fgColor, cornerDp, strokeHex, onClick)

    private fun spacer(widthDp: Int): View = buildHorizontalSpacer(widthDp)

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
                    addSliderRow(
                        title = s.streamBitrateTitle,
                        value = selectedBitrateMbps.coerceIn(10, 200),
                        minValue = 10,
                        maxValue = 200,
                        stepValue = 5,
                        referenceValue = 50,
                        wheelCommitDelayMs = 450L,
                        formatValue = { formatBitrateLabel(it) },
                    ) { nextRate, persist ->
                        selectedBitrateMbps = nextRate
                        if (persist) {
                            prefs.edit().putInt("selected_bitrate_mbps", selectedBitrateMbps).apply()
                            syncSettingsCoordinatorSnapshot()
                            StreamWindowRegistry.notifyStreamSettingsChanged(currentHostKey(), selectedCodec, selectedBitrateMbps)
                        }
                    }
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
            buildXrViewSettingsCategory(s),
            SettingsTwoPaneView.CategorySpec(
                id = "audio_input",
                icon = SettingsIcon.AUDIO,
                title = s.appSettingsCatAudioInput,
                summary = "${currentHostVolumePercent()}%"
            ) { pane ->
                pane.addSection(s.appSettingsSecAudio) {
                    addSliderRow(
                        title = s.spkVolumeShortTitle,
                        summary = s.pcAudioBoostTitle,
                        value = currentHostVolumePercent(),
                        minValue = 0,
                        maxValue = 200,
                        stepValue = 5,
                        referenceValue = 100,
                        meterLevelProvider = { AudioBridge.getSpeakerMeterLevel(currentHostKey()) },
                    ) { nextPct, persist ->
                        applyHostVolumePercent(nextPct, persist)
                    }
                    addSliderRow(
                        title = s.micSensitivityTitle,
                        value = currentHostMicGainPercent(),
                        minValue = 0,
                        maxValue = 200,
                        stepValue = 5,
                        referenceValue = 100,
                        meterLevelProvider = { AudioBridge.getMicMeterLevel(currentHostKey()) },
                    ) { nextPct, persist ->
                        applyHostMicGainPercent(nextPct, persist)
                    }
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
                    addSwitchRow(
                        title = s.interceptWinHWithAuraTitle,
                        summary = s.interceptWinHWithAuraSummary,
                        checked = AuraVoiceTypingController.isInterceptWinHEnabled(this@LauncherActivity)
                    ) { next ->
                        AuraVoiceTypingController.setInterceptWinHEnabled(this@LauncherActivity, next)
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
                    val curMousePct = PcKeyboardBridge.getMouseSpeedPct(this@LauncherActivity)
                    val curWheelPct = PcKeyboardBridge.getWheelSpeedPct(this@LauncherActivity)
                    addSliderRow(
                        title = s.pcKbMouseSpeedTitle,
                        value = curMousePct,
                        minValue = 25,
                        maxValue = 300,
                        stepValue = 5,
                        referenceValue = 100,
                    ) { pct, persist ->
                        val liveWheel = PcKeyboardBridge.getWheelSpeedPct(this@LauncherActivity)
                        PcKeyboardBridge.setSensitivityPrefs(this@LauncherActivity, pct, liveWheel, persist = persist)
                    }
                    addSliderRow(
                        title = s.pcKbWheelSpeedTitle,
                        value = curWheelPct,
                        minValue = 25,
                        maxValue = 250,
                        stepValue = 5,
                        referenceValue = 100,
                    ) { pct, persist ->
                        val liveMouse = PcKeyboardBridge.getMouseSpeedPct(this@LauncherActivity)
                        PcKeyboardBridge.setSensitivityPrefs(this@LauncherActivity, liveMouse, pct, persist = persist)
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
                            val found = HostDiscovery.discoverAll(
                                this@LauncherActivity,
                                allSaved,
                                includeSubnetSweepFallback = true
                            )
                            syncDiscoveredAddressesToSavedHosts(found)
                            discoveredHosts = found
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
        updateFullSpaceControlUi()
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
        updateXrViewControlUi()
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

    private fun syncDiscoveredAddressesToSavedHosts(found: List<DiscoveredHost>) {
        if (found.isEmpty()) return
        val savedById = HostStore.loadAll(prefs).associateBy { it.hostId }
        for (disc in found) {
            val sh = savedById[disc.hostId] ?: continue
            val tok = sh.token
            if (tok.isNullOrEmpty()) continue
            val hasNewAddr = disc.addresses.any { it !in sh.addresses } ||
                (disc.ip.isNotEmpty() && disc.ip !in sh.addresses && !HostStore.isLoopbackAddress(disc.ip))
            if (hasNewAddr) {
                HostStore.upsertHost(prefs, disc, tok, setAsLast = false)
            }
        }
    }

    private fun refreshOnlineHostsQuietly(
        includeSubnetSweep: Boolean = false,
        unicastSavedOnly: Boolean = false,
    ) {
        if (!onlineScanInFlight.compareAndSet(false, true)) {
            pendingOnlineRescan.set(true)
            return
        }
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
                syncDiscoveredAddressesToSavedHosts(found)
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
                if (pendingOnlineRescan.compareAndSet(true, false)) {
                    refreshOnlineHostsQuietly(
                        includeSubnetSweep = false,
                        unicastSavedOnly = StreamWindowRegistry.activeHostKeys().isNotEmpty() || isCurrentHostConnected
                    )
                }
            }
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

        val tabModels = orderedHosts.map { disc ->
            val key = disc.hostId
            val paired = !HostStore.findToken(prefs, disc).isNullOrEmpty()
            val isCur = (curKey == key && isCurrentHostConnected)
            val openCnt = StreamWindowRegistry.openCountForHost(key)
            val hasMediaOrInput = AudioBridge.isActiveForHost(key) ||
                (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForHost(key)) ||
                XrViewShareController.isActiveForHost(key)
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
            Triple(disc, labelText, Triple(iconColorHex, transportKind, Pair(isCur, isSessionActivated)))
        }

        val tabsSig = buildString {
            append(isInitialHostSearching).append('|').append(curKey).append('|').append(isCurrentHostConnected)
                .append('|').append(FullSpaceSessionController.isFullSpaceActive).append('|')
            for ((disc, labelText, meta) in tabModels) {
                val (iconColorHex, transportKind, flags) = meta
                val grpActive = FullSpaceSessionController.isGroupPlacementActive(disc.hostId)
                append(disc.hostId).append(':').append(labelText).append(':').append(iconColorHex)
                    .append(':').append(transportKind.name).append(':').append(flags.first)
                    .append(':').append(flags.second).append(':').append(grpActive).append(';')
            }
        }
        hostTabsScroll.visibility = View.VISIBLE
        if (tabsSig == lastRenderedTabsSig && hostTabsRow.childCount > 0) {
            return
        }
        lastRenderedTabsSig = tabsSig
        hostTabsRow.removeAllViews()

        if (tabModels.isEmpty()) {
            val emptyLabel = if (isInitialHostSearching) s.pcSearchingBtn else s.noOnlinePcTab
            hostTabsRow.addView(
                createBrowserTabView(
                    context = this,
                    labelText = emptyLabel,
                    transportKind = TabTransportKind.NONE,
                    iconColorHex = "#94A3B8",
                    isActive = false,
                    isClickableTab = false
                ) {}
            )
        } else {
            for ((disc, labelText, meta) in tabModels) {
                val (iconColorHex, transportKind, flags) = meta
                val (isCur, isSessionActivated) = flags
                val openCnt = StreamWindowRegistry.openCountForHost(disc.hostId)
                val showGroupMove = FullSpaceSessionController.isFullSpaceActive && openCnt > 0
                val isGroupMoving = FullSpaceSessionController.isGroupPlacementActive(disc.hostId)
                hostTabsRow.addView(
                    createBrowserTabView(
                        context = this,
                        labelText = labelText,
                        transportKind = transportKind,
                        iconColorHex = iconColorHex,
                        isActive = isCur,
                        isClickableTab = !isCur,
                        onDisconnect = if (isSessionActivated) ({ disconnectHostTab(disc) }) else null,
                        onGroupMove = if (showGroupMove) ({ FullSpaceSessionController.toggleGroupPlacementMode(disc.hostId) }) else null,
                        isGroupMoveActive = isGroupMoving,
                        groupMoveDesc = s.groupMoveTabDesc,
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
                context = this,
                desc = s.qrPairBtn,
                onTap = { launchQrScanner() },
                onLongPress = { showHostPickerDialog() }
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
                    applyLiveHostUpdateStatus(u, key)
                    updateHostUpdateBannerUi()
                }
            } catch (_: Exception) {
            }
        }
    }

    private fun applyLiveHostUpdateStatus(u: HostUpdateStatus, targetKey: String = currentHostKey()) {
        val curKey = currentHostKey()
        if (targetKey.isNotEmpty() && curKey.isNotEmpty() && targetKey != curKey) return
        hostUpdateStatus = u
        currentHost?.let { cur ->
            val ck = cur.hostId.ifEmpty { cur.ip }
            if (targetKey.isEmpty() || ck == targetKey) {
                val synced = cur.copy(
                    version = u.version.ifEmpty { cur.version },
                    updateStatus = u,
                )
                currentHost = synced
                upsertOnlineHost(synced)
            }
        }
    }

    private fun updateHostUpdateBannerUi() {
        if (!::hostUpdateBanner.isInitialized) return
        maybeAutoCheckOlderHostUpdate()
        val s = AppI18n.s(this)
        val u = hostUpdateStatus
        val curHk = currentHostKey()
        val inProg = isHostUpdatePolling ||
            u.state == "downloading" || u.state == "verifying" || u.state == "installing"
        val showExplicitError = (u.state == "error" && u.error.isNotEmpty() && userInitiatedUpdateHostKey == curHk && curHk.isNotEmpty())
        val show = u.updateAvailable || inProg || showExplicitError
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
        val targetHostKey = currentHostKey()
        val targetVer = hostUpdateStatus.latestVersion
        isHostUpdatePolling = true
        userInitiatedUpdateHostKey = targetHostKey
        applyLiveHostUpdateStatus(hostUpdateStatus.copy(state = "downloading", progress = 0, error = ""), targetHostKey)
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
                if (currentHostKey() != targetHostKey) return@launch
                applyLiveHostUpdateStatus(initRes, targetHostKey)
                updateHostUpdateBannerUi()
                if (initRes.state == "error") {
                    Toast.makeText(
                        this@LauncherActivity,
                        AppI18n.fmt(uiS.hostUpdateFailedFmt, initRes.error),
                        Toast.LENGTH_LONG
                    ).show()
                    return@launch
                }

                var sawDrop = false
                var consecutiveDrops = 0
                var completedInfo: DiscoveredHost? = null
                val deadline = System.currentTimeMillis() + 90_000L
                while (isActive && System.currentTimeMillis() < deadline) {
                    delay(700L)
                    if (currentHostKey() != targetHostKey) return@launch
                    val info = withContext(Dispatchers.IO) {
                        Desk2XRProtocol.fetchHostInfo(h.ip, h.port, 2500, h.via)
                    }
                    if (currentHostKey() != targetHostKey) return@launch
                    if (info == null) {
                        consecutiveDrops++
                        if (consecutiveDrops >= 2) {
                            sawDrop = true
                            applyLiveHostUpdateStatus(hostUpdateStatus.copy(state = "installing"), targetHostKey)
                            updateHostUpdateBannerUi()
                        }
                        continue
                    }
                    consecutiveDrops = 0
                    val u = info.updateStatus
                    if (!forceReinstallSetup && targetVer.isNotEmpty() && info.version == targetVer) {
                        completedInfo = info
                        break
                    }
                    if (sawDrop && u.state == "idle" && (forceReinstallSetup || !u.updateAvailable)) {
                        completedInfo = info
                        break
                    }
                    applyLiveHostUpdateStatus(u, targetHostKey)
                    updateHostUpdateBannerUi()
                    if (u.state == "available" && u.error == "uac_cancelled") {
                        userInitiatedUpdateHostKey = ""
                        updateHostUpdateBannerUi()
                        return@launch
                    }
                    if (u.state == "error") {
                        Toast.makeText(
                            this@LauncherActivity,
                            AppI18n.fmt(uiS.hostUpdateFailedFmt, u.error),
                            Toast.LENGTH_LONG
                        ).show()
                        return@launch
                    }
                }

                if (completedInfo != null && currentHostKey() == targetHostKey) {
                    userInitiatedUpdateHostKey = ""
                    applyLiveHostUpdateStatus(completedInfo.updateStatus, targetHostKey)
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
                } else if (currentHostKey() == targetHostKey) {
                    updateHostUpdateBannerUi()
                }
            } catch (e: Exception) {
                if (currentHostKey() == targetHostKey) {
                    applyLiveHostUpdateStatus(hostUpdateStatus.copy(state = "error", error = e.message ?: ""), targetHostKey)
                    updateHostUpdateBannerUi()
                }
            } finally {
                if (currentHostKey() == targetHostKey) {
                    isHostUpdatePolling = false
                    updateHostUpdateBannerUi()
                }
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
            syncDiscoveredAddressesToSavedHosts(found)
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
        if (XrViewShareController.isActiveForHost(key)) {
            XrViewShareController.stop(this)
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
            isHostUpdatePolling = false
            userInitiatedUpdateHostKey = ""
            updateHostUpdateBannerUi()
            displayCanvas.clearThumbnails()
            displayCanvas.setState(emptyList(), emptySet(), Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
            sourcesContainer.removeAllViews()
            lastRenderedWindowsSig = ""
            val s = AppI18n.s(this)
            appWindowsToggleBtn.text = AppI18n.fmt(s.appWindowsToggleFmt, 0, if (isAppWindowsExpanded) "▴" else "▾")
            updateDisplayControlUi(
                DisplayState(vddAvailable = false, arOnlyMode = false, virtualCount = 0, physicalActiveCount = 1)
            )
            updateBulkMonitorButton()
            updateAudioControlUi()
            updatePcKbControlUi()
            updateXrViewControlUi()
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
        val nextKey = host.hostId.ifEmpty { host.ip }
        if (nextKey != prevHostKey) {
            isHostUpdatePolling = false
            userInitiatedUpdateHostKey = ""
            hostUpdateStatus = host.updateStatus
            updateHostUpdateBannerUi()
        }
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
                recordHostMonitors(activeHostKey, finalRes.monitors)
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
                if (!suppressStartupAutoOpenFromFullSpaceExit && didAutoRestore && finalSt?.arOnlyMode == true && StreamWindowRegistry.openMonitorCountForHost(activeHostKey) == 0) {
                    openMonitorBatch(activeHost.ip, activeHostKey, finalRes.monitors.filter { it.isVirtual }, finalRes.monitors)
                }
                if (finalSt != null) {
                    lastDisplayState = finalSt
                    updateDisplayControlUi(finalSt)
                }
                syncSettingsCoordinatorSnapshot()
                if (!isHostUpdatePolling && currentHostKey() == activeHostKey &&
                    (pingUpd.version.isNotEmpty() || pingUpd.updateAvailable)
                ) {
                    applyLiveHostUpdateStatus(pingUpd, activeHostKey)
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
                updateXrViewControlUi()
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
                    lastRenderedWindowsSig = ""
                    updateHostSelectorUi(connected = false)
                    refreshOnlineHostsQuietly(includeSubnetSweep = false)
                    showOnboardingCard(true)
                    statusText.text = errMsg
                }
            }
        }
    }

    private fun showHostPickerDialog() {
        HostPickerDialog(
            activity = this,
            prefs = prefs,
            scope = scope,
            getDiscoveredHosts = { discoveredHosts },
            setDiscoveredHosts = { discoveredHosts = it },
            markInitialSearchDone = { isInitialHostSearching = false },
            getCurrentHost = { currentHost },
            getLastConnectedIp = { lastConnectedIp },
            isCurrentHostConnected = { isCurrentHostConnected },
            onUpdateHostTabsUi = { updateHostTabsUi() },
            onConnectToHost = { connectToHost(it) },
            onRetrySavedHost = { retrySavedHostFromPicker(it) },
            onLaunchQrScanner = { launchQrScanner() },
            onPromptManualIp = { promptManualIpDialog() },
        ).show()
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
        } else if (requestCode == StreamPanelSession.REQ_RECORD_AUDIO_VOICE_DECK &&
            grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED
        ) {
            StreamWindowRegistry.findGamepadTargetWindow()?.onRecordAudioPermissionGranted()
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
        } else if (requestCode == FullSpaceSessionController.REQ_HEAD_TRACKING_FOLLOW) {
            val granted = grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED
            FullSpaceSessionController.onHeadTrackingPermissionResult(granted)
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
        currentHostVolumePercent(curKey)
        currentHostMicGainPercent(curKey)

        spkBtn.iconActive = spkOnHere
        spkBtn.activeOnOtherHost = !spkOnHere && anyOtherActive
        spkBtn.contentDescription = if (spkOnHere) s.pcAudioOn else s.pcAudioOff

        micBtn.iconActive = micOnHere
        micBtn.activeOnOtherHost = !micOnHere && micElsewhere
        micBtn.contentDescription = if (micOnHere) s.micQuickOn else s.micQuickOff
    }

    private fun onSpkButtonClicked() {
        val curKey = currentHostKey()
        val nextSpk = !AudioBridge.isSpeakerOn(curKey)
        if (nextSpk && currentHostVolumePercent(curKey) == 0) {
            applyHostVolumePercent(100, persist = true)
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
        if (!micOnHere && currentHostMicGainPercent(curKey) == 0) {
            applyHostMicGainPercent(100, persist = true)
        }
        applyAudioToggle(AudioBridge.isSpeakerOn(curKey), !micOnHere, AudioBridge.mutePcOn)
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

    private fun updateXrViewControlUi() {
        if (!::xrViewBtn.isInitialized) return
        val s = AppI18n.s(this)
        val curKey = currentHostKey()
        val connected = (currentHost != null && isCurrentHostConnected)
        if (XrViewShareController.isActiveForOtherHost(curKey)) {
            val otherName = XrViewShareController.currentHostName.ifEmpty { "PC" }
            xrViewBtn.text = AppI18n.fmt(s.xrViewOtherShortFmt, otherName)
            stylePillButton(
                xrViewBtn,
                MonochromeTokens.SURFACE_CONTAINER_HIGH,
                Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                cornerDp = 10,
                strokeHex = MonochromeTokens.ACCENT_LIGHT
            )
        } else if (XrViewShareController.isActiveForHost(curKey) ||
            (XrViewShareController.isRunning && curKey.isEmpty())
        ) {
            xrViewBtn.text = s.sidebarXrViewOnBtn
            stylePillButton(
                xrViewBtn,
                MonochromeTokens.ACCENT_LIGHT,
                Color.parseColor(MonochromeTokens.ON_ACCENT_DARK),
                cornerDp = 10
            )
        } else {
            xrViewBtn.text = s.sidebarXrViewOffBtn
            stylePillButton(
                xrViewBtn,
                if (connected) MonochromeTokens.SURFACE_CONTAINER_HIGH else "#16171A",
                Color.parseColor(if (connected) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_DISABLED),
                cornerDp = 10,
                strokeHex = MonochromeTokens.BORDER_SUBTLE
            )
        }
    }

    private fun buildXrViewSettingsCategory(s: AppStrings): SettingsTwoPaneView.CategorySpec {
        val xs = AppI18n.xrViewSettings(this)
        val metrics = XrViewShareController.resolveDeviceCaptureMetrics(this)
        val excl = XrViewShareController.getExcludeFromPcCapture(this)
        val stopOff = XrViewShareController.getStopOnScreenOff(this)
        val curKey = currentHostKey()
        val catSummary = when {
            XrViewShareController.isActiveForHost(curKey) ||
                XrViewShareController.isActiveForOtherHost(curKey) ->
                AppI18n.fmt(xs.catSummaryActiveFmt, XrViewShareController.currentHostName.ifEmpty { "PC" })
            else -> AppI18n.fmt(xs.catSummaryIdleFmt, metrics.width, metrics.height, metrics.fps)
        }
        return SettingsTwoPaneView.CategorySpec(
            id = "xr_view",
            icon = SettingsIcon.XR_VIEW,
            title = xs.catTitle,
            summary = catSummary
        ) { pane ->
            pane.addSection(xs.secMain) {
                val activeForCur = XrViewShareController.isActiveForHost(curKey)
                val activeForOther = XrViewShareController.isActiveForOtherHost(curKey)
                val actionTitle = when {
                    activeForCur -> AppI18n.fmt(xs.statusActiveTitleFmt, XrViewShareController.currentHostName.ifEmpty { "PC" })
                    activeForOther -> AppI18n.fmt(xs.statusOtherTitleFmt, XrViewShareController.currentHostName.ifEmpty { "PC" })
                    else -> xs.statusIdleTitle
                }
                val actionSummary = when {
                    activeForCur -> xs.statusActiveSummary
                    activeForOther -> AppI18n.fmt(xs.statusOtherSummaryFmt, currentHost?.name ?: curKey)
                    else -> xs.statusIdleSummary
                }
                addActionRow(
                    title = actionTitle,
                    summary = actionSummary,
                    trailingText = if (activeForCur || activeForOther) s.xrViewStopBtn else "Start",
                    destructive = activeForCur,
                    enabled = activeForCur || activeForOther || (currentHost != null && isCurrentHostConnected)
                ) {
                    onXrViewButtonClicked()
                    rebuildAppSettingsPage(preserveNavigation = true)
                }

                addSwitchRow(
                    title = xs.stopOnScreenOffTitle,
                    summary = xs.stopOnScreenOffSummary,
                    checked = stopOff
                ) { next ->
                    XrViewShareController.setStopOnScreenOff(this@LauncherActivity, next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }

                addSwitchRow(
                    title = xs.excludeCaptureTitle,
                    summary = xs.excludeCaptureSummary,
                    checked = excl
                ) { next ->
                    XrViewShareController.setExcludeFromPcCapture(this@LauncherActivity, next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
            }
        }
    }

    private fun buildXrViewProjectionIntent(
        mpm: android.media.projection.MediaProjectionManager,
    ): Intent = mpm.createScreenCaptureIntent()

    private fun startXrViewForCurrentHost() {
        val s = AppI18n.s(this)
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty() || !isCurrentHostConnected) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
            checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
        ) {
            val alreadyPrompted = prefs.getBoolean("xr_view_notif_perm_prompted", false)
            if (!alreadyPrompted || shouldShowRequestPermissionRationale(Manifest.permission.POST_NOTIFICATIONS)) {
                prefs.edit().putBoolean("xr_view_notif_perm_prompted", true).apply()
                xrViewNotifPermLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
                return
            }
        }
        proceedStartXrViewForCurrentHost()
    }

    private fun proceedStartXrViewForCurrentHost() {
        val s = AppI18n.s(this)
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty() || !isCurrentHostConnected) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        val port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
        val hostKey = currentHostKey()
        val hostName = currentHost?.name ?: ip
        XrViewShareController.start(
            ctx = this,
            ip = ip,
            port = port,
            token = token,
            hostKey = hostKey,
            hostName = hostName,
            onNeedMediaProjection = {
                if (!isFinishing && !isDestroyed) {
                    val mpm = getSystemService(MEDIA_PROJECTION_SERVICE) as? android.media.projection.MediaProjectionManager
                    if (mpm != null) {
                        xrViewMediaProjLauncher.launch(buildXrViewProjectionIntent(mpm))
                    }
                }
            }
        )
    }

    private fun onXrViewButtonClicked() {
        val s = AppI18n.s(this)
        val curKey = currentHostKey()
        if (XrViewShareController.isActiveForOtherHost(curKey)) {
            val otherName = XrViewShareController.currentHostName.ifEmpty { "PC" }
            val curName = currentHost?.name ?: curKey
            MaterialAlertDialogBuilder(this)
                .setTitle(AppI18n.fmt(s.xrViewSwitchHostTitleFmt, otherName))
                .setItems(
                    arrayOf(
                        AppI18n.fmt(s.xrViewSwitchToThisPcFmt, curName),
                        s.xrViewStopBtn
                    )
                ) { _, idx ->
                    when (idx) {
                        0 -> startXrViewForCurrentHost()
                        1 -> XrViewShareController.stop(this)
                    }
                }
                .setNegativeButton(s.cancelBtn, null)
                .show()
            return
        }
        if (XrViewShareController.isRunning || XrViewShareController.isConnecting) {
            XrViewShareController.stop(this)
            return
        }
        startXrViewForCurrentHost()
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
        WirelessAdbPairingDialog(
            activity = this,
            scope = scope,
            onRegisterWatcherCleanup = { cleanup ->
                wirelessPairWatcherCleanup?.invoke()
                wirelessPairWatcherCleanup = cleanup
            },
            onUnregisterWatcherCleanup = { cleanup ->
                if (wirelessPairWatcherCleanup === cleanup) {
                    wirelessPairWatcherCleanup = null
                }
            },
            onPairedAndActivated = { activatePcKbForCurrentHost() },
        ).show(hostIp, hostPort, token)
    }

    internal fun currentHostKey(): String {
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

    private fun currentHostMicGainPercent(hostKey: String = currentHostKey()): Int {
        if (hostKey.isNotEmpty() && loadedHostMicGains.add(hostKey)) {
            val prefKey = "audio_mic_gain_pct_$hostKey"
            if (prefs.contains(prefKey)) {
                AudioBridge.setMicGainPercent(
                    prefs.getInt(prefKey, AudioBridge.getMicGainPercent("")),
                    hostKey,
                    notify = false
                )
            }
        }
        return AudioBridge.getMicGainPercent(hostKey)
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
                recordHostMonitors(activeHost.hostId.ifEmpty { activeHost.ip }, res.monitors)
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
                if (!isHostUpdatePolling && activeHost !== initialHost && activeHost.version.isNotEmpty()) {
                    applyLiveHostUpdateStatus(activeHost.updateStatus, activeHost.hostId.ifEmpty { activeHost.ip })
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
                val hasActiveStream = StreamWindowRegistry.activeHostKeys().isNotEmpty()
                val shouldRefreshOnline = if (hasActiveStream) (heartTick % 9 == 0) else (heartTick % 3 == 0)
                if (shouldRefreshOnline && isActivityVisible) {
                    refreshOnlineHostsQuietly(
                        includeSubnetSweep = false,
                        unicastSavedOnly = hasActiveStream || isCurrentHostConnected
                    )
                }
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

                val pingKey = currentHostKey()
                val pingUpd = withContext(Dispatchers.IO) {
                    try {
                        Desk2XRProtocol.pingHost(ip, h?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                    } catch (_: Exception) {
                        null
                    }
                }
                if (pingUpd != null && !isHostUpdatePolling && pingKey.isNotEmpty() && currentHostKey() == pingKey &&
                    (pingUpd.version.isNotEmpty() || pingUpd.updateAvailable || hostUpdateStatus.state != "idle")
                ) {
                    if (pingUpd != hostUpdateStatus) {
                        applyLiveHostUpdateStatus(pingUpd, pingKey)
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
        val hKey = currentHostKey()
        ArLayoutPresetsDialog(
            activity = this,
            scope = scope,
            getLastDisplayState = { lastDisplayState },
            getLastMonitors = { lastMonitors },
            isBusyTopology = { isBusyTopology },
            setBusyTopology = { isBusyTopology = it },
            addRestoringHostKey = { restoringHostKeys.add(it) },
            removeRestoringHostKey = { restoringHostKeys.remove(it) },
            setStatusText = { statusText.text = it },
            onShowVddRequiredToast = { showVddRequiredToast(updateStatusBar = false) },
            onApplyTopologyRefreshResult = { targetIp, rSt, rRes -> applyTopologyRefreshResult(targetIp, rSt, rRes) },
            onOpenMonitorBatch = { targetIp, targetKey, vms, allMons -> openMonitorBatch(targetIp, targetKey, vms, allMons) },
            onBuildFullSpaceSpecs = { targetIp, targetHost, targetKey, targetTok, targetMons, allMons ->
                buildFullSpaceSpecsForMonitors(targetIp, targetHost, targetKey, targetTok, targetMons, allMons)
            },
            onRefreshToggleStates = { refreshToggleStates() },
            formatModeSwitchError = { msg -> formatModeSwitchError(msg) },
        ).show(h, hKey, ip, token)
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
                recordHostMonitors(hKey, res.monitors)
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
        recordHostMonitors(currentHostKey(), res.monitors)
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
                recordHostMonitors(currentHostKey(), res.monitors)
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
                    recordHostMonitors(currentHostKey(), res.monitors)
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
        recordHostMonitors(hostKey, res.monitors)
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

        if (!isAppWindowsExpanded) {
            if (sourcesContainer.childCount > 0) {
                sourcesContainer.removeAllViews()
                lastRenderedWindowsSig = ""
            }
            return
        }
        val winSig = buildString {
            append(hostKey).append('|').append(ip).append('|')
            for (w in res.windows) {
                val uri = StreamWindowRegistry.buildUri(hostKey, "window", w.id)
                val isOpen = StreamWindowRegistry.isOpen(this@LauncherActivity, uri)
                append(w.id).append(':').append(w.title).append(':').append(w.process)
                    .append(':').append(if (isOpen) '1' else '0').append(';')
            }
        }
        if (winSig == lastRenderedWindowsSig && sourcesContainer.childCount == res.windows.size) {
            return
        }
        lastRenderedWindowsSig = winSig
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

    private fun encodeOverlayMonitorsJson(monitors: List<MonitorItem>): String =
        FullSpaceSessionController.encodeMonitorsTopologyJson(monitors)

    internal fun buildFullSpaceSpecsForMonitors(
        ip: String,
        host: DiscoveredHost,
        hostKey: String,
        token: String,
        targetMonitors: List<MonitorItem>,
        allMonitors: List<MonitorItem>,
    ): List<FullSpaceStreamSpec> {
        val topoJson = if (allMonitors.isNotEmpty()) encodeOverlayMonitorsJson(allMonitors) else null
        return targetMonitors.map { m ->
            val uri = StreamWindowRegistry.buildUri(hostKey, "monitor", m.id)
            FullSpaceStreamSpec(
                uriStr = uri.toString(),
                hostKey = hostKey,
                ip = ip,
                hostId = host.hostId,
                hostName = host.name,
                isUsbWired = host.isUsbWired || ip == "127.0.0.1",
                port = host.port,
                token = token,
                type = "monitor",
                id = m.id,
                label = "Monitor ${m.id}: ${m.name}",
                fps = selectedFps,
                bitrate = selectedBitrateMbps * 1_000_000,
                codec = selectedCodec,
                srcWidth = m.width,
                srcHeight = m.height,
                isPrimary = m.isPrimary,
                showPlacementOverlay = targetMonitors.size >= 2 && allMonitors.size >= 2,
                overlayMonitorsJson = topoJson,
            )
        }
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
        if (FullSpaceSessionController.isFullSpaceActive) {
            val h = currentHost
            val tok = currentToken()
            if (h != null && !tok.isNullOrEmpty()) {
                val specs = buildFullSpaceSpecsForMonitors(ip, h, hostKey, tok, pendingTargets, allHostMonitors)
                if (FullSpaceSessionController.openStreamBatchInFullSpace(specs, allHostMonitors)) {
                    return
                }
            }
        }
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

    private fun writeTestStateDump() {
        try {
            val outDir = getExternalFilesDir(null) ?: filesDir
            val outFile = java.io.File(outDir, "desk2xr_test_state.json")
            val tmpFile = java.io.File(outDir, "desk2xr_test_state.json.tmp")
            val tasksArr = org.json.JSONArray()
            val am = getSystemService(android.app.ActivityManager::class.java)
            if (am != null) {
                for (t in am.appTasks) {
                    val info = try { t.taskInfo } catch (_: Exception) { null } ?: continue
                    val vis = if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.S_V2) {
                        info.isVisible
                    } else {
                        false
                    }
                    tasksArr.put(org.json.JSONObject().apply {
                        put("taskId", info.taskId)
                        put("isVisible", vis)
                        put("baseComponent", info.baseIntent?.component?.className ?: "")
                        put("dataUri", info.baseIntent?.dataString ?: "")
                    })
                }
            }
            val hostsArr = org.json.JSONArray()
            for ((idx, h) in discoveredHosts.withIndex()) {
                hostsArr.put(org.json.JSONObject().apply {
                    put("index", idx)
                    put("hostId", h.hostId)
                    put("name", h.name)
                    put("ip", h.ip)
                })
            }
            val json = org.json.JSONObject().apply {
                put("launcherVisible", isActivityVisible)
                put("launcherTaskId", taskId)
                put("currentHostKey", currentHostKey())
                put("discoveredHosts", hostsArr)
                put("knownMonitorsCount", lastMonitors.size)
                put("knownHostsCount", knownMonitorsByHost.size)
                put("appTasks", tasksArr)
                put("outerFrameSizePx", outerFrameView?.let {
                    org.json.JSONArray().put(it.width).put(it.height)
                })
                put("xr", FullSpaceSessionController.buildTestTelemetryJson(this@LauncherActivity))
            }
            tmpFile.writeText(json.toString(2), Charsets.UTF_8)
            if (!tmpFile.renameTo(outFile)) {
                outFile.writeText(json.toString(2), Charsets.UTF_8)
                tmpFile.delete()
            }
            android.util.Log.i("Desk2XR-TestApi", "STATE_WRITTEN path=${outFile.absolutePath}")
        } catch (t: Throwable) {
            android.util.Log.w("Desk2XR-TestApi", "STATE_WRITE_FAILED: ${t.message}")
        }
    }

    fun presentFullSpaceChromeMenu(menuOverlay: View, open: Boolean): Int {
        if (isFinishing || isDestroyed) return 0
        val host = fullSpaceChromeMenuHost ?: return 0
        if (open) {
            (menuOverlay.parent as? android.view.ViewGroup)?.let {
                if (it !== host) it.removeView(menuOverlay)
            }
            if (menuOverlay.parent !== host) {
                host.addView(
                    menuOverlay,
                    FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        FrameLayout.LayoutParams.MATCH_PARENT
                    )
                )
            }
            host.visibility = View.VISIBLE
            host.bringToFront()
        } else {
            host.visibility = View.GONE
        }
        return host.width.takeIf { it > 0 } ?: (outerFrameView?.width ?: 1363)
    }

    fun openAppSettingsFromChrome() {
        if (!isAppSettingsOpen) {
            openAppSettings()
        }
    }

    private fun updateFullSpaceControlUi() {
        if (!::fullSpaceBtn.isInitialized) return
        val s = AppI18n.s(this)
        val inFull = FullSpaceSessionController.isFullSpaceActive
        if (inFull) {
            fullSpaceBtn.text = s.sidebarFullSpaceOnBtn
            stylePillButton(fullSpaceBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10)
        } else {
            fullSpaceBtn.text = s.sidebarFullSpaceOffBtn
            stylePillButton(fullSpaceBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 10, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        }
        window?.setBackgroundDrawable(
            android.graphics.drawable.ColorDrawable(
                if (inFull) Color.TRANSPARENT else Color.parseColor(MonochromeTokens.BG_PAGE_OPAQUE)
            )
        )
        outerFrameView?.let { frame ->
            val density = resources.displayMetrics.density
            if (inFull) {
                val cornerPx = 32f * density
                frame.outlineProvider = object : android.view.ViewOutlineProvider() {
                    override fun getOutline(view: View, outline: android.graphics.Outline) {
                        outline.setRoundRect(0, 0, view.width, view.height, cornerPx)
                    }
                }
                frame.clipToOutline = true
                frame.foreground = SpatialPanelRimDrawable(density, cornerRadiusDp = 32f, strokeWidthDp = 1.5f)
            } else {
                frame.clipToOutline = false
                frame.foreground = null
            }
        }
    }

    private fun recordHostMonitors(hostKey: String, monitors: List<MonitorItem>) {
        if (hostKey.isNotEmpty() && monitors.isNotEmpty()) {
            knownMonitorsByHost[hostKey] = monitors
        }
    }

    fun getKnownMonitorsByHost(): Map<String, List<MonitorItem>> {
        val out = HashMap<String, List<MonitorItem>>(knownMonitorsByHost)
        val hk = currentHostKey()
        if (hk.isNotEmpty() && lastMonitors.isNotEmpty()) {
            out[hk] = lastMonitors
        }
        return out
    }

    fun captureRecycleSnapshot(): LauncherRecycleSnapshot = LauncherRecycleSnapshot(
        currentHost = currentHost,
        lastConnectedIp = lastConnectedIp,
        lastMonitors = lastMonitors,
        lastSources = lastSources,
        lastDisplayState = lastDisplayState,
        knownMonitorsByHost = getKnownMonitorsByHost(),
    )

    private fun applyRecycleSnapshotIfPresent(snap: LauncherRecycleSnapshot) {
        knownMonitorsByHost.clear()
        knownMonitorsByHost.putAll(snap.knownMonitorsByHost)
        if (snap.currentHost != null) {
            currentHost = snap.currentHost
            isCurrentHostConnected = true
            isInitialHostSearching = false
            activatedSessionHostKeys.add(snap.currentHost.hostId.ifEmpty { snap.currentHost.ip })
        }
        if (snap.lastConnectedIp.isNotEmpty()) {
            lastConnectedIp = snap.lastConnectedIp
        }
        lastMonitors = snap.lastMonitors
        lastSources = snap.lastSources
        lastDisplayState = snap.lastDisplayState
        showOnboardingCard(false)
        snap.lastDisplayState?.let { updateDisplayControlUi(it) }
        val res = snap.lastSources
        val ip = snap.lastConnectedIp
        if (res != null && ip.isNotEmpty()) {
            renderSources(ip, res)
        }
        updateBulkMonitorButton()
        updateHostSelectorUi(connected = snap.currentHost != null)
        refreshToggleStates()
    }

    fun reopenStreamsInHomeSpace(specs: List<FullSpaceStreamSpec>) {
        val monitorCountByHost = HashMap<String, Int>()
        for (s in specs) {
            if (s.type == "monitor") {
                monitorCountByHost[s.hostKey] = (monitorCountByHost[s.hostKey] ?: 0) + 1
            }
        }
        for (spec in specs) {
            val uri = Uri.parse(spec.uriStr)
            if (StreamWindowRegistry.isOpen(this, uri)) continue
            val (boundW, boundH) = if (spec.homeWindowWidthPx >= 480 && spec.homeWindowHeightPx >= 270) {
                clampNativeBounds(spec.homeWindowWidthPx, spec.homeWindowHeightPx)
            } else {
                clampNativeBounds(spec.srcWidth, spec.srcHeight)
            }
            val hostMons = knownMonitorsByHost[spec.hostKey] ?: if (spec.hostKey == currentHostKey()) lastMonitors else emptyList()
            val showOverlay = spec.type == "monitor" &&
                (monitorCountByHost[spec.hostKey] ?: 0) >= 2 &&
                hostMons.size >= 2
            val seq = StreamWindowRegistry.markLaunching(uri)
            val intent = Intent(this, StreamWindowActivity::class.java).apply {
                data = uri
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                putExtra("launchSeq", seq)
                putExtra("ip", spec.ip)
                putExtra("hostId", spec.hostId)
                putExtra("hostName", spec.hostName)
                putExtra("isUsbWired", spec.isUsbWired)
                putExtra("port", spec.port)
                putExtra("token", spec.token)
                putExtra("type", spec.type)
                putExtra("id", spec.id)
                putExtra("label", spec.label)
                putExtra("fps", spec.fps)
                putExtra("bitrate", spec.bitrate)
                putExtra("codec", spec.codec)
                putExtra("srcWidth", spec.srcWidth)
                putExtra("srcHeight", spec.srcHeight)
                putExtra("is_primary", spec.isPrimary)
                putExtra("showPlacementOverlay", showOverlay)
                if (hostMons.isNotEmpty()) {
                    putExtra("hostTopologyJson", encodeOverlayMonitorsJson(hostMons))
                }
                if (showOverlay) {
                    putExtra("overlayMonitorsJson", encodeOverlayMonitorsJson(hostMons))
                }
            }
            val opts = android.app.ActivityOptions.makeBasic().apply {
                launchBounds = android.graphics.Rect(0, 0, boundW, boundH)
            }
            try {
                startActivity(intent, opts.toBundle())
            } catch (_: Exception) {
            }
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
        if (FullSpaceSessionController.isFullSpaceActive) {
            val spec = FullSpaceStreamSpec(
                uriStr = uri.toString(),
                hostKey = hKey,
                ip = liveIp,
                hostId = currentHost?.hostId ?: "",
                hostName = currentHost?.name ?: "",
                isUsbWired = currentHost?.isUsbWired == true || liveIp == "127.0.0.1",
                port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT,
                token = token,
                type = type,
                id = id,
                label = label,
                fps = selectedFps,
                bitrate = selectedBitrateMbps * 1_000_000,
                codec = selectedCodec,
                srcWidth = srcW,
                srcHeight = srcH,
                isPrimary = type == "monitor" && overlayMonitors.firstOrNull { it.id == id }?.isPrimary == true,
                showPlacementOverlay = showPlacementOverlay,
                overlayMonitorsJson = if (overlayMonitors.isNotEmpty()) encodeOverlayMonitorsJson(overlayMonitors) else null,
            )
            if (FullSpaceSessionController.openStreamPanel(spec, overlayMonitors)) {
                return
            }
        }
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
            if (overlayMonitors.isNotEmpty()) {
                putExtra("hostTopologyJson", encodeOverlayMonitorsJson(overlayMonitors))
            }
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
