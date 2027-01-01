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
        internal const val FEEDBACK_FORM_JA_URL =
            "https://docs.google.com/forms/d/e/1FAIpQLSeJwLOff_Mw5_TTG3bTZ2vJkb1cBo5um5NVtz4UeZhSwDbzmg/viewform"
        internal const val FEEDBACK_JA_ENTRY_VERSION = "entry.79499372"
        internal const val FEEDBACK_JA_ENTRY_DEVICE = "entry.521696023"

        internal const val FEEDBACK_FORM_EN_URL =
            "https://docs.google.com/forms/d/e/1FAIpQLSfGSQEjYxlTLvzw17uX5Wx_HCnBXY7O8FDvBhTRwJTWnrAsNw/viewform"
        internal const val FEEDBACK_EN_ENTRY_VERSION = "entry.279621763"
        internal const val FEEDBACK_EN_ENTRY_DEVICE = "entry.1021052179"

        internal const val GITHUB_ISSUES_URL = "https://github.com/Torch-Katsuragi/desk2xr/issues"
        internal const val DISCORD_INVITE_URL = "https://discord.gg/ZeGF6suAHf"
        internal const val CHANGELOG_URL = "https://torch-katsuragi.github.io/desk2xr/changelog/"
        internal val INTERNAL_SUMMON_TOKEN: String = java.util.UUID.randomUUID().toString()
        internal const val EXTRA_INTERNAL_SUMMON_TOKEN = "internal_summon_token"
        private val crashCodecGuardInstalled = java.util.concurrent.atomic.AtomicBoolean(false)
    }

    private var thermalStatusListener: android.os.PowerManager.OnThermalStatusChangedListener? = null

    internal val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    internal lateinit var prefs: android.content.SharedPreferences

    internal lateinit var hostTabsScroll: HorizontalScrollView
    internal var outerFrameView: FrameLayout? = null
    internal var fullSpaceChromeMenuHost: FrameLayout? = null
    internal lateinit var hostTabsRow: LinearLayout
    internal lateinit var appSettingsBtn: View
    internal lateinit var headerSubtitleView: TextView
    internal lateinit var homeBodyContainer: LinearLayout
    internal lateinit var hostWorkspaceContainer: LinearLayout
    internal lateinit var controlCenterView: LauncherControlCenterView
    internal var isControlCenterMode: Boolean = false
        private set
    internal lateinit var statusText: TextView
    internal lateinit var displayStageFrame: FrameLayout
    internal lateinit var displayCanvas: DisplayCanvasView
    internal lateinit var stageHeaderBar: LinearLayout
    internal lateinit var stageTabMonitorsBtn: Button
    internal lateinit var stageTabAppsBtn: Button
    internal lateinit var appGridHoverInfoView: TextView
    internal lateinit var stageHeaderFlexSpacer: View
    internal lateinit var appGridRefreshBtn: Button
    internal lateinit var appIconGrid: AppWindowIconGridView
    internal lateinit var embeddedTaskbarDock: EmbeddedTaskbarDockView
    internal lateinit var onboardingCard: LinearLayout
    internal lateinit var appSettingsPage: SettingsTwoPaneView
    internal lateinit var monitorSettingsOverlay: FrameLayout
    internal lateinit var monitorPreviewImage: ImageView
    internal lateinit var monitorSettingsCtrl: MonitorSettingsPageController
    internal lateinit var modeBtn: Button
    internal lateinit var modeBtnSpacer: View
    internal lateinit var addVirtMonBtn: Button
    internal lateinit var addVirtMonBtnSpacer: View
    internal lateinit var blackoutBtn: Button
    internal lateinit var blackoutBtnSpacer: View
    internal lateinit var spatialAudioBtn: Button
    internal lateinit var spatialAudioBtnSpacer: View
    internal lateinit var presetsBtn: Button
    internal lateinit var xrViewBtn: Button
    internal lateinit var quickAdjustHud: QuickAdjustHudOverlay
    internal lateinit var initialSetupOverlay: InitialSetupOverlayView
    internal var devModeObserver: ContentObserver? = null
    internal var wirelessPairWatcherCleanup: (() -> Unit)? = null
    internal val fullSpaceListener: (Boolean) -> Unit = { _ ->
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
    internal lateinit var hostUpdateBanner: LinearLayout
    internal lateinit var hostUpdateBannerText: TextView
    internal lateinit var hostUpdateActionBtn: Button
    internal lateinit var hostSetupBanner: LinearLayout
    internal lateinit var hostSetupBannerText: TextView
    internal lateinit var hostSetupActionBtn: Button
    internal var currentHostSetupAction: String = ""
    internal val dismissedHostSetupIssues = HashSet<String>()
    internal lateinit var appUpdateBanner: LinearLayout
    internal lateinit var appUpdateBannerText: TextView
    internal lateinit var appUpdateActionBtn: Button
    internal var dismissedAppUpdateVer: String = ""
    internal var dismissedPlayUpdateVersionCode: Int = -1
    internal var appUpdateManager: AppUpdateManager? = null
    internal var playAvailableUpdateInfo: AppUpdateInfo? = null
    @Volatile
    internal var githubLatestReleaseVer: String = ""
    internal var lastGithubReleaseCheckMs: Long = 0L

    internal var selectedBitrateMbps = 50
    internal var selectedFps = 72
    internal var selectedCodec = "hevc10"
    internal var lastMonitors: List<MonitorItem> = emptyList()
    internal val knownMonitorsByHost = java.util.concurrent.ConcurrentHashMap<String, List<MonitorItem>>()
    internal val cachedSourcesByHost = java.util.concurrent.ConcurrentHashMap<String, SourcesResult>()
    internal val cachedDisplayStateByHost = java.util.concurrent.ConcurrentHashMap<String, DisplayState>()
    internal val cachedThumbnailsByHost = java.util.concurrent.ConcurrentHashMap<String, HashMap<String, Bitmap>>()
    internal lateinit var stageLoadingOverlay: LinearLayout
    internal lateinit var stageLoadingText: TextView
    internal var isStageLoading: Boolean = false
    internal var lastSources: SourcesResult? = null
    internal var currentHost: DiscoveredHost? = null
    internal var discoveredHosts: List<DiscoveredHost> = emptyList()
    internal var lastConnectedIp: String = ""
    internal var lastDisplayState: DisplayState? = null
    internal var hostUpdateStatus: HostUpdateStatus = HostUpdateStatus()
    internal var isHostUpdatePolling = false
    internal var userInitiatedUpdateHostKey: String = ""
    internal val autoHostUpdateCheckMs = HashMap<String, Long>()
    internal data class PreAppsDisplaySnapshot(
        val wasArOnly: Boolean,
        val virtualCount: Int,
        val wasBlackout: Boolean,
    )

    internal var isBusyTopology = false
    internal var stageMode: String = "monitors"
    internal val stageModeByHost = HashMap<String, String>()
    internal val preAppsSnapshotByHost = HashMap<String, PreAppsDisplaySnapshot>()
    internal var isAppWindowsExpanded = false
    internal var lastRenderedWindowsSig: String = ""
    internal var lastRenderedTabsSig: String = ""
    internal var isActivityVisible = false
    internal var isAppSettingsOpen = false
    internal data class DetectedVrHostInfo(
        val hostKey: String,
        val hostName: String,
        val ip: String,
        val port: Int,
        val token: String,
        val isUsbWired: Boolean,
        val appName: String,
    )

    private var pcvrAutoDetectJob: Job? = null
    private val dismissedVrPromptHostKeys = HashSet<String>()
    private val activeVrStreamAppByHostKey = java.util.concurrent.ConcurrentHashMap<String, String>()
    internal val detectedVrHostsByKey = java.util.concurrent.ConcurrentHashMap<String, DetectedVrHostInfo>()

    internal fun primaryDetectedVrHost(): DetectedVrHostInfo? =
        detectedVrHostsByKey[currentHostKey()] ?: detectedVrHostsByKey.values.firstOrNull()
    internal var suppressStartupAutoOpenFromFullSpaceExit = false
    internal var proxySoftKbEditText: EditText? = null
    internal var proxySoftKbTarget: StreamPanelSession? = null
    private var launcherSoloMetaDown = false
    internal val explicitPhysicalLitHosts = HashSet<String>()
    internal val autoBlackoutInitializedHosts = HashSet<String>()
    internal var isResettingProxyIme = false
    internal var liveStreamTelemetryView: TextView? = null
    internal val telemetryRefreshHandler = android.os.Handler(android.os.Looper.getMainLooper())
    internal val telemetryRefreshRunnable: Runnable = object : Runnable {
        override fun run() {
            if (!isAppSettingsOpen || !isActivityVisible || isFinishing || isDestroyed) return
            liveStreamTelemetryView?.text =
                StreamWindowRegistry.activeStreamsTelemetrySummary() ?: AppI18n.s(this@LauncherActivity).activeStreamNoneMsg
            telemetryRefreshHandler.postDelayed(this, 1000L)
        }
    }
    internal var savedAppSettingsCatId: String = "display"
    internal var savedAppSettingsSubPageId: String? = null
    internal var openStageMonitorId: String? = null
    internal var isOnboardingShown = false
    internal var isInitialSetupOpen = false
    internal var savedInitialSetupPage = 0
    internal var pendingImePickerOnResume = false
    internal val quietSyncInFlight = java.util.concurrent.atomic.AtomicBoolean(false)
    internal val onlineScanInFlight = java.util.concurrent.atomic.AtomicBoolean(false)
    internal val pendingOnlineRescan = java.util.concurrent.atomic.AtomicBoolean(false)
    internal val tailscaleMissGraceByHostId = HashMap<String, Int>()
    internal var lastSourcesSyncMs = 0L
    internal val restoringHostKeys = HashSet<String>()
    internal val autoKbAttemptedTransportIsUsb = HashMap<String, Boolean>()
    internal val autoKbRestoringKeys = HashSet<String>()
    internal var isCurrentHostConnected = false
    internal var connectHostGeneration: Long = 0L
    internal var connectingHostKey: String = ""
    internal var needsAppsIsolationCheckOnResume: Boolean = false
    internal var appsIsolationRecheckInFlightHostKey: String = ""
    internal var lastAppsIsolationAttemptMs: Long = 0L
    internal var isInitialHostSearching = true
    internal val tabOrderKeys = ArrayList<String>()
    internal val activatedSessionHostKeys = LinkedHashSet<String>()
    internal var isManuallyDisconnectedStandby = false
    internal var shellAutoOpenJob: Job? = null
    internal var shellAutoOpenHostKey: String = ""
    internal var shellAutoOpenDeadlineMs: Long = 0L
    internal var shellAutoOpenAllowWithMonitor: Boolean = false
    internal var shellAutoOpenTargetAppId: String = ""
    internal var flyoutRemoteCloseJob: Job? = null
    internal var lastRenderedFlyoutOpenHostKey: String = ""
    internal var lastRenderedFlyoutOpenState: Boolean = false
    internal var shellBaselineMinById: Map<String, Boolean> = emptyMap()
    internal var shellBaselineFgId: String = ""
    internal var shellAutoOpenedWinId: String = ""
    internal val shellAutoOpenedTriedIds = HashSet<String>()
    internal val pendingPostUnlockSetupHosts = HashSet<String>()
    internal var postUnlockSetupInFlightHostKey: String = ""
    internal val knownAppWindowStatesByHost = HashMap<String, Map<String, Boolean>>()
    internal val knownForegroundWindowIdByHost = HashMap<String, String>()
    internal val pendingTransientNewWindowFirstSeenByHost = HashMap<String, MutableMap<String, Long>>()
    internal val pendingTransientAutoPopJobsByHost = HashMap<String, Job>()
    internal val bgWindowSyncInFlightHosts = java.util.concurrent.ConcurrentHashMap.newKeySet<String>()
    internal var suppressAppsAutoPopDepth: Int = 0

    internal val registryListener: () -> Unit = {
        refreshToggleStates()
        updateHostTabsUi()
        refreshControlCenterUi()
        syncLauncherDefaultFocus()
    }
    internal val loadedHostVolumes = HashSet<String>()
    internal val loadedHostMicGains = HashSet<String>()
    internal val audioListener: () -> Unit = {
        updateAudioControlUi()
        updateHostTabsUi()
        refreshControlCenterUi()
    }
    internal val pcKbListener: () -> Unit = {
        updatePcKbControlUi()
        updateHostTabsUi()
        refreshControlCenterUi()
        syncLauncherDefaultFocus()
    }
    internal val xrViewListener: () -> Unit = {
        updateXrViewControlUi()
        updateHostTabsUi()
    }
    internal var lastHostTailscaleStatus: Desk2XRProtocol.HostTailscaleStatus? = null
    internal var lastEmbeddedTsMode: EmbeddedTailscaleManager.Mode = EmbeddedTailscaleManager.Mode.OFF
    internal var lastEmbeddedOnlinePeers: Set<String> = emptySet()
    internal val embeddedTsListener: (EmbeddedTailscaleManager.Snapshot) -> Unit = { snap ->
        runOnUiThread {
            if (isFinishing || isDestroyed) return@runOnUiThread
            val becameRunning = snap.mode == EmbeddedTailscaleManager.Mode.RUNNING &&
                lastEmbeddedTsMode != EmbeddedTailscaleManager.Mode.RUNNING
            val curOnlinePeers = snap.peers.filter { it.online }.map { it.ip }.toSet()
            val gainedPeers = snap.mode == EmbeddedTailscaleManager.Mode.RUNNING &&
                (curOnlinePeers - lastEmbeddedOnlinePeers).isNotEmpty()
            lastEmbeddedTsMode = snap.mode
            lastEmbeddedOnlinePeers = if (snap.mode == EmbeddedTailscaleManager.Mode.RUNNING) {
                curOnlinePeers
            } else {
                emptySet()
            }
            if (isAppSettingsOpen) {
                rebuildAppSettingsPage(preserveNavigation = true)
            }
            if (becameRunning || gainedPeers) {
                if (isCurrentHostConnected || isControlCenterMode || isManuallyDisconnectedStandby) {
                    refreshOnlineHostsQuietly(
                        includeSubnetSweep = false,
                        unicastSavedOnly = isCurrentHostConnected
                    )
                } else {
                    autoDiscoverAndLoad()
                }
            }
        }
    }
    internal val xrViewNotifPermLauncher = registerForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.RequestPermission()
    ) { _ ->
        proceedStartXrViewForCurrentHost()
    }
    internal val hostNotifRelayPermLauncher = registerForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.RequestPermission()
    ) { granted ->
        if (granted) {
            HostNotificationRelay.setEnabled(this, true)
        }
        rebuildAppSettingsPage(preserveNavigation = true)
    }
    internal val xrViewMediaProjLauncher = registerForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.StartActivityForResult()
    ) { result ->
        XrViewShareController.onMediaProjectionResult(this, result.resultCode, result.data)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (crashCodecGuardInstalled.compareAndSet(false, true)) {
            val prevHandler = Thread.getDefaultUncaughtExceptionHandler()
            Thread.setDefaultUncaughtExceptionHandler { thread, throwable ->
                runCatching { FullSpaceVrSurfaceController.emergencyReleaseCodec() }
                runCatching { StreamWindowRegistry.emergencyReleaseAllCodecs() }
                prevHandler?.uncaughtException(thread, throwable)
            }
        }
        val pm = getSystemService(android.os.PowerManager::class.java)
        if (pm != null && thermalStatusListener == null) {
            val listener = android.os.PowerManager.OnThermalStatusChangedListener { status ->
                if (status >= android.os.PowerManager.THERMAL_STATUS_EMERGENCY) {
                    Log.w("Desk2XR", "Thermal EMERGENCY ($status); releasing all video codecs cleanly before OS kill")
                    runOnUiThread {
                        performGracefulShutdownForInstallOrThermal("thermal_emergency_$status", finishActivity = false)
                        if (!isFinishing && !isDestroyed) {
                            Toast.makeText(
                                this@LauncherActivity,
                                "Thermal emergency ($status): stopped video streams to cool down",
                                Toast.LENGTH_LONG,
                            ).show()
                        }
                    }
                } else if (status == android.os.PowerManager.THERMAL_STATUS_CRITICAL) {
                    Log.w("Desk2XR", "Thermal CRITICAL ($status)")
                }
            }
            thermalStatusListener = listener
            runCatching { pm.addThermalStatusListener(mainExecutor, listener) }
        }
        window.addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        prefs = getSharedPreferences("desk2xr_prefs", MODE_PRIVATE)
        if (!prefs.getBoolean("speaker_default_on_v2_migrated", false)) {
            val ed = prefs.edit()
            ed.remove("speaker_on")
            for (k in prefs.all.keys) {
                if (k.startsWith("speaker_on_")) {
                    val hKey = k.removePrefix("speaker_on_")
                    if (prefs.getInt("audio_volume_pct_$hKey", -1) != 0) {
                        ed.remove(k)
                    }
                }
            }
            ed.putBoolean("speaker_default_on_v2_migrated", true).apply()
        }
        AppI18n.init(this)
        ClipboardSyncCoordinator.init(this)
        PcKeyboardBridge.init(this)
        PcKeyboardBridge.ensureRestoredIfInactive(this)
        XrViewShareController.cleanupStaleLeaseFile(this)
        val initVolPct = if (prefs.contains("audio_volume_pct")) {
            prefs.getInt("audio_volume_pct", 100)
        } else if (prefs.contains("audio_boost_db")) {
            val migrated = when (prefs.getInt("audio_boost_db", 6)) {
                12 -> 200
                0 -> 100
                else -> 135
            }
            prefs.edit().putInt("audio_volume_pct", migrated).apply()
            migrated
        } else {
            100
        }
        AudioBridge.initAppContext(applicationContext)
        AudioBridge.setVolumePercent(initVolPct)
        AudioBridge.setMasterVolumePercent(prefs.getInt("audio_master_volume_pct", 100).coerceIn(0, 200), notify = false)
        AudioBridge.setMasterSpeakerOn(prefs.getBoolean("audio_master_speaker_on", true), notify = false)
        AudioBridge.setMasterMicGainPercent(prefs.getInt("audio_master_mic_gain_pct", 100).coerceIn(0, 200), notify = false)
        AudioBridge.setMasterMicOn(prefs.getBoolean("audio_master_mic_on", true), notify = false)
        AudioBridge.setMicGainPercent(prefs.getInt("audio_mic_gain_pct", 100).coerceIn(0, 200))
        AudioBridge.setMutePcPref(prefs.getBoolean("mute_pc_on", true))
        AudioBridge.setAutoNormalizePref(prefs.getBoolean("audio_auto_normalize_on", true))
        AudioBridge.setPerAppSpatialAudioPref(prefs.getBoolean("audio_per_app_spatial_on", true))
        AudioBridge.setPerAppOnlyOpenWindowsPref(prefs.getBoolean("audio_per_app_only_open_windows", false))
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
            syncLauncherDefaultFocus()
        }
        if (!prefs.getBoolean("initial_setup_v1_completed", false)) {
            openInitialSetupWizard(0)
        }
        StreamWindowRegistry.addListener(registryListener)
        StreamWindowRegistry.onSourceInvalidated = { invalidatedKey ->
            updateHostTabsUi()
            if (invalidatedKey.isEmpty() || invalidatedKey == currentHostKey()) {
                syncSourcesQuietly()
                scope.launch {
                    delay(650L)
                    if (invalidatedKey.isEmpty() || invalidatedKey == currentHostKey()) {
                        syncSourcesQuietly()
                    }
                }
            }
        }
        StreamWindowRegistry.onHostStreamFocused = { focusedHostKey ->
            handleFocusedStreamHostSwitch(focusedHostKey)
        }
        StreamWindowRegistry.onSecureDesktopWindowClosed = { closedHostKey ->
            maybeRunDeferredPostUnlockSetup(closedHostKey)
        }
        StreamWindowRegistry.onHostSecureDesktopStateChanged = { changedHostKey, active ->
            if (active) {
                FullSpaceSessionController.releaseVrFocusForSecureDesktop(changedHostKey)
            }
            if (changedHostKey.isNotEmpty() && changedHostKey == currentHostKey()) {
                lastSources?.let { cur ->
                    if (cur.secureDesktopActive != active) {
                        val updated = cur.copy(secureDesktopActive = active)
                        lastSources = updated
                        val liveIp = currentHost?.ip?.takeIf { it.isNotEmpty() } ?: lastConnectedIp
                        if (liveIp.isNotEmpty()) {
                            renderSources(liveIp, updated, isFreshSnapshot = false)
                        }
                    }
                }
            }
            runOnUiThread { refreshControlCenterUi() }
        }
        StreamWindowRegistry.onRemoteWindowsEpochChanged = { changedHostKey, _ ->
            if (changedHostKey.isNotEmpty() && changedHostKey == currentHostKey() &&
                isCurrentHostConnected && !isBusyTopology
            ) {
                syncSourcesQuietly()
            } else if (changedHostKey.isNotEmpty() && !isBusyTopology &&
                (resolveStageModeForHost(changedHostKey) == "apps" ||
                    StreamWindowRegistry.openAppWindowCountForHost(changedHostKey) > 0)
            ) {
                syncBackgroundHostWindowsForAutoPop(changedHostKey)
            }
        }
        StreamWindowRegistry.onShellUserLaunchInteraction = { interactedHostKey ->
            val flyoutOpenNow = interactedHostKey.isNotEmpty() &&
                StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(interactedHostKey, "shell", "flyout"))
            armShellAppAutoOpenWatch(
                hostKey = interactedHostKey,
                forceOpenEvenWithMonitor = (stageMode == "apps" || flyoutOpenNow),
            )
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
        EmbeddedTailscaleManager.addListener(embeddedTsListener)
        EmbeddedTailscaleManager.init(applicationContext)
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
        if (FullSpaceSessionController.isFullSpaceActive &&
            (intent.action == Intent.ACTION_MAIN || intent.hasCategory(Intent.CATEGORY_LAUNCHER))
        ) {
            FullSpaceSessionController.showAndRecenterLauncherPanel()
        }
    }

    internal fun handlePublicLauncherIntent(inIntent: Intent?) {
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

    private fun performGracefulShutdownForInstallOrThermal(reason: String, finishActivity: Boolean) {
        runCatching { FullSpaceSessionController.releaseAllCodecsForShutdown() }
        runCatching { StreamWindowRegistry.closeAll(this) }
        runCatching { AudioBridge.stopAll() }
        runCatching { PcKeyboardBridge.stop(restoreKeyboard = true, context = this, silent = true) }
        runCatching { XrViewShareController.stop(this, silent = true) }
        Log.i("Desk2XR", "graceful_shutdown completed ($reason)")
        if (finishActivity && !isFinishing && !isDestroyed) {
            runCatching { finishAndRemoveTask() }
        }
    }

    internal fun handleTestControlIntent(ctrlIntent: Intent?) {
        if (ctrlIntent?.getBooleanExtra("graceful_shutdown", false) == true) {
            performGracefulShutdownForInstallOrThermal("test_control", finishActivity = true)
            return
        }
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
        if (ctrlIntent?.getBooleanExtra("test_palm_gesture_detector", false) == true) {
            Log.i("Desk2XR-FullSpace", FullSpacePalmGestureDetector.runSelfTest())
            Log.i("Desk2XR-FullSpace", runHandGestureI18nSelfTest())
        }
        if (ctrlIntent?.getBooleanExtra("overlap_alpha_selftest", false) == true ||
            ctrlIntent?.getStringExtra("cmd") == "overlap_alpha_selftest"
        ) {
            FullSpaceSessionController.runOverlapAlphaSelfTest()
        }
        if (ctrlIntent?.getStringExtra("cmd") == "head_turn_alpha_selftest") {
            FullSpaceSessionController.runHeadTurnMotionAlphaSelfTest()
        }
        if (ctrlIntent?.getBooleanExtra("viewer_rel_preset_selftest", false) == true ||
            ctrlIntent?.getStringExtra("cmd") == "viewer_rel_preset_selftest"
        ) {
            FullSpaceSessionController.runViewerRelPresetSelfTest()
        }
        if (ctrlIntent?.getStringExtra("cmd") == "coord_geometry_selftest") {
            Log.i("Desk2XR-FullSpace", FullSpaceGeometry.runCoordinateSelfTest())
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
                    FullSpaceSessionController.captureHostSpatialLayoutPreset(
                        hostKey = hKey,
                        isAutosave = true,
                        centerOnGroup = true,
                    )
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
        val setStageModeArg = ctrlIntent?.getStringExtra("set_stage_mode")
        if (setStageModeArg == "monitors" || setStageModeArg == "apps") {
            setStageMode(setStageModeArg)
        }
        val openWinIdx = ctrlIntent?.getIntExtra("open_app_window_index", -1) ?: -1
        if (openWinIdx >= 0) {
            val openWinAction = {
                val h = currentHost
                val ip = h?.ip?.takeIf { it.isNotEmpty() } ?: lastConnectedIp
                val w = lastSources?.windows?.getOrNull(openWinIdx)
                if (ip.isNotEmpty() && w != null) {
                    val (winW, winH) = normalizeAppWindowSrcDims(w.width, w.height)
                    openStreamWindow(
                        ip,
                        "window",
                        w.id,
                        w.title,
                        winW,
                        winH,
                        isResizable = w.resizable,
                    )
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
        syncEmbeddedTaskbarDockState()
        if (::controlCenterView.isInitialized && isControlCenterMode) {
            controlCenterView.setActive(true)
        }
    }

    override fun onResume() {
        super.onResume()
        isActivityVisible = true
        if (::controlCenterView.isInitialized && isControlCenterMode) {
            controlCenterView.setActive(true)
        }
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
        val wantResumeAppsCheck = needsAppsIsolationCheckOnResume
        needsAppsIsolationCheckOnResume = false
        if (currentHost != null && !isManuallyDisconnectedStandby && connectingHostKey.isEmpty() &&
            (wantResumeAppsCheck || System.currentTimeMillis() - lastSourcesSyncMs > 2500L)
        ) {
            syncSourcesQuietly(ensureAppsIsolation = wantResumeAppsCheck)
        }
        refreshOnlineHostsQuietly(includeSubnetSweep = false)
        startPcvrAutoDetectLoop()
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
        PcKeyboardBridge.setLauncherDefaultFocus(PcKeyboardBridge.LauncherDefaultFocus())
        super.onPause()
    }

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        if (ev.actionMasked == MotionEvent.ACTION_DOWN && FullSpaceVrSurfaceController.isActive()) {
            val onVrStrip = isControlCenterMode &&
                ::controlCenterView.isInitialized &&
                controlCenterView.isTouchInsideVrStrip(ev.rawX, ev.rawY)
            if (!onVrStrip) {
                FullSpaceSessionController.notifyLauncherExplicitInteraction()
            }
        }
        val handled = super.dispatchTouchEvent(ev)
        if (ev.actionMasked == MotionEvent.ACTION_DOWN) {
            val inDock = ::embeddedTaskbarDock.isInitialized &&
                embeddedTaskbarDock.visibility == View.VISIBLE &&
                embeddedTaskbarDock.isTouchInsideView(ev.rawX, ev.rawY)
            val isFlyoutProxyIme = (proxySoftKbTarget?.isEphemeralFlyoutStream == true && currentFocus === proxySoftKbEditText)
            if (!inDock && !isFlyoutProxyIme) {
                StreamWindowRegistry.dismissOpenShellFlyoutsOnUserInteraction(this, respectTaskbarTriggerGrace = false)
            }
            val f = currentFocus
            if (f is EditText && f !== proxySoftKbEditText) {
                StreamWindowRegistry.notifyNonStreamWindowFocused()
            } else if (StreamWindowRegistry.isEmbeddedShellKeyboardActive && !inDock) {
                StreamWindowRegistry.notifyNonStreamWindowFocused()
            }
            syncLauncherDefaultFocus()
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
            inputType = InputType.TYPE_CLASS_TEXT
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
            setOnEditorActionListener { _, actionId, event ->
                val isSubmitAction = actionId == android.view.inputmethod.EditorInfo.IME_ACTION_DONE ||
                    actionId == android.view.inputmethod.EditorInfo.IME_ACTION_GO ||
                    actionId == android.view.inputmethod.EditorInfo.IME_ACTION_SEND ||
                    actionId == android.view.inputmethod.EditorInfo.IME_ACTION_NEXT ||
                    actionId == android.view.inputmethod.EditorInfo.IME_ACTION_UNSPECIFIED
                if (!isSubmitAction) return@setOnEditorActionListener false
                val cur = proxySoftKbTarget
                if (cur != null && cur.isAlive && (event == null || event.action == KeyEvent.ACTION_DOWN)) {
                    cur.handleProxySoftKeyboardEnter()
                }
                true
            }
            addTextChangedListener(object : android.text.TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
                override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {}
                override fun afterTextChanged(s: android.text.Editable?) {
                    if (isResettingProxyIme || s == null) return
                    val cur = proxySoftKbTarget
                    processSentinelImeEditable(
                        s = s,
                        editText = this@apply,
                        setResetting = { isResettingProxyIme = it },
                        onBackspace = {
                            if (cur != null && cur.isAlive) {
                                cur.handleProxySoftKeyboardBackspace()
                            }
                        },
                        onCommitText = { committed ->
                            if (cur != null && cur.isAlive) {
                                cur.handleProxySoftKeyboardText(committed)
                            }
                        },
                    )
                }
            })
        }.also {
            proxySoftKbEditText = it
            outer.addView(it)
        }
        applySoftKeyboardInputType(
            editText = edit,
            isSecureContext = target.isSecureSoftKeyboardContext(),
            setResetting = { isResettingProxyIme = it },
        )
        isResettingProxyIme = true
        edit.setText(" ")
        edit.setSelection(1)
        isResettingProxyIme = false
        edit.requestFocus()
        edit.postDelayed({
            val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
            if (!PcKeyboardBridge.ensureNativeVisualImeSelected(this@LauncherActivity)) {
                imm?.showInputMethodPicker()
                return@postDelayed
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                edit.windowInsetsController?.show(android.view.WindowInsets.Type.ime())
            }
            imm?.showSoftInput(edit, InputMethodManager.SHOW_IMPLICIT)
        }, 120L)
    }

    private fun computeLauncherDefaultFocus(): PcKeyboardBridge.LauncherDefaultFocus {
        val eligible = hasWindowFocus() &&
            isActivityVisible &&
            !isOnboardingShown &&
            !isInitialSetupOpen &&
            !isAppSettingsOpen &&
            !isControlCenterMode &&
            openStageMonitorId == null &&
            currentFocus !is EditText &&
            !StreamWindowRegistry.hasAnyFocusedStreamSession()
        if (!eligible || !isCurrentHostConnected) {
            return PcKeyboardBridge.LauncherDefaultFocus()
        }
        val hostKey = currentHostKey()
        if (hostKey.isEmpty()) {
            return PcKeyboardBridge.LauncherDefaultFocus()
        }
        val isLocalKbHost = PcKeyboardBridge.isRunning && PcKeyboardBridge.currentHostId == hostKey
        return if (stageMode == "monitors") {
            val priMon = StreamWindowRegistry.findPrimaryMonitorSessionForHost(hostKey)
                ?: return PcKeyboardBridge.LauncherDefaultFocus()
            if (isLocalKbHost) {
                PcKeyboardBridge.LauncherDefaultFocus(
                    hostKey = hostKey,
                    mode = PcKeyboardBridge.LauncherDefaultFocusMode.LOCAL_MONITOR
                )
            } else {
                PcKeyboardBridge.LauncherDefaultFocus(
                    hostKey = hostKey,
                    mode = PcKeyboardBridge.LauncherDefaultFocusMode.REMOTE_MONITOR,
                    targetSessionRef = java.lang.ref.WeakReference(priMon)
                )
            }
        } else {
            if (isLocalKbHost) {
                PcKeyboardBridge.LauncherDefaultFocus(
                    hostKey = hostKey,
                    mode = PcKeyboardBridge.LauncherDefaultFocusMode.LOCAL_SHELL_PARK
                )
            } else {
                val dockSess = if (::embeddedTaskbarDock.isInitialized) embeddedTaskbarDock.activeShellSession() else null
                if (dockSess != null) {
                    PcKeyboardBridge.LauncherDefaultFocus(
                        hostKey = hostKey,
                        mode = PcKeyboardBridge.LauncherDefaultFocusMode.REMOTE_SHELL_PARK,
                        targetSessionRef = java.lang.ref.WeakReference(dockSess)
                    )
                } else {
                    PcKeyboardBridge.LauncherDefaultFocus()
                }
            }
        }
    }

    internal fun syncLauncherDefaultFocus() {
        PcKeyboardBridge.setLauncherDefaultFocus(computeLauncherDefaultFocus())
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            if (FullSpaceSessionController.isFullSpaceActive) {
                val keepStreamFocus = FullSpaceSessionController.onLauncherWindowFocusRegained()
                ClipboardSyncCoordinator.checkLocalXrClipboardNow(this)
                if (keepStreamFocus ||
                    FullSpaceSessionController.shouldSuppressAutoWindowFocus(FullSpaceSessionController.LAUNCHER_TARGET_KEY_PUBLIC)
                ) {
                    syncLauncherDefaultFocus()
                    return
                }
            }
            StreamWindowRegistry.notifyNonStreamWindowFocused()
            ClipboardSyncCoordinator.checkLocalXrClipboardNow(this)
        }
        syncLauncherDefaultFocus()
    }

    override fun onStop() {
        super.onStop()
        isActivityVisible = false
        PcKeyboardBridge.setLauncherDefaultFocus(PcKeyboardBridge.LauncherDefaultFocus())
        if (::controlCenterView.isInitialized) {
            controlCenterView.setActive(false)
        }
        stopPcvrAutoDetectLoop()
        if (FullSpaceSessionController.isPcvrSessionActive()) {
            FullSpaceSessionController.stopPcvrSession()
        }
        needsAppsIsolationCheckOnResume = true
        telemetryRefreshHandler.removeCallbacks(telemetryRefreshRunnable)
        StreamWindowRegistry.setLauncherStarted(false, this)
        if (::embeddedTaskbarDock.isInitialized) {
            embeddedTaskbarDock.stopSession()
        }
    }

    private var lastHsmMinSizeClampUptimeMs: Long = 0L
    private val hsmMinSizeClampRunnable = Runnable {
        enforceHomeSpaceMinWindowSizeIfNeeded()
    }

    private fun enforceHomeSpaceMinWindowSizeIfNeeded() {
        if (isFinishing || isDestroyed || !isActivityVisible ||
            FullSpaceSessionController.isFullSpaceActive ||
            FullSpaceSessionController.isSpaceTransitionInProgress()
        ) {
            return
        }
        val rootV = outerFrameView ?: return
        val curW = rootV.width
        val curH = rootV.height
        if (curW <= 0 || curH <= 0) return
        val minW = dp(540)
        val minH = dp(460)
        if (curW >= minW && curH >= minH) return
        val now = android.os.SystemClock.uptimeMillis()
        if (now - lastHsmMinSizeClampUptimeMs < 600L) return
        lastHsmMinSizeClampUptimeMs = now
        val targetW = maxOf(curW, minW).coerceAtMost(3408)
        val targetH = maxOf(curH, minH).coerceAtMost(2396)
        try {
            val extClass = try {
                Class.forName("android.extensions.xr.XrExtensions")
            } catch (_: Throwable) {
                Class.forName("com.android.extensions.xr.XrExtensions")
            }
            val ext = extClass.getDeclaredConstructor().newInstance()
            val setMethod = extClass.methods.firstOrNull {
                it.name == "setMainWindowSize" && it.parameterTypes.size == 5
            } ?: return
            val consumerIface = setMethod.parameterTypes[4]
            val consumerProxy = java.lang.reflect.Proxy.newProxyInstance(
                consumerIface.classLoader,
                arrayOf(consumerIface)
            ) { _, method, args ->
                if (method.name == "accept") {
                    android.util.Log.i("Desk2XR", "Launcher min-size clamp setMainWindowSize($targetW x $targetH) -> ${args?.firstOrNull()}")
                }
                null
            }
            setMethod.invoke(ext, this, targetW, targetH, mainExecutor, consumerProxy)
        } catch (t: Throwable) {
            android.util.Log.w("Desk2XR", "Launcher XrExtensions.setMainWindowSize unavailable: ${t.message}")
        }
    }

    override fun onDestroy() {
        super.onDestroy()
        thermalStatusListener?.let { listener ->
            runCatching {
                getSystemService(android.os.PowerManager::class.java)?.removeThermalStatusListener(listener)
            }
        }
        thermalStatusListener = null
        runCatching { FullSpaceVrSurfaceController.emergencyReleaseCodec() }
        runCatching { StreamWindowRegistry.emergencyReleaseAllCodecs() }
        if (::controlCenterView.isInitialized) {
            controlCenterView.setActive(false)
        }
        stopPcvrAutoDetectLoop()
        telemetryRefreshHandler.removeCallbacks(hsmMinSizeClampRunnable)
        shellAutoOpenJob?.cancel()
        shellAutoOpenJob = null
        pendingTransientAutoPopJobsByHost.values.forEach { it.cancel() }
        pendingTransientAutoPopJobsByHost.clear()
        pendingTransientNewWindowFirstSeenByHost.clear()
        if (::embeddedTaskbarDock.isInitialized) {
            embeddedTaskbarDock.stopSession()
        }
        proxySoftKbTarget = null
        StreamWindowRegistry.setLauncherStarted(false, this)
        MonitorSettingsCoordinator.onActiveMonitorChanged = null
        MonitorSettingsCoordinator.onRequestOpenDisplay = null
        MonitorSettingsCoordinator.onRequestDeleteVirtual = null
        MonitorSettingsCoordinator.onStatusMessage = null
        StreamWindowRegistry.onSourceInvalidated = null
        StreamWindowRegistry.onHostStreamFocused = null
        StreamWindowRegistry.onShellUserLaunchInteraction = null
        StreamWindowRegistry.onSecureDesktopWindowClosed = null
        StreamWindowRegistry.onHostSecureDesktopStateChanged = null
        StreamWindowRegistry.onRemoteWindowsEpochChanged = null
        StreamWindowRegistry.removeListener(registryListener)
        AudioBridge.removeListener(audioListener)
        PcKeyboardBridge.removeListener(pcKbListener)
        XrViewShareController.removeListener(xrViewListener)
        EmbeddedTailscaleManager.removeListener(embeddedTsListener)
        FullSpaceSessionController.removeSpaceListener(fullSpaceListener)
        if (FullSpaceSessionController.isPcvrSessionActive()) {
            FullSpaceSessionController.stopPcvrSession()
        }
        FullSpaceSessionController.detachLauncher(this)
        XrDeveloperModeHelper.unregisterSettingsObserver(this, devModeObserver)
        devModeObserver = null
        wirelessPairWatcherCleanup?.invoke()
        wirelessPairWatcherCleanup = null
        scope.cancel()
    }

    internal fun dp(v: Int): Int = dpPx(v)

    internal fun buildUi() {
        val s = AppI18n.s(this)
        val outerFrame = FrameLayout(this).apply {
            setBackgroundColor(Color.parseColor(MonochromeTokens.BG_PAGE_OPAQUE))
        }
        outerFrameView = outerFrame
        outerFrame.addOnLayoutChangeListener { _, l, t, r, b, oldL, oldT, oldR, oldB ->
            val w = r - l
            val h = b - t
            val ow = oldR - oldL
            val oh = oldB - oldT
            if (w != ow || h != oh) {
                telemetryRefreshHandler.removeCallbacks(hsmMinSizeClampRunnable)
                if (!FullSpaceSessionController.isFullSpaceActive &&
                    ((w in 1 until dp(540)) || (h in 1 until dp(460)))
                ) {
                    telemetryRefreshHandler.postDelayed(hsmMinSizeClampRunnable, 240L)
                }
            }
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
        headerSubtitleView = subtitle
        val headerSpacer = View(this).apply {
            layoutParams = LinearLayout.LayoutParams(0, 1, 1f)
        }
        appSettingsBtn = object : View(this) {
            private var hovered = false
            private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
            private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                style = Paint.Style.STROKE
                strokeWidth = dp(1).toFloat()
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
                val cx = width * 0.5f
                val cy = height * 0.5f
                val rad = minOf(width, height) * 0.46f
                fillPaint.color = Color.parseColor(if (hovered) "#25272D" else MonochromeTokens.SURFACE_CARD_OPAQUE)
                strokePaint.color = Color.parseColor(if (hovered) "#4A4E5A" else MonochromeTokens.BORDER_SUBTLE)
                canvas.drawCircle(cx, cy, rad, fillPaint)
                canvas.drawCircle(cx, cy, rad, strokePaint)
                val iconR = (minOf(width, height) * 0.25f).coerceAtLeast(dp(6).toFloat())
                GearIconDrawer.draw(canvas, cx, cy, iconR, Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
            }
        }.apply {
            isClickable = true
            isFocusable = true
            contentDescription = s.appSettingsTitle
            layoutParams = LinearLayout.LayoutParams(dp(44), dp(44))
            setOnClickListener { openAppSettings() }
        }
        header.addView(title)
        header.addView(subtitle)
        header.addView(headerSpacer)
        header.addView(appSettingsBtn)
        root.addView(header)

        val bodyHost = FrameLayout(this).apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                0,
                1f,
            )
        }
        homeBodyContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT,
            )
        }
        bodyHost.addView(homeBodyContainer)
        root.addView(bodyHost)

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
        homeBodyContainer.addView(tabBarContainer)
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

        val deckContentFrame = FrameLayout(this).apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                0,
                1f
            )
        }
        hostWorkspaceContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
        }
        deckContentFrame.addView(hostWorkspaceContainer)
        tabContentDeck.addView(deckContentFrame)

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
        hostWorkspaceContainer.addView(statusHeaderBox)
        hostWorkspaceContainer.addView(View(this).apply {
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

        modeBtn = makeSidebarBtn(s.modeQuickNormalBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            toggleDisplayMode()
        }
        addVirtMonBtn = makeSidebarBtn(s.sidebarAddVirtBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            addVirtualMonitor()
        }
        blackoutBtn = makeSidebarBtn(s.sidebarBlackoutOffBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            togglePhysicalBlackout()
        }
        spatialAudioBtn = makeSidebarBtn(s.sidebarSpatialAudioOnBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), MonochromeTokens.BORDER_SUBTLE) {
            toggleHostSpatialAudioFromSidebar()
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

        sidebarCol.addView(modeBtn)
        modeBtnSpacer = sidebarVSpace(7)
        sidebarCol.addView(modeBtnSpacer)
        sidebarCol.addView(addVirtMonBtn)
        addVirtMonBtnSpacer = sidebarVSpace(7)
        sidebarCol.addView(addVirtMonBtnSpacer)
        sidebarCol.addView(blackoutBtn)
        blackoutBtnSpacer = sidebarVSpace(7)
        sidebarCol.addView(blackoutBtnSpacer)
        sidebarCol.addView(spatialAudioBtn)
        spatialAudioBtnSpacer = sidebarVSpace(7)
        sidebarCol.addView(spatialAudioBtnSpacer)
        sidebarCol.addView(presetsBtn)
        sidebarCol.addView(sidebarVSpace(7))
        sidebarCol.addView(xrViewBtn)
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

        // Stage Mode Switcher bar (Monitors / Apps)
        stageHeaderBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setBackgroundColor(Color.parseColor("#181A20"))
            setPadding(dp(12), dp(8), dp(12), dp(8))
            visibility = if (isOnboardingShown) View.GONE else View.VISIBLE
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }
        stageTabMonitorsBtn = makeButton(
            AppI18n.fmt(s.stageTabMonitorsFmt, 0),
            MonochromeTokens.ACCENT_LIGHT,
            Color.parseColor(MonochromeTokens.ON_ACCENT_DARK),
            cornerDp = 16,
        ) {
            setStageMode("monitors")
        }.apply {
            setPadding(dp(11), dp(5), dp(11), dp(5))
            isSingleLine = true
            minimumWidth = 0
            minWidth = 0
            minimumHeight = dp(34)
            minHeight = dp(34)
            textSize = 12.5f
        }
        stageTabAppsBtn = makeButton(
            AppI18n.fmt(s.stageTabAppsFmt, 0),
            MonochromeTokens.SURFACE_CONTAINER_HIGH,
            Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
            cornerDp = 16,
            strokeHex = MonochromeTokens.BORDER_SUBTLE,
        ) {
            setStageMode("apps")
        }.apply {
            setPadding(dp(11), dp(5), dp(11), dp(5))
            isSingleLine = true
            minimumWidth = 0
            minWidth = 0
            minimumHeight = dp(34)
            minHeight = dp(34)
            textSize = 12.5f
        }
        appGridHoverInfoView = TextView(this).apply {
            text = s.appGridHint
            textSize = 12.5f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            maxLines = 1
            ellipsize = android.text.TextUtils.TruncateAt.END
            gravity = Gravity.START or Gravity.CENTER_VERTICAL
            setPadding(dp(12), 0, dp(8), 0)
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        stageHeaderFlexSpacer = View(this).apply {
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(0, 1, 1f)
        }
        appGridRefreshBtn = makeButton(
            "↻",
            MonochromeTokens.SURFACE_CONTAINER_HIGH,
            Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
            cornerDp = 16,
            strokeHex = MonochromeTokens.BORDER_SUBTLE,
        ) {
            refreshAppWindowsNow()
        }.apply {
            contentDescription = s.appGridRefreshDesc
            setPadding(dp(10), dp(4), dp(10), dp(4))
            minimumWidth = dp(34)
            minWidth = dp(34)
            minimumHeight = dp(34)
            minHeight = dp(34)
            textSize = 17f
            visibility = View.GONE
        }
        stageHeaderBar.addView(stageTabMonitorsBtn)
        stageHeaderBar.addView(spacer(6))
        stageHeaderBar.addView(stageTabAppsBtn)
        stageHeaderBar.addView(appGridHoverInfoView)
        stageHeaderBar.addView(stageHeaderFlexSpacer)
        stageHeaderBar.addView(appGridRefreshBtn)
        stageHeaderBar.addOnLayoutChangeListener { _, l, _, r, _, oldL, _, oldR, _ ->
            if ((r - l) != (oldR - oldL)) {
                syncStageHeaderResponsiveUi()
            }
        }
        rightStageCol.addView(stageHeaderBar)
        rightStageCol.addView(View(this).apply {
            setBackgroundColor(Color.parseColor("#282C35"))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                dp(1)
            )
        })

        // Main Centerpiece: 2D Spatial Display Topology Canvas + App Window Icon Grid + Onboarding Card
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

        appIconGrid = AppWindowIconGridView(this).apply {
            visibility = View.GONE
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
            onWindowTap = { w ->
                val ip = currentHost?.ip ?: lastConnectedIp
                if (ip.isNotEmpty()) {
                    val (winW, winH) = normalizeAppWindowSrcDims(w.width, w.height)
                    toggleStreamWindow(
                        ip,
                        "window",
                        w.id,
                        w.title,
                        winW,
                        winH,
                        isResizable = w.resizable,
                    )
                }
            }
            onCloseWindow = { w ->
                closeAppWindowFromGrid(w)
            }
            onPinnedTaskbarAppTap = { item ->
                triggerPinnedTaskbarAppFromGrid(item, "left")
            }
            onContextMenuAction = { req ->
                handleAppGridContextMenuAction(req)
            }
            onToggleAppSpatialAudio = { entry ->
                toggleAppSpatialAudioFromGrid(entry)
            }
            onHoverWindowChanged = { _ ->
                appGridHoverInfoView.text = AppI18n.s(this@LauncherActivity).appGridHint
            }
            onSecureDesktopTap = {
                toggleSecureDesktopWindowFromAppsTab()
            }
            onVrSpaceTap = {
                toggleVrSpaceFromAppsTab()
            }
        }
        displayStageFrame.addView(appIconGrid)

        embeddedTaskbarDock = EmbeddedTaskbarDockView(this).apply {
            visibility = View.GONE
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                dp(EmbeddedTaskbarDockView.DOCK_BAR_HEIGHT_DP),
                Gravity.BOTTOM
            )
            onRequestPopOut = {
                val tb = lastSources?.shellTaskbar
                val ip = currentHost?.ip ?: lastConnectedIp
                if (tb != null && tb.available && ip.isNotEmpty()) {
                    openStreamWindow(
                        ip = ip,
                        type = "shell",
                        id = "taskbar",
                        label = AppI18n.s(this@LauncherActivity).shellTaskbarTitle,
                        srcW = tb.width,
                        srcH = tb.height,
                        isResizable = true,
                    )
                    refreshToggleStates()
                    syncEmbeddedTaskbarDockState()
                }
            }
            onRequestDockBack = {
                val hKey = currentHostKey()
                if (hKey.isNotEmpty()) {
                    StreamWindowRegistry.close(this@LauncherActivity, StreamWindowRegistry.buildUri(hKey, "shell", "taskbar"))
                    refreshToggleStates()
                    syncEmbeddedTaskbarDockState()
                }
            }
            onFlyoutOpenStateChanged = { open, fw, fh ->
                lastSources?.let { cur ->
                    val curTb = cur.shellTaskbar
                    if (curTb != null && curTb.flyoutOpen != open) {
                        lastSources = cur.copy(shellTaskbar = curTb.copy(flyoutOpen = open))
                    }
                }
                lastRenderedFlyoutOpenState = open
                openOrSyncShellFlyoutWindow(open, fw, fh)
            }
            onSecureDesktopStateChanged = { secureActive ->
                lastSources?.let { cur ->
                    if (cur.secureDesktopActive != secureActive) {
                        lastSources = cur.copy(secureDesktopActive = secureActive)
                    }
                }
                notifyLauncherHostSecureDesktopState(secureActive, lastSources?.monitors.orEmpty(), fromLivePush = true)
            }
        }
        displayStageFrame.addView(embeddedTaskbarDock)

        stageLoadingOverlay = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            visibility = View.GONE
            isClickable = true
            isFocusable = false
            setBackgroundColor(Color.parseColor("#14161A"))
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
            addView(android.widget.ProgressBar(this@LauncherActivity).apply {
                isIndeterminate = true
                indeterminateTintList = android.content.res.ColorStateList.valueOf(
                    Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
                )
                layoutParams = LinearLayout.LayoutParams(dp(28), dp(28))
            })
            stageLoadingText = TextView(this@LauncherActivity).apply {
                textSize = 13.5f
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                gravity = Gravity.CENTER
                setPadding(dp(20), dp(12), dp(20), 0)
            }
            addView(stageLoadingText)
        }
        displayStageFrame.addView(stageLoadingOverlay)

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
        workspaceRow.addView(rightStageCol)
        hostWorkspaceContainer.addView(workspaceRow)
        homeBodyContainer.addView(tabContentDeck)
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

        controlCenterView = LauncherControlCenterView(this, quickAdjustHud).apply {
            visibility = if (isControlCenterMode) View.VISIBLE else View.GONE
        }
        deckContentFrame.addView(controlCenterView)
        hostWorkspaceContainer.visibility = if (isControlCenterMode) View.GONE else View.VISIBLE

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

    internal fun applyHostVolumePercent(pct: Int, persist: Boolean, autoToggleAudio: Boolean = true) {
        val clamped = pct.coerceIn(0, 200)
        val hKey = currentHostKey()
        if (hKey.isNotEmpty()) loadedHostVolumes.add(hKey)
        AudioBridge.setVolumePercent(clamped, hKey)
        refreshControlCenterUi()
        if (persist) {
            prefs.edit().apply {
                if (hKey.isNotEmpty()) putInt("audio_volume_pct_$hKey", clamped)
                putInt("audio_volume_pct", clamped)
                apply()
            }
        }
        if (autoToggleAudio) {
            if (clamped == 0 && persist && AudioBridge.isSpeakerOn(hKey)) {
                applyAudioToggle(spk = false, mic = AudioBridge.isMicOn(hKey), mutePc = AudioBridge.mutePcOn)
            } else if (clamped > 0 && !AudioBridge.isSpeakerOn(hKey)) {
                applyAudioToggle(spk = true, mic = AudioBridge.isMicOn(hKey), mutePc = AudioBridge.mutePcOn)
            }
        }
    }

    internal fun applyHostMicGainPercent(pct: Int, persist: Boolean, autoToggleAudio: Boolean = true) {
        val clamped = pct.coerceIn(0, 200)
        val hKey = currentHostKey()
        if (autoToggleAudio && clamped > 0 && !AudioBridge.isMicOn(hKey)) {
            if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
                if (persist) {
                    requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), 1001)
                }
                return
            }
        }
        if (hKey.isNotEmpty()) loadedHostMicGains.add(hKey)
        AudioBridge.setMicGainPercent(clamped, hKey)
        refreshControlCenterUi()
        if (persist) {
            prefs.edit().apply {
                if (hKey.isNotEmpty()) putInt("audio_mic_gain_pct_$hKey", clamped)
                putInt("audio_mic_gain_pct", clamped)
                apply()
            }
        }
        if (autoToggleAudio) {
            if (clamped == 0 && persist && AudioBridge.isMicOn(hKey)) {
                applyAudioToggle(spk = AudioBridge.isSpeakerOn(hKey), mic = false, mutePc = AudioBridge.mutePcOn)
            } else if (clamped > 0 && !AudioBridge.isMicOn(hKey)) {
                applyAudioToggle(spk = AudioBridge.isSpeakerOn(hKey), mic = true, mutePc = AudioBridge.mutePcOn)
            }
        }
    }

    internal fun stylePillButton(
        btn: Button,
        bgHex: String,
        fgColor: Int,
        cornerDp: Int = 10,
        strokeHex: String? = null
    ) = applyPillButtonStyle(btn, bgHex, fgColor, cornerDp, strokeHex)

    internal fun makeButton(
        label: String,
        bgHex: String,
        fgColor: Int = Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
        cornerDp: Int = 10,
        strokeHex: String? = null,
        onClick: () -> Unit
    ): Button = buildPillButton(label, bgHex, fgColor, cornerDp, strokeHex, onClick)

    internal fun spacer(widthDp: Int): View = buildHorizontalSpacer(widthDp)

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_META_LEFT || event.keyCode == KeyEvent.KEYCODE_META_RIGHT) {
            if (event.action == KeyEvent.ACTION_DOWN) {
                if (event.repeatCount == 0) {
                    launcherSoloMetaDown = !event.isCtrlPressed && !event.isAltPressed && !event.isShiftPressed
                    StreamWindowRegistry.markShellFlyoutTriggerInteraction()
                }
                return true
            } else if (event.action == KeyEvent.ACTION_UP) {
                val shouldToggleStart = launcherSoloMetaDown
                launcherSoloMetaDown = false
                if (shouldToggleStart && isCurrentHostConnected) {
                    val h = currentHost
                    val ip = h?.ip?.takeIf { it.isNotEmpty() } ?: lastConnectedIp
                    val port = h?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
                    val tok = currentToken().orEmpty()
                    if (ip.isNotEmpty() && tok.isNotEmpty()) {
                        StreamWindowRegistry.markShellFlyoutTriggerInteraction()
                        scope.launch(Dispatchers.IO) {
                            Desk2XRProtocol.triggerShellTaskbarAction(
                                ip = ip,
                                port = port,
                                token = tok,
                                kind = "start",
                                appId = "start",
                                cx = 0,
                                cy = 0,
                                button = "left",
                            )
                        }
                    }
                }
                return true
            }
        } else if (event.action == KeyEvent.ACTION_DOWN && launcherSoloMetaDown) {
            launcherSoloMetaDown = false
        }
        if (GamepadRouter.handleKeyEvent(this, event)) {
            return true
        }
        if (FullSpaceVrSurfaceController.isVrFocused() || FullSpaceSessionController.isVrTextModeOverlayOpen()) {
            val vrVk = FullSpaceVrSurfaceController.androidKeyCodeToWinVk(event.keyCode)
            if (vrVk != 0 && (event.action == KeyEvent.ACTION_DOWN || event.action == KeyEvent.ACTION_UP)) {
                val shiftHeld = event.isShiftPressed
                if (vrVk == 0x71 && !shiftHeld) {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
                        FullSpaceSessionController.toggleVrTextModeFromInput()
                    }
                    return true
                }
                if (FullSpaceVrSurfaceController.isVrFocused()) {
                    if ((event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) || event.action == KeyEvent.ACTION_UP) {
                        FullSpaceVrSurfaceController.sendVrKeyEvent(vrVk, event.action == KeyEvent.ACTION_DOWN)
                    }
                    return true
                }
            }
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
            if (isControlCenterMode) {
                if (event.action == KeyEvent.ACTION_UP && currentHost != null && isCurrentHostConnected) {
                    setControlCenterMode(false)
                }
                return true
            }
        }
        if (currentFocus !is android.widget.EditText) {
            if (StreamWindowRegistry.routeExternalHardwareKeyEvent(event)) {
                return true
            }
            val ldf = computeLauncherDefaultFocus()
            if (ldf.mode == PcKeyboardBridge.LauncherDefaultFocusMode.REMOTE_MONITOR ||
                ldf.mode == PcKeyboardBridge.LauncherDefaultFocusMode.REMOTE_SHELL_PARK
            ) {
                val target = ldf.targetSession()
                if (target != null && target.dispatchExternalHardwareKey(event)) {
                    return true
                }
            }
        }
        return super.dispatchKeyEvent(event)
    }

    override fun dispatchGenericMotionEvent(ev: MotionEvent): Boolean {
        if (FullSpaceVrSurfaceController.isActive() &&
            (ev.actionMasked == MotionEvent.ACTION_HOVER_ENTER || ev.actionMasked == MotionEvent.ACTION_HOVER_MOVE)
        ) {
            FullSpaceSessionController.notifyLauncherPanelHovered()
        }
        if (GamepadRouter.handleGenericMotionEvent(this, ev)) {
            return true
        }
        return super.dispatchGenericMotionEvent(ev)
    }













































    internal fun showHostPickerDialog() {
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
            isHostConnected = { key, ip -> isHostSessionConnected(key, ip) },
            onUpdateHostTabsUi = { updateHostTabsUi() },
            onConnectToHost = { connectToHost(it) },
            onRetrySavedHost = { retrySavedHostFromPicker(it) },
            onLaunchQrScanner = { launchQrScanner() },
            onPromptManualIp = { promptManualIpDialog() },
        ).show()
    }

    internal fun promptManualIpDialog() {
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

    internal fun promptForPin(host: DiscoveredHost) {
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
        } else if (requestCode == FullSpaceSessionController.REQ_HAND_TRACKING_GESTURE) {
            val granted = grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED
            FullSpaceSessionController.onHandTrackingPermissionResult(granted)
            if (isAppSettingsOpen) {
                rebuildAppSettingsPage(preserveNavigation = true)
            }
        } else if (requestCode == FullSpaceSessionController.REQ_PALM_GESTURE_PERMS) {
            FullSpaceSessionController.onPalmGesturePermissionsResult(this)
            if (isAppSettingsOpen) {
                rebuildAppSettingsPage(preserveNavigation = true)
            }
        }
    }

    internal fun openInitialSetupWizard(startPage: Int = 0) {
        if (!::initialSetupOverlay.isInitialized) return
        savedInitialSetupPage = startPage
        isInitialSetupOpen = true
        initialSetupOverlay.showWizard(startPage)
        syncLauncherDefaultFocus()
    }

    internal fun completeInitialSetupWizard(launchQr: Boolean) {
        isInitialSetupOpen = false
        prefs.edit()
            .putBoolean("initial_setup_v1_completed", true)
            .putBoolean("xr_screenshot_perm_prompted", true)
            .apply()
        if (::initialSetupOverlay.isInitialized) {
            initialSetupOverlay.visibility = View.GONE
        }
        updatePcKbControlUi()
        syncLauncherDefaultFocus()
        if (launchQr) {
            launchQrScanner()
        }
    }

    internal fun maybePromptScreenshotSyncPermission() {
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

    internal fun setStageLoading(loading: Boolean, message: String? = null) {
        isStageLoading = loading
        if (::stageLoadingText.isInitialized && message != null) {
            stageLoadingText.text = message
        }
        if (::stageLoadingOverlay.isInitialized) {
            stageLoadingOverlay.visibility = if (loading && !isOnboardingShown) View.VISIBLE else View.GONE
        }
    }

    internal fun showOnboardingCard(show: Boolean) {
        isOnboardingShown = show
        if (show) {
            setStageLoading(false)
        }
        if (::onboardingCard.isInitialized) {
            onboardingCard.visibility = if (show) View.VISIBLE else View.GONE
        }
        if (::stageHeaderBar.isInitialized) {
            stageHeaderBar.visibility = if (show) View.GONE else View.VISIBLE
        }
        updateStageModeUi()
    }











    internal fun retrySavedHostFromPicker(sh: SavedHost) {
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

    internal fun launchQrScanner() {
        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.CAMERA), 1002)
            return
        }
        QrScannerDialog(this, onManualIpRequested = { promptManualIpDialog() }) { payload ->
            pairWithQrPayload(payload)
        }.show()
    }

    internal fun pairWithQrPayload(payload: QrPairPayload) {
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

    internal fun applySavedProfileForCurrentHost() {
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

    internal fun updateAudioControlUi() {
        val curKey = currentHostKey()
        currentHostVolumePercent(curKey)
        currentHostMicGainPercent(curKey)
        refreshControlCenterUi()
    }

    internal fun onSpkButtonClicked() {
        val curKey = currentHostKey()
        val nextSpk = !AudioBridge.isSpeakerOn(curKey)
        if (nextSpk && currentHostVolumePercent(curKey) == 0) {
            applyHostVolumePercent(100, persist = true, autoToggleAudio = false)
        }
        applyAudioToggle(nextSpk, AudioBridge.isMicOn(curKey), AudioBridge.mutePcOn)
    }

    internal fun onMicButtonClicked() {
        val curKey = currentHostKey()
        val micOnHere = AudioBridge.isMicOn(curKey)
        if (!micOnHere && checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), 1001)
            return
        }
        if (!micOnHere && currentHostMicGainPercent(curKey) == 0) {
            applyHostMicGainPercent(100, persist = true, autoToggleAudio = false)
        }
        applyAudioToggle(AudioBridge.isSpeakerOn(curKey), !micOnHere, AudioBridge.mutePcOn)
    }

    internal fun updatePcKbControlUi() {
        refreshControlCenterUi()
    }

    internal fun startPcKbCapture(clipOnly: Boolean, adbPort: Int = 0) {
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

    internal fun onPcKbButtonClicked() {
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

    internal fun updateXrViewControlUi() {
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

    internal fun buildXrViewSettingsCategory(s: AppStrings): SettingsTwoPaneView.CategorySpec {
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

    internal fun buildXrViewProjectionIntent(
        mpm: android.media.projection.MediaProjectionManager,
    ): Intent = mpm.createScreenCaptureIntent()

    internal fun startXrViewForCurrentHost() {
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

    internal fun proceedStartXrViewForCurrentHost() {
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

    internal fun onXrViewButtonClicked() {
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

    internal fun maybeAutoRestorePcKbForHost(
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
                if (isUsb &&
                    !FullSpaceSessionController.isAnyImeAnchorOpen() &&
                    !StreamWindowRegistry.isAnySoftKbPinnedOpen()
                ) {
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
                    if (!PcKeyboardBridge.isImeSelected(this@LauncherActivity) &&
                        !FullSpaceSessionController.isAnyImeAnchorOpen() &&
                        !StreamWindowRegistry.isAnySoftKbPinnedOpen()
                    ) {
                        PcKeyboardBridge.trySelectImeSilently(this@LauncherActivity)
                    }
                }
            } finally {
                autoKbRestoringKeys.remove(hKey)
            }
        }
    }

    internal fun activatePcKbForCurrentHost() {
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

    internal fun showWirelessAdbPairingDialog(hostIp: String, hostPort: Int, token: String) {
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

    internal fun markVrPromptDismissedForHost(hostKey: String) {
        if (hostKey.isEmpty()) return
        synchronized(dismissedVrPromptHostKeys) {
            dismissedVrPromptHostKeys.add(hostKey)
        }
    }

    internal fun refreshVrTileInAppGrid() {
        if (isFinishing || isDestroyed) return
        val src = lastSources ?: return
        val ip = lastConnectedIp
        if (ip.isEmpty()) return
        renderSources(ip, src, isFreshSnapshot = false)
    }

    private fun stopPcvrAutoDetectLoop() {
        pcvrAutoDetectJob?.cancel()
        pcvrAutoDetectJob = null
    }

    private fun startPcvrAutoDetectLoop() {
        stopPcvrAutoDetectLoop()
        pcvrAutoDetectJob = scope.launch(Dispatchers.IO) {
            while (isActive && isActivityVisible) {
                val (candidates, activeKeySnapshot) = withContext(Dispatchers.Main) {
                    val map = LinkedHashMap<String, Triple<DiscoveredHost, String, String>>()
                    val actKey = currentHostKey()
                    currentHost?.let { ch ->
                        val ip = lastConnectedIp.ifEmpty { ch.ip }
                        val tok = currentToken().orEmpty()
                        if (ip.isNotEmpty() && tok.isNotEmpty() && actKey.isNotEmpty()) {
                            map[actKey] = Triple(ch, ip, tok)
                        }
                    }
                    for (dh in discoveredHosts.toList()) {
                        val key = dh.hostId.ifEmpty { dh.ip }
                        if (map.containsKey(key)) continue
                        val tok = HostStore.findToken(prefs, dh).orEmpty()
                        if (dh.ip.isNotEmpty() && tok.isNotEmpty()) {
                            map[key] = Triple(dh, dh.ip, tok)
                        }
                    }
                    map to actKey
                }
                var currentHostVrChanged = false
                var anyHostVrChanged = false
                var promptLaunchedThisTick = false
                val staleKeys = detectedVrHostsByKey.keys.filter { !candidates.containsKey(it) }
                for (sk in staleKeys) {
                    if (detectedVrHostsByKey.remove(sk) != null) {
                        anyHostVrChanged = true
                    }
                }
                for ((hostKey, item) in candidates) {
                    val (host, ip, tok) = item
                    val detect = Desk2XRProtocol.fetchHostVrDetect(ip, host.port, timeoutMs = 1500) ?: continue
                    if (detect.pcvrExperimental && detect.vrStreaming) {
                        val appLabel = detect.vrAppName.ifBlank { "SteamVR" }
                        FullSpaceSessionController.notifyDetectedVrAppName(hostKey, appLabel)
                        val prev = activeVrStreamAppByHostKey.put(hostKey, appLabel)
                        val info = DetectedVrHostInfo(
                            hostKey = hostKey,
                            hostName = host.name.ifBlank { ip },
                            ip = ip,
                            port = host.port,
                            token = tok,
                            isUsbWired = host.isUsbWired || ip == "127.0.0.1",
                            appName = appLabel,
                        )
                        val prevInfo = detectedVrHostsByKey.put(hostKey, info)
                        if (prevInfo != info) {
                            anyHostVrChanged = true
                        }
                        if (prev != appLabel && hostKey == activeKeySnapshot) {
                            currentHostVrChanged = true
                        }
                        val suppressed = synchronized(dismissedVrPromptHostKeys) {
                            dismissedVrPromptHostKeys.contains(hostKey)
                        }
                        if (!suppressed &&
                            !promptLaunchedThisTick &&
                            !FullSpaceSessionController.isPcvrSessionActive() &&
                            !FullSpaceSessionController.isPcvrStartPending() &&
                            !FullSpaceSessionController.isPcvrPromptShowing()
                        ) {
                            promptLaunchedThisTick = true
                            withContext(Dispatchers.Main) {
                                if (isActivityVisible &&
                                    !FullSpaceSessionController.isPcvrSessionActive() &&
                                    !FullSpaceSessionController.isPcvrStartPending() &&
                                    !FullSpaceSessionController.isPcvrPromptShowing()
                                ) {
                                    FullSpaceSessionController.showPcvrImmersionPrompt(
                                        act = this@LauncherActivity,
                                        hostKey = hostKey,
                                        hostName = host.name.ifBlank { ip },
                                        hostIp = ip,
                                        hostPort = host.port,
                                        authToken = tok,
                                        isUsbWired = host.isUsbWired || ip == "127.0.0.1",
                                        appName = detect.vrAppName,
                                        onDismissed = { dismissedKey ->
                                            markVrPromptDismissedForHost(dismissedKey)
                                        },
                                    )
                                }
                            }
                        }
                    } else {
                        val removed = activeVrStreamAppByHostKey.remove(hostKey)
                        if (detectedVrHostsByKey.remove(hostKey) != null) {
                            anyHostVrChanged = true
                        }
                        if (removed != null && hostKey == activeKeySnapshot) {
                            currentHostVrChanged = true
                        }
                        if (!detect.vrStreaming) {
                            synchronized(dismissedVrPromptHostKeys) {
                                dismissedVrPromptHostKeys.remove(hostKey)
                            }
                        }
                    }
                }
                if (currentHostVrChanged || anyHostVrChanged) {
                    withContext(Dispatchers.Main) {
                        if (currentHostVrChanged) {
                            refreshVrTileInAppGrid()
                        }
                        if (anyHostVrChanged) {
                            refreshControlCenterUi()
                        }
                    }
                }
                delay(2500L)
            }
        }
    }

    internal fun currentToken(): String? {
        val h = currentHost
        if (h != null) {
            return HostStore.findToken(prefs, h)
        }
        if (lastConnectedIp.isNotEmpty()) {
            return prefs.getString("token_$lastConnectedIp", null)
        }
        return null
    }

    internal fun currentHostVolumePercent(hostKey: String = currentHostKey()): Int {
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

    internal fun currentHostMicGainPercent(hostKey: String = currentHostKey()): Int {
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

    internal fun applyAudioToggle(spk: Boolean, mic: Boolean, mutePc: Boolean) {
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

    internal fun syncSettingsCoordinatorSnapshot() {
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



    internal fun formatBitrateLabel(mbps: Int): String {
        val s = AppI18n.s(this)
        return if (mbps >= 150) AppI18n.fmt(s.bitrateUsbFmt, mbps) else AppI18n.fmt(s.bitrateFmt, mbps)
    }

    internal fun resolveCodecForHost(hostKey: String, recommended: String? = null): String {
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

    internal fun saveCodecPreference(hostKey: String, codec: String) {
        val ed = prefs.edit().putString("selected_codec", codec)
        if (hostKey.isNotEmpty()) {
            ed.putString("selected_codec_$hostKey", codec)
        }
        ed.apply()
    }

    internal fun formatCodecLabel(codec: String): String {
        val s = AppI18n.s(this)
        return when (codec) {
            "av1" -> s.codecAv1
            "hevc10" -> s.codecHevc10
            "hevc" -> s.codecHevc8
            else -> s.codecH264
        }
    }

    internal fun updateDisplayControlUi(st: DisplayState) {
        val hKeyNow = currentHostKey()
        if (isCurrentHostConnected && hKeyNow.isNotEmpty()) {
            cachedDisplayStateByHost[hKeyNow] = st
        }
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
            val canTogglePhysicalLit = (currentHost != null && isCurrentHostConnected && !st.arOnlyMode && st.physicalActiveCount > 0)
            val isPhysicalLitOn = canTogglePhysicalLit && !st.physicalBlackout
            if (isPhysicalLitOn) {
                blackoutBtn.text = s.sidebarBlackoutOnBtn
                stylePillButton(blackoutBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 10)
            } else {
                blackoutBtn.text = s.sidebarBlackoutOffBtn
                stylePillButton(
                    blackoutBtn,
                    if (canTogglePhysicalLit) MonochromeTokens.SURFACE_CONTAINER_HIGH else "#16171A",
                    Color.parseColor(if (canTogglePhysicalLit) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_DISABLED),
                    cornerDp = 10,
                    strokeHex = MonochromeTokens.BORDER_SUBTLE
                )
            }
        }
        updateLockPcButtonUi()
        updateSpatialAudioButtonUi()
        if (::presetsBtn.isInitialized) {
            val canPresets = (currentHost != null && isCurrentHostConnected && (stageMode == "apps" || st.vddAvailable))
            presetsBtn.text = s.sidebarPresetsBtn
            stylePillButton(
                presetsBtn,
                if (canPresets) MonochromeTokens.SURFACE_CONTAINER_HIGH else "#16171A",
                Color.parseColor(if (canPresets) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_DISABLED),
                cornerDp = 10,
                strokeHex = MonochromeTokens.BORDER_SUBTLE
            )
        }
        syncSidebarAppsModeVisibility()
    }

    internal fun togglePhysicalBlackout() {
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
        val curBlackout = stNow?.physicalBlackout ?: true
        val nextEnableBlackout = !curBlackout
        scope.launch {
            try {
                val resSt = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.setPhysicalBlackout(ip, port, token, nextEnableBlackout)
                }
                lastDisplayState = resSt
                val hKeyNow = currentHostKey()
                if (hKeyNow.isNotEmpty()) {
                    autoBlackoutInitializedHosts.add(hKeyNow)
                    if (!resSt.physicalBlackout) {
                        explicitPhysicalLitHosts.add(hKeyNow)
                    } else {
                        explicitPhysicalLitHosts.remove(hKeyNow)
                    }
                }
                updateDisplayControlUi(resSt)
                if (stageMode == "apps" && hKeyNow.isNotEmpty()) {
                    loadPreAppsDisplaySnapshot(hKeyNow)?.let { prev ->
                        savePreAppsDisplaySnapshot(hKeyNow, prev.copy(wasBlackout = resSt.physicalBlackout))
                    }
                }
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

    internal fun showLayoutPresetsDialog() {
        val h = currentHost
        val ip = h?.ip ?: lastConnectedIp
        val token = currentToken()
        val s = AppI18n.s(this)
        if (h == null || ip.isEmpty() || token.isNullOrEmpty() || !isCurrentHostConnected) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        val hKey = currentHostKey()
        if (stageMode == "apps") {
            AppLayoutPresetsDialog(
                activity = this,
                getLastSources = { lastSources },
                onApplyPreset = { preset, spatialLayout, enterGroupMove ->
                    applyAppWorkspacePreset(h, hKey, ip, token, preset, spatialLayout, enterGroupMove)
                },
            ).show(h, hKey)
            return
        }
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
            onOpenMonitorBatch = { targetIp, targetKey, vms, allMons ->
                if (stageMode == "apps" && targetKey == currentHostKey()) {
                    saveStageModeForHost(targetKey, "monitors")
                    clearPreAppsDisplaySnapshot(targetKey)
                    stageMode = "monitors"
                    StreamWindowRegistry.closeAppAndShellWindowsForHost(this, targetKey)
                    updateStageModeUi()
                }
                openMonitorBatch(targetIp, targetKey, vms, allMons)
            },
            onBuildFullSpaceSpecs = { targetIp, targetHost, targetKey, targetTok, targetMons, allMons ->
                buildFullSpaceSpecsForMonitors(targetIp, targetHost, targetKey, targetTok, targetMons, allMons)
            },
            onRefreshToggleStates = { refreshToggleStates() },
            formatModeSwitchError = { msg -> formatModeSwitchError(msg) },
        ).show(h, hKey, ip, token)
    }

    internal fun toggleDisplayMode() {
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
                val port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
                val oldPhysicalIds = lastMonitors.filter { !it.isVirtual }.map { it.id }
                var st = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.setDisplayMode(
                        ip,
                        port,
                        token,
                        targetArOnly,
                        targetVirtCount,
                        defPreset.width,
                        defPreset.height,
                        defPreset.hz,
                        defPreset.dpi
                    )
                }
                val modeHostKey = currentHostKey()
                if (!st.arOnlyMode && st.physicalActiveCount > 0 && !st.physicalBlackout && modeHostKey !in explicitPhysicalLitHosts) {
                    st = runCatching {
                        withContext(Dispatchers.IO) {
                            Desk2XRProtocol.setPhysicalBlackout(ip, port, token, true)
                        }
                    }.getOrDefault(st)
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
                    Desk2XRProtocol.fetchSources(ip, currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT, token)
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
                if (stageMode == "apps" && hKey.isNotEmpty()) {
                    savePreAppsDisplaySnapshot(
                        hKey,
                        PreAppsDisplaySnapshot(
                            wasArOnly = st.arOnlyMode,
                            virtualCount = st.virtualCount,
                            wasBlackout = st.physicalBlackout,
                        )
                    )
                }
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, hKey, res)
                if (targetArOnly && stageMode != "apps") {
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

    internal fun formatModeSwitchError(rawMsg: String): String {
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

    internal fun applyTopologyRefreshResult(ip: String, st: DisplayState, res: SourcesResult) {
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

    internal fun addVirtualMonitor() {
        if (isBusyTopology) return
        val ip = currentHost?.ip ?: lastConnectedIp
        val port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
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
                        ip, port, token,
                        defPreset.width, defPreset.height, defPreset.hz, defPreset.dpi
                    )
                }
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(ip, port, token)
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

    internal fun deleteVirtualMonitor(monitorId: String) {
        if (isBusyTopology) return
        val ip = currentHost?.ip ?: lastConnectedIp
        val port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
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
                    Desk2XRProtocol.removeVirtualMonitor(ip, port, token, monitorId)
                }
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(ip, port, token)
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

    internal fun applyMonitorLayoutFromCanvas(specs: List<MonitorPositionSpec>) {
        if (isBusyTopology) return
        val ip = currentHost?.ip ?: lastConnectedIp
        val port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
        if (ip.isEmpty()) return
        val token = currentToken() ?: return

        closeAllMonitorSettings()
        isBusyTopology = true
        statusText.text = AppI18n.s(this).updatingLayout
        scope.launch {
            try {
                val st = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.setMonitorLayout(ip, port, token, specs)
                }
                lastDisplayState = st
                updateDisplayControlUi(st)
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(ip, port, token)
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
                        Desk2XRProtocol.fetchSources(ip, port, token)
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



    internal fun toggleMonitorSettings(monitor: MonitorItem) {
        if (MonitorSettingsCoordinator.activeMonitorId == monitor.id) {
            closeAllMonitorSettings()
        } else {
            openMonitorSettings(monitor)
        }
    }

    internal fun openDefaultVirtualPresetSettings() {
        StreamWindowRegistry.closeAllSettingsOverlays()
        openStageMonitorId = MonitorSettingsPageController.PRESET_STAGE_ID
        syncLauncherDefaultFocus()
        monitorPreviewImage.setImageDrawable(null)
        monitorSettingsCtrl.bindDefaultVirtualPreset(resetScroll = true) {
            if (isAppSettingsOpen) {
                rebuildAppSettingsPage(preserveNavigation = true)
            }
        }
        monitorSettingsOverlay.visibility = View.VISIBLE
        monitorSettingsOverlay.bringToFront()
    }

    internal fun openMonitorSettings(monitor: MonitorItem) {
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
        syncLauncherDefaultFocus()
        val cachedBmp = displayCanvas.getThumbnail(monitor.id)
        monitorPreviewImage.setImageBitmap(cachedBmp)
        if (cachedBmp == null) {
            val ip = currentHost?.ip ?: lastConnectedIp
            val token = currentToken()
            if (ip.isNotEmpty() && !token.isNullOrEmpty()) {
                scope.launch {
                    val bmp = withContext(Dispatchers.IO) {
                        val bytes = Desk2XRProtocol.fetchMonitorThumbnail(
                            ip, currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT, token, monitor.id, 512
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

    internal fun closeStageSettingsOverlay(clearCoordinator: Boolean = true) {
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
            syncLauncherDefaultFocus()
            return
        }
        if (clearCoordinator && prevId != null) {
            MonitorSettingsCoordinator.clearIfMatches(prevId)
        }
        syncLauncherDefaultFocus()
    }

    internal fun closeAllMonitorSettings() {
        closeStageSettingsOverlay(clearCoordinator = false)
        MonitorSettingsCoordinator.closeEverywhere()
    }

    internal fun showAppWindowSettingsDialog(w: WindowItem) {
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

    internal fun toggleHostSpatialAudioFromSidebar() {
        val hKey = currentHostKey()
        val s = AppI18n.s(this)
        if (currentHost == null || !isCurrentHostConnected || hKey.isEmpty()) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        val next = !FullSpaceSessionController.isHostSpatialAudioEnabled(hKey, this)
        FullSpaceSessionController.setHostSpatialAudioEnabled(hKey, next, this)
    }

    internal fun updateSpatialAudioButtonUi() {
        if (!::spatialAudioBtn.isInitialized) return
        val s = AppI18n.s(this)
        val hKey = currentHostKey()
        val connected = currentHost != null && isCurrentHostConnected && hKey.isNotEmpty()
        val on = connected && FullSpaceSessionController.isHostSpatialAudioEnabled(hKey, this)
        spatialAudioBtn.text = if (on) s.sidebarSpatialAudioOnBtn else s.sidebarSpatialAudioOffBtn
        if (on) {
            stylePillButton(
                spatialAudioBtn,
                MonochromeTokens.ACCENT_LIGHT,
                Color.parseColor(MonochromeTokens.ON_ACCENT_DARK),
                cornerDp = 10,
            )
        } else {
            stylePillButton(
                spatialAudioBtn,
                if (connected) MonochromeTokens.SURFACE_CONTAINER_HIGH else "#16171A",
                Color.parseColor(if (connected) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_DISABLED),
                cornerDp = 10,
                strokeHex = MonochromeTokens.BORDER_SUBTLE,
            )
        }
    }

    internal fun onSpatialAudioPrefsChanged() {
        updateSpatialAudioButtonUi()
        val src = lastSources
        if (src != null && lastConnectedIp.isNotEmpty()) {
            renderSources(lastConnectedIp, src, isFreshSnapshot = false)
        }
    }

    internal fun refreshToggleStates() {
        updateSpatialAudioButtonUi()
        val src = lastSources ?: return
        if (lastConnectedIp.isEmpty()) return
        syncSettingsCoordinatorSnapshot()
        renderSources(lastConnectedIp, src, isFreshSnapshot = false)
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

    internal fun renderSources(ip: String, res: SourcesResult, isFreshSnapshot: Boolean = true) {
        val hostKey = currentHostKey()
        if (hostKey.isNotEmpty()) {
            cachedSourcesByHost[hostKey] = res
        }
        setStageLoading(false)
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
        stageTabMonitorsBtn.text = AppI18n.fmt(s.stageTabMonitorsFmt, res.monitors.size)
        stageTabAppsBtn.text = AppI18n.fmt(s.stageTabAppsFmt, res.windows.size)

        val openWinIds = res.windows
            .filter { StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(hostKey, "window", it.id)) }
            .map { it.id }
            .toSet()
        val tok = currentToken().orEmpty()
        val port = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
        val isSecureOpen = res.secureDesktopActive && hostKey.isNotEmpty() &&
            StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(hostKey, "secure", "desktop"))
        val isVrOpen = FullSpaceSessionController.isPcvrSessionActiveForHost(hostKey, ip)
        val vrAppName = activeVrStreamAppByHostKey[hostKey].orEmpty()
        val vrSpaceActive = vrAppName.isNotEmpty() || isVrOpen
        appIconGrid.setState(
            hostKey = hostKey,
            ip = ip,
            port = port,
            token = tok,
            windows = res.windows,
            openWindowIds = openWinIds,
            accentColor = accentColor,
            taskbarItems = res.shellTaskbar?.items.orEmpty(),
            secureDesktopActive = res.secureDesktopActive,
            isSecureDesktopOpen = isSecureOpen,
            vrSpaceActive = vrSpaceActive,
            isVrSpaceOpen = isVrOpen,
            vrSpaceAppName = vrAppName,
        )
        stageTabAppsBtn.text = AppI18n.fmt(s.stageTabAppsFmt, appIconGrid.totalEntriesCount())
        syncEmbeddedTaskbarDockState()
        if (isFreshSnapshot) {
            notifyLauncherHostSecureDesktopState(res.secureDesktopActive, res.monitors, fromLivePush = false)
            val flyHostKey = currentHostKey().ifEmpty { ip }
            val flyOpenNow = !res.secureDesktopActive && res.shellTaskbar?.flyoutOpen == true
            val wasOpenOnSameHost = (lastRenderedFlyoutOpenHostKey == flyHostKey && lastRenderedFlyoutOpenState)
            val flyoutUri = StreamWindowRegistry.buildUri(flyHostKey, "shell", "flyout")
            val nowUp = android.os.SystemClock.uptimeMillis()
            val flyProtected = (nowUp - StreamWindowRegistry.lastShellFlyoutTriggerUptimeMs) < 1800L ||
                StreamWindowRegistry.isRecentlyCreatedEphemeral(flyoutUri, 1800L)
            lastRenderedFlyoutOpenHostKey = flyHostKey
            if (!flyOpenNow) {
                lastRenderedFlyoutOpenState = false
                if (!flyProtected) {
                    openOrSyncShellFlyoutWindow(false, 0, 0)
                }
            } else if (StreamWindowRegistry.isOpen(this, flyoutUri)) {
                lastRenderedFlyoutOpenState = true
            } else if (!wasOpenOnSameHost && stageMode == "apps" && !StreamWindowRegistry.isFlyoutAutoOpenSuppressed()) {
                lastRenderedFlyoutOpenState = true
                val tb = res.shellTaskbar
                val fw = (tb?.flyoutRight ?: 0) - (tb?.flyoutLeft ?: 0)
                val fh = (tb?.flyoutBottom ?: 0) - (tb?.flyoutTop ?: 0)
                openOrSyncShellFlyoutWindow(true, if (fw >= 80) fw else 680, if (fh >= 80) fh else 760)
            } else if (StreamWindowRegistry.isFlyoutAutoOpenSuppressed() || stageMode != "apps") {
                lastRenderedFlyoutOpenState = false
            }
            handleAppsModeNewWindowsAutoPop(hostKey, ip, res)
        }
    }

    internal fun addSectionTitle(textStr: String) {
        // Legacy helper kept as no-op for minimal diff.
    }

    internal fun addSourceCard(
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
    }

    internal fun areAllMonitorsOpen(ip: String): Boolean {
        if (lastMonitors.isEmpty() || ip.isEmpty()) return false
        val hostKey = currentHostKey()
        return lastMonitors.all { m ->
            StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(hostKey, "monitor", m.id))
        }
    }

    internal fun updateBulkMonitorButton() {
        refreshControlCenterUi()
    }

    internal fun toggleAllMonitors() {
        if (stageMode == "apps") {
            val hostKey = currentHostKey()
            if (hostKey.isNotEmpty()) {
                StreamWindowRegistry.closeAppAndShellWindowsForHost(this, hostKey)
                refreshToggleStates()
            }
            return
        }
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

    internal fun toggleStreamWindow(ip: String, type: String, id: String, label: String, srcW: Int, srcH: Int, isResizable: Boolean = true) {
        val liveIp = currentHost?.ip?.takeIf { it.isNotEmpty() } ?: ip
        val uri = StreamWindowRegistry.buildUri(currentHostKey(), type, id)
        if (StreamWindowRegistry.isOpen(this, uri)) {
            StreamWindowRegistry.close(this, uri)
        } else {
            openStreamWindow(liveIp, type, id, label, srcW, srcH, isResizable = isResizable)
        }
        refreshToggleStates()
    }

    internal fun normalizeAppWindowSrcDims(rawW: Int, rawH: Int): Pair<Int, Int> =
        if (rawW > 0 && rawH > 0) rawW to rawH else 1280 to 800

    internal fun clampNativeBounds(srcW: Int, srcH: Int): Pair<Int, Int> {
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

    internal fun encodeOverlayMonitorsJson(monitors: List<MonitorItem>): String =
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

    internal fun openMonitorBatch(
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

    internal fun writeTestStateDump() {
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
                put("stageMode", stageMode)
                put("appWindowsCount", lastSources?.windows?.size ?: 0)
                put("loadedAppIconsCount", if (::appIconGrid.isInitialized) appIconGrid.loadedIconsCountForCurrentHost() else 0)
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

    internal fun setControlCenterMode(enabled: Boolean) {
        if (isControlCenterMode == enabled &&
            ::controlCenterView.isInitialized &&
            controlCenterView.visibility == (if (enabled) View.VISIBLE else View.GONE)
        ) {
            if (enabled) refreshControlCenterUi()
            return
        }
        isControlCenterMode = enabled
        if (::quickAdjustHud.isInitialized) {
            quickAdjustHud.hideImmediately()
        }
        if (::hostWorkspaceContainer.isInitialized) {
            hostWorkspaceContainer.visibility = if (enabled) View.GONE else View.VISIBLE
        }
        if (::controlCenterView.isInitialized) {
            controlCenterView.visibility = if (enabled) View.VISIBLE else View.GONE
            controlCenterView.setActive(enabled && isActivityVisible)
        }
        if (::hostTabsRow.isInitialized) {
            updateHostTabsUi()
        }
        if (enabled && ::hostTabsScroll.isInitialized) {
            hostTabsScroll.post { hostTabsScroll.smoothScrollTo(0, 0) }
        }
        syncLauncherDefaultFocus()
    }

    internal fun refreshControlCenterUi() {
        if (::controlCenterView.isInitialized && isControlCenterMode) {
            controlCenterView.refresh()
        }
    }

    internal fun updateFullSpaceControlUi() {
        val inFull = FullSpaceSessionController.isFullSpaceActive
        refreshControlCenterUi()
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

    internal fun recordHostMonitors(hostKey: String, monitors: List<MonitorItem>) {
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

    internal fun applyRecycleSnapshotIfPresent(snap: LauncherRecycleSnapshot) {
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
        val snapHostKey = snap.currentHost?.let { it.hostId.ifEmpty { it.ip } }.orEmpty()
        if (snapHostKey.isNotEmpty()) {
            snap.lastSources?.let { cachedSourcesByHost[snapHostKey] = it }
            snap.lastDisplayState?.let { cachedDisplayStateByHost[snapHostKey] = it }
        }
        setStageLoading(false)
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
                val launchCtx: android.content.Context = if (isActivityVisible) {
            this
        } else {
            StreamWindowRegistry.topVisibleActivityForLaunch() ?: this
        }
        launchCtx.startActivity(intent, opts.toBundle())
            } catch (_: Exception) {
            }
        }
    }

    internal fun openStreamWindow(
        ip: String,
        type: String,
        id: String,
        label: String,
        srcW: Int,
        srcH: Int,
        batchResultingMonitorCount: Int? = null,
        overlayMonitors: List<MonitorItem> = lastMonitors,
        isResizable: Boolean = true,
        codecOverride: String? = null,
        targetHostOverride: DiscoveredHost? = null,
        targetTokenOverride: String? = null,
        sourcesOverride: SourcesResult? = null,
    ) {
        val effHost = targetHostOverride ?: currentHost
        val liveIp = effHost?.ip?.takeIf { it.isNotEmpty() } ?: ip
        val token = targetTokenOverride?.takeIf { it.isNotEmpty() } ?: currentToken() ?: return
        val hKey = effHost?.let { it.hostId.ifEmpty { it.ip } }?.takeIf { it.isNotEmpty() } ?: currentHostKey()
        val effCodec = codecOverride?.takeIf { it.isNotEmpty() }
            ?: if (targetHostOverride != null) resolveCodecForHost(hKey, targetHostOverride.recommendedCodec) else selectedCodec
        val srcForAudio = sourcesOverride ?: lastSources
        val uri = StreamWindowRegistry.buildUri(hKey, type, id)
        if (StreamWindowRegistry.isOpen(this, uri)) return
        val alreadyOpenMons = StreamWindowRegistry.openMonitorCountForHost(hKey)
        val resultingMons = batchResultingMonitorCount ?: (if (type == "monitor") alreadyOpenMons + 1 else 0)
        val showPlacementOverlay = (type == "monitor" && resultingMons >= 2 && overlayMonitors.size >= 2)
        if (type == "window" && hKey.isNotEmpty()) {
            srcForAudio?.windows?.firstOrNull { it.id == id }?.let { win ->
                SpatialAudioPrefs.registerWindowFromItem(
                    this,
                    hKey,
                    win,
                    srcForAudio.shellTaskbar?.items.orEmpty(),
                )
            }
        }
        if (FullSpaceSessionController.isFullSpaceActive) {
            val spec = FullSpaceStreamSpec(
                uriStr = uri.toString(),
                hostKey = hKey,
                ip = liveIp,
                hostId = effHost?.hostId ?: "",
                hostName = effHost?.name ?: "",
                isUsbWired = effHost?.isUsbWired == true || liveIp == "127.0.0.1",
                port = effHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT,
                token = token,
                type = type,
                id = id,
                label = label,
                fps = selectedFps,
                bitrate = selectedBitrateMbps * 1_000_000,
                codec = effCodec,
                srcWidth = srcW,
                srcHeight = srcH,
                isPrimary = type == "monitor" && overlayMonitors.firstOrNull { it.id == id }?.isPrimary == true,
                showPlacementOverlay = showPlacementOverlay,
                overlayMonitorsJson = if (overlayMonitors.isNotEmpty()) encodeOverlayMonitorsJson(overlayMonitors) else null,
                isResizable = isResizable,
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
            putExtra("hostId", effHost?.hostId ?: "")
            putExtra("hostName", effHost?.name ?: "")
            putExtra("isUsbWired", effHost?.isUsbWired == true || liveIp == "127.0.0.1")
            putExtra("port", effHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT)
            putExtra("token", token)
            putExtra("type", type)
            putExtra("id", id)
            putExtra("label", label)
            putExtra("fps", selectedFps)
            putExtra("bitrate", selectedBitrateMbps * 1_000_000)
            putExtra("codec", effCodec)
            putExtra("srcWidth", srcW)
            putExtra("srcHeight", srcH)
            putExtra("is_primary", type == "monitor" && overlayMonitors.firstOrNull { it.id == id }?.isPrimary == true)
            putExtra("isResizable", isResizable)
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
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                try {
                    setSplashScreenStyle(android.window.SplashScreen.SPLASH_SCREEN_STYLE_SOLID_COLOR)
                } catch (_: Throwable) {}
            }
        }
        val launchCtx: android.content.Context = if (isActivityVisible) {
            this
        } else {
            StreamWindowRegistry.topVisibleActivityForLaunch() ?: this
        }
        launchCtx.startActivity(intent, opts.toBundle())
    }

    // Backing-field checks exposed to split extension files
    internal fun isAppIconGridInitialized(): Boolean = ::appIconGrid.isInitialized
    internal fun isAppSettingsPageInitialized(): Boolean = ::appSettingsPage.isInitialized
    internal fun isAppUpdateBannerInitialized(): Boolean = ::appUpdateBanner.isInitialized
    internal fun isDisplayCanvasInitialized(): Boolean = ::displayCanvas.isInitialized
    internal fun isEmbeddedTaskbarDockInitialized(): Boolean = ::embeddedTaskbarDock.isInitialized
    internal fun isHostSetupActionBtnInitialized(): Boolean = ::hostSetupActionBtn.isInitialized
    internal fun isHostSetupBannerInitialized(): Boolean = ::hostSetupBanner.isInitialized
    internal fun isHostTabsRowInitialized(): Boolean = ::hostTabsRow.isInitialized
    internal fun isHostTabsScrollInitialized(): Boolean = ::hostTabsScroll.isInitialized
    internal fun isHostUpdateBannerInitialized(): Boolean = ::hostUpdateBanner.isInitialized
    internal fun isInitialSetupOverlayInitialized(): Boolean = ::initialSetupOverlay.isInitialized
    internal fun isAddVirtMonBtnInitialized(): Boolean = ::addVirtMonBtn.isInitialized
    internal fun isAddVirtMonBtnSpacerInitialized(): Boolean = ::addVirtMonBtnSpacer.isInitialized
    internal fun isBlackoutBtnInitialized(): Boolean = ::blackoutBtn.isInitialized
    internal fun isBlackoutBtnSpacerInitialized(): Boolean = ::blackoutBtnSpacer.isInitialized
    internal fun isSpatialAudioBtnInitialized(): Boolean = ::spatialAudioBtn.isInitialized
    internal fun isSpatialAudioBtnSpacerInitialized(): Boolean = ::spatialAudioBtnSpacer.isInitialized
    internal fun isPresetsBtnInitialized(): Boolean = ::presetsBtn.isInitialized
    internal fun isModeBtnInitialized(): Boolean = ::modeBtn.isInitialized
    internal fun isModeBtnSpacerInitialized(): Boolean = ::modeBtnSpacer.isInitialized
    internal fun isStageHeaderBarInitialized(): Boolean = ::stageHeaderBar.isInitialized
    internal fun isStageHeaderFlexSpacerInitialized(): Boolean = ::stageHeaderFlexSpacer.isInitialized
    internal fun isStageTabMonitorsBtnInitialized(): Boolean = ::stageTabMonitorsBtn.isInitialized
}
