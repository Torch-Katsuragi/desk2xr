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
import android.content.Context.CLIPBOARD_SERVICE
import android.content.Context.INPUT_METHOD_SERVICE
import com.k_root.desk2xr.LauncherActivity.Companion.FEEDBACK_FORM_JA_URL
import com.k_root.desk2xr.LauncherActivity.Companion.FEEDBACK_JA_ENTRY_VERSION
import com.k_root.desk2xr.LauncherActivity.Companion.FEEDBACK_JA_ENTRY_DEVICE
import com.k_root.desk2xr.LauncherActivity.Companion.FEEDBACK_FORM_EN_URL
import com.k_root.desk2xr.LauncherActivity.Companion.FEEDBACK_EN_ENTRY_VERSION
import com.k_root.desk2xr.LauncherActivity.Companion.FEEDBACK_EN_ENTRY_DEVICE
import com.k_root.desk2xr.LauncherActivity.Companion.GITHUB_ISSUES_URL
import com.k_root.desk2xr.LauncherActivity.Companion.DISCORD_INVITE_URL
import com.k_root.desk2xr.LauncherActivity.Companion.CHANGELOG_URL

internal fun LauncherActivity.openAppSettings(initialCategoryId: String? = null) {
    closeAllMonitorSettings()
    isAppSettingsOpen = true
    syncEmbeddedTaskbarDockState()
    rebuildAppSettingsPage(preserveNavigation = false, initialCategoryId = initialCategoryId)
    appSettingsPage.rootLayout.visibility = View.VISIBLE
    appSettingsPage.rootLayout.bringToFront()
    telemetryRefreshHandler.removeCallbacks(telemetryRefreshRunnable)
    telemetryRefreshHandler.postDelayed(telemetryRefreshRunnable, 1000L)
}

internal fun LauncherActivity.closeAppSettings() {
    isAppSettingsOpen = false
    telemetryRefreshHandler.removeCallbacks(telemetryRefreshRunnable)
    liveStreamTelemetryView = null
    savedAppSettingsSubPageId = null
    if (isAppSettingsPageInitialized()) {
        appSettingsPage.rootLayout.visibility = View.GONE
    }
    syncEmbeddedTaskbarDockState()
}

internal fun LauncherActivity.getAppVersionPair(): Pair<String, Long> {
    return try {
        val pi = packageManager.getPackageInfo(packageName, 0)
        val vName = pi.versionName ?: "0.3.0"
        val vCode = pi.longVersionCode
        vName to vCode
    } catch (_: Exception) {
        "0.3.0" to 12L
    }
}

internal fun LauncherActivity.getAppVersionFull(): String {
    val (vName, vCode) = getAppVersionPair()
    return "$vName+$vCode"
}

internal fun LauncherActivity.buildFeedbackDeviceInfo(): String {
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

internal fun LauncherActivity.buildFeedbackFormUri(): Uri {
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

internal fun LauncherActivity.buildChangelogUri(): Uri {
    val lang = if (AppI18n.resolvedCode(this) == "ja") "ja" else "en"
    return Uri.parse(CHANGELOG_URL).buildUpon()
        .appendQueryParameter("lang", lang)
        .build()
}

internal fun LauncherActivity.openExternalBrowserUrl(uri: Uri) {
    try {
        val intent = Intent(Intent.ACTION_VIEW, uri).apply {
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        startActivity(intent)
    } catch (_: Exception) {
        Toast.makeText(this, AppI18n.s(this).browserOpenFailedToast, Toast.LENGTH_SHORT).show()
    }
}

internal fun LauncherActivity.rebuildAppSettingsPage(
    preserveNavigation: Boolean = true,
    initialCategoryId: String? = null,
) {
    if (!isAppSettingsPageInitialized()) return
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
        run {
            val act = this@rebuildAppSettingsPage
            val pcvrStr = PcvrI18n.s(act)
            val pcvrFovStr = PcvrFovI18n.s(act)
            val pcvrCtrlStr = PcvrCtrlI18n.s(act)
            val isJa = AppI18n.resolvedCode(act).startsWith("ja")
            val pcvrOn = MonitorControlPrefs.isExperimentalPcvrEnabled(act)
            val curFovFit = MonitorControlPrefs.getPcvrFovFitMode(act)
            val curModeShort = when (curFovFit) {
                MonitorControlPrefs.PCVR_FOV_FIT_DIRECT_100 -> pcvrFovStr.hudFitDirectShort
                MonitorControlPrefs.PCVR_FOV_FIT_WIDE_FISHEYE -> pcvrFovStr.hudFitWideShort
                else -> pcvrFovStr.hudFitPushShort
            }
            val vrCatSummary = if (pcvrOn) {
                String.format(java.util.Locale.getDefault(), pcvrFovStr.vrCategorySummaryOnFmt, curModeShort)
            } else {
                pcvrFovStr.vrCategorySummaryOff
            }
            SettingsTwoPaneView.CategorySpec(
                id = "vr",
                icon = SettingsIcon.VR,
                title = pcvrFovStr.vrCategoryTitle,
                summary = vrCatSummary,
            ) { pane ->
                val host = currentHost
                val ip = lastConnectedIp
                val tok = if (host != null) currentToken().orEmpty() else ""
                val vrActive = FullSpaceSessionController.isPcvrSessionActive()
                pane.addSection(pcvrStr.secExperimental) {
                    addSwitchRow(
                        title = pcvrStr.enableTitle,
                        summary = if (pcvrOn) pcvrStr.summaryOn else pcvrStr.summaryOff,
                        checked = pcvrOn,
                    ) { next ->
                        MonitorControlPrefs.setExperimentalPcvrEnabled(act, next)
                        if (!next) {
                            FullSpaceSessionController.stopPcvrSession()
                        }
                        if (host != null && ip.isNotEmpty() && tok.isNotEmpty()) {
                            val rawOpt = FullSpaceSessionController.getLatestDeviceOptics(act)
                                ?: VrOpticsCalibration.fallbackDefault()
                            val plan = VrOpticsCalibration.resolveViewportPlan(
                                rawOpt,
                                MonitorControlPrefs.getPcvrFovFitMode(act),
                            )
                            scope.launch(Dispatchers.IO) {
                                Desk2XRProtocol.setHostVrConfig(
                                    ip, host.port, tok,
                                    enabled = next,
                                    optics = plan.renderOptics.takeIf { it.valid },
                                    fovZoom = plan.hudFitScale,
                                )
                            }
                        }
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
                    if (pcvrOn) {
                        addInfoRow(
                            title = if (isJa) "自動検知" else "Auto-detect",
                            value = if (isJa) "PCでVR起動すると確認表示" else "Prompts when PC VR starts",
                        )
                        if (vrActive) {
                            addActionRow(
                                title = pcvrStr.stopBtn,
                                summary = AppI18n.fmt(pcvrStr.statusFmt, FullSpaceSessionController.getPcvrSessionStatus()),
                            ) {
                                FullSpaceSessionController.stopPcvrSession()
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                        val curTier = MonitorControlPrefs.getPcvrQualityTier(act)
                        val testPatternPref = act.getSharedPreferences(MonitorControlPrefs.PREF_NAME, android.content.Context.MODE_PRIVATE)
                            .getBoolean("pcvr_test_pattern", false)
                        addInfoRow(title = pcvrStr.tierLabel, value = "")
                        for ((tier, label) in listOf(
                            MonitorControlPrefs.PCVR_TIER_LIGHT to pcvrStr.tierLight,
                            MonitorControlPrefs.PCVR_TIER_STANDARD to pcvrStr.tierStandard,
                            MonitorControlPrefs.PCVR_TIER_NATIVE to pcvrStr.tierNative,
                            MonitorControlPrefs.PCVR_TIER_SMOOTH_90 to pcvrStr.tierSmooth90,
                        )) {
                            addRadioRow(title = label, selected = (curTier == tier)) {
                                MonitorControlPrefs.setPcvrQualityTier(act, tier)
                                FullSpaceSessionController.updatePcvrRuntimeConfig(
                                    qualityTier = tier,
                                    vrLuminance = MonitorControlPrefs.getPcvrLuminance(act),
                                    cutoutMode = MonitorControlPrefs.getPcvrCutoutMode(act),
                                    testPattern = testPatternPref,
                                )
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                    }
                }
                if (pcvrOn) {
                    val curOptics = FullSpaceSessionController.getLatestDeviceOptics(act)
                    val plan = VrOpticsCalibration.resolveViewportPlan(
                        rawOptics = curOptics ?: VrOpticsCalibration.fallbackDefault(),
                        fovFitMode = curFovFit,
                    )
                    pane.addSection(pcvrFovStr.vrSecViewport) {
                        val fovSummary = if (curOptics != null && curOptics.valid) {
                            if (plan.pushFrameActive) {
                                String.format(
                                    java.util.Locale.getDefault(),
                                    pcvrFovStr.fovCalibPushFmt,
                                    curOptics.horizontalFovDeg,
                                    curOptics.verticalFovDeg,
                                    curOptics.ipdMeters * 1000f,
                                    plan.maxPitchPlayDeg,
                                )
                            } else {
                                String.format(
                                    java.util.Locale.getDefault(),
                                    pcvrFovStr.fovCalibAutoFmt,
                                    curOptics.horizontalFovDeg,
                                    curOptics.verticalFovDeg,
                                    curOptics.ipdMeters * 1000f,
                                    plan.hudFitScale,
                                )
                            }
                        } else {
                            pcvrFovStr.fovCalibPending
                        }
                        addInfoRow(title = pcvrFovStr.fovCalibTitle, value = fovSummary)
                        if (curOptics != null && curOptics.valid && !curOptics.isNarrowFov) {
                            addInfoRow(title = pcvrFovStr.hudFitTitle, value = pcvrFovStr.hudFitWideLocked)
                        } else {
                            addInfoRow(title = pcvrFovStr.hudFitTitle, value = "")
                            for ((mode, label) in listOf(
                                MonitorControlPrefs.PCVR_FOV_FIT_PUSH_FRAME to pcvrFovStr.hudFitPushFrame,
                                MonitorControlPrefs.PCVR_FOV_FIT_DIRECT_100 to pcvrFovStr.hudFitDirect100,
                                MonitorControlPrefs.PCVR_FOV_FIT_WIDE_FISHEYE to pcvrFovStr.hudFitFullWide,
                            )) {
                                addRadioRow(title = label, selected = (curFovFit == mode)) {
                                    MonitorControlPrefs.setPcvrFovFitMode(act, mode)
                                    FullSpaceSessionController.updatePcvrFovFitConfig(
                                        act = act,
                                        hostIp = ip,
                                        hostPort = host?.port ?: 0,
                                        authToken = tok,
                                    )
                                    rebuildAppSettingsPage(preserveNavigation = true)
                                }
                            }
                        }
                    }
                    pane.addSection(pcvrFovStr.vrSecControllers) {
                        val curVirtualCtrlMode = MonitorControlPrefs.getPcvrVirtualCtrlMode(act)
                        addInfoRow(title = pcvrCtrlStr.virtualCtrlTitle, value = "")
                        for ((mode, label) in listOf(
                            MonitorControlPrefs.PCVR_VIRTUAL_CTRL_AUTO to pcvrCtrlStr.virtualCtrlAuto,
                            MonitorControlPrefs.PCVR_VIRTUAL_CTRL_ALWAYS_ON to pcvrCtrlStr.virtualCtrlAlways,
                            MonitorControlPrefs.PCVR_VIRTUAL_CTRL_OFF to pcvrCtrlStr.virtualCtrlOff,
                        )) {
                            addRadioRow(title = label, selected = (curVirtualCtrlMode == mode)) {
                                MonitorControlPrefs.setPcvrVirtualCtrlMode(act, mode)
                                FullSpaceSessionController.updatePcvrControllerInputConfig(act)
                                if (host != null && ip.isNotEmpty() && tok.isNotEmpty()) {
                                    scope.launch(Dispatchers.IO) {
                                        Desk2XRProtocol.setHostVrConfig(ip, host.port, tok, virtualCtrlMode = mode)
                                    }
                                }
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                        val curInputProfile = MonitorControlPrefs.getPcvrInputProfile(act)
                        addInfoRow(title = pcvrCtrlStr.inputProfileTitle, value = "")
                        for ((profile, label) in listOf(
                            MonitorControlPrefs.PCVR_INPUT_PROFILE_AUTO to pcvrCtrlStr.inputProfileAuto,
                            MonitorControlPrefs.PCVR_INPUT_PROFILE_VRCHAT to pcvrCtrlStr.inputProfileVrChat,
                            MonitorControlPrefs.PCVR_INPUT_PROFILE_GENERIC to pcvrCtrlStr.inputProfileGeneric,
                        )) {
                            addRadioRow(title = label, selected = (curInputProfile == profile)) {
                                MonitorControlPrefs.setPcvrInputProfile(act, profile)
                                FullSpaceSessionController.updatePcvrControllerInputConfig(act)
                                if (host != null && ip.isNotEmpty() && tok.isNotEmpty()) {
                                    scope.launch(Dispatchers.IO) {
                                        Desk2XRProtocol.setHostVrConfig(ip, host.port, tok, inputProfile = profile)
                                    }
                                }
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                        val curRightTurnMode = MonitorControlPrefs.getPcvrRightTurnMode(act)
                        addInfoRow(title = pcvrCtrlStr.rightTurnTitle, value = "")
                        for ((mode, label) in listOf(
                            MonitorControlPrefs.PCVR_RIGHT_TURN_FOLLOW_PROFILE to pcvrCtrlStr.rightTurnFollow,
                            MonitorControlPrefs.PCVR_RIGHT_TURN_STICK_X to pcvrCtrlStr.rightTurnStick,
                            MonitorControlPrefs.PCVR_RIGHT_TURN_HMD_YAW to pcvrCtrlStr.rightTurnYaw,
                        )) {
                            addRadioRow(title = label, selected = (curRightTurnMode == mode)) {
                                MonitorControlPrefs.setPcvrRightTurnMode(act, mode)
                                FullSpaceSessionController.updatePcvrControllerInputConfig(act)
                                if (host != null && ip.isNotEmpty() && tok.isNotEmpty()) {
                                    scope.launch(Dispatchers.IO) {
                                        Desk2XRProtocol.setHostVrConfig(ip, host.port, tok, rightTurnMode = mode)
                                    }
                                }
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                        addSwitchRow(
                            title = pcvrCtrlStr.mouseTurnTitle,
                            summary = pcvrCtrlStr.mouseTurnSummary,
                            checked = MonitorControlPrefs.isPcvrMouseTurnEnabled(act),
                        ) { next ->
                            MonitorControlPrefs.setPcvrMouseTurnEnabled(act, next)
                            PcKeyboardBridge.refreshRemoteStreamFocusState()
                            rebuildAppSettingsPage(preserveNavigation = true)
                        }
                    }
                    val testPatternPref = act.getSharedPreferences(MonitorControlPrefs.PREF_NAME, android.content.Context.MODE_PRIVATE)
                        .getBoolean("pcvr_test_pattern", false)
                    pane.addSection(pcvrFovStr.vrSecDiagnostics) {
                        addSwitchRow(
                            title = pcvrStr.testPatternTitle,
                            summary = pcvrStr.testPatternSummary,
                            checked = testPatternPref,
                        ) { next ->
                            act.getSharedPreferences(MonitorControlPrefs.PREF_NAME, android.content.Context.MODE_PRIVATE)
                                .edit().putBoolean("pcvr_test_pattern", next).apply()
                            FullSpaceSessionController.updatePcvrRuntimeConfig(
                                qualityTier = MonitorControlPrefs.getPcvrQualityTier(act),
                                vrLuminance = MonitorControlPrefs.getPcvrLuminance(act),
                                cutoutMode = MonitorControlPrefs.getPcvrCutoutMode(act),
                                testPattern = next,
                            )
                            rebuildAppSettingsPage(preserveNavigation = true)
                        }
                        if (testPatternPref && !vrActive && host != null && ip.isNotEmpty() && tok.isNotEmpty()) {
                            addActionRow(
                                title = if (isJa) "テストパターンを開始" else "Start Test Pattern",
                                summary = AppI18n.fmt(pcvrStr.statusFmt, FullSpaceSessionController.getPcvrSessionStatus()),
                            ) {
                                scope.launch(Dispatchers.IO) {
                                    val rawOpt = FullSpaceSessionController.getLatestDeviceOptics(act)
                                        ?: VrOpticsCalibration.fallbackDefault()
                                    val initPlan = VrOpticsCalibration.resolveViewportPlan(
                                        rawOpt,
                                        MonitorControlPrefs.getPcvrFovFitMode(act),
                                    )
                                    Desk2XRProtocol.setHostVrConfig(
                                        ip, host.port, tok,
                                        enabled = true,
                                        testPattern = true,
                                        optics = initPlan.renderOptics.takeIf { it.valid },
                                        fovZoom = initPlan.hudFitScale,
                                    )
                                    withContext(Dispatchers.Main) {
                                        FullSpaceSessionController.startPcvrSession(
                                            act = act,
                                            hostIp = ip,
                                            hostPort = host.port,
                                            authToken = tok,
                                            isUsbWired = host.isUsbWired || ip == "127.0.0.1",
                                            testPattern = true,
                                        ) {
                                            if (isAppSettingsOpen) {
                                                rebuildAppSettingsPage(preserveNavigation = true)
                                            }
                                        }
                                        rebuildAppSettingsPage(preserveNavigation = true)
                                    }
                                }
                            }
                        }
                    }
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
                val perAppAudioStr = AppI18n.perAppAudioSettings(this@rebuildAppSettingsPage)
                addSwitchRow(
                    title = perAppAudioStr.perAppSpatialTitle,
                    summary = perAppAudioStr.perAppSpatialSummary,
                    checked = AudioBridge.perAppSpatialAudioOn
                ) { next ->
                    prefs.edit().putBoolean("audio_per_app_spatial_on", next).apply()
                    AudioBridge.setPerAppSpatialAudioPref(next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
                if (AudioBridge.perAppSpatialAudioOn) {
                    addSwitchRow(
                        title = perAppAudioStr.onlyOpenWindowsTitle,
                        summary = perAppAudioStr.onlyOpenWindowsSummary,
                        checked = AudioBridge.perAppOnlyOpenWindowsOn
                    ) { next ->
                        prefs.edit().putBoolean("audio_per_app_only_open_windows", next).apply()
                        AudioBridge.setPerAppOnlyOpenWindowsPref(next)
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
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
                    checked = AuraVoiceTypingController.isInterceptWinHEnabled(this@rebuildAppSettingsPage)
                ) { next ->
                    AuraVoiceTypingController.setInterceptWinHEnabled(this@rebuildAppSettingsPage, next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
            }
            val hs = AppI18n.handGestureSettings(this@rebuildAppSettingsPage)
            pane.addSection(hs.secHandInput) {
                addSwitchRow(
                    title = hs.holdRightClickTitle,
                    summary = hs.holdRightClickSummary,
                    checked = MonitorControlPrefs.isBareHandHoldRightClickEnabled(this@rebuildAppSettingsPage)
                ) { next ->
                    MonitorControlPrefs.setBareHandHoldRightClickEnabled(this@rebuildAppSettingsPage, next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
                val hasHandPerm = FullSpaceSessionController.hasHandTrackingPermission(this@rebuildAppSettingsPage)
                val hasHeadPerm = FullSpaceSessionController.hasHeadTrackingPermission(this@rebuildAppSettingsPage)
                val middleRcPref = FullSpaceSessionController.isMiddlePinchRightClickPrefEnabled(this@rebuildAppSettingsPage)
                addSwitchRow(
                    title = hs.fullSpaceMiddlePinchTitle,
                    summary = if (hasHandPerm || !middleRcPref) hs.fullSpaceMiddlePinchSummaryOn else hs.fullSpaceMiddlePinchSummaryNeedPerm,
                    checked = middleRcPref && hasHandPerm
                ) { next ->
                    FullSpaceSessionController.setMiddlePinchRightClickEnabledFromUi(this@rebuildAppSettingsPage, next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
                val palmPref = FullSpaceSessionController.isPalmGesturePrefEnabled(this@rebuildAppSettingsPage)
                val palmReady = palmPref && hasHandPerm && hasHeadPerm
                addSwitchRow(
                    title = hs.fullSpacePalmGestureTitle,
                    summary = if ((hasHandPerm && hasHeadPerm) || !palmPref) hs.fullSpacePalmGestureSummaryOn else hs.fullSpacePalmGestureSummaryNeedPerm,
                    checked = palmReady
                ) { next ->
                    FullSpaceSessionController.setPalmGestureEnabledFromUi(this@rebuildAppSettingsPage, next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
                if (palmReady) {
                    val curHandMode = MonitorControlPrefs.getFullSpacePalmHandMode(this@rebuildAppSettingsPage)
                    addInfoRow(title = hs.palmHandModeTitle, value = "")
                    for ((mode, label) in listOf(
                        MonitorControlPrefs.PALM_HAND_AUTO to hs.palmHandAuto,
                        MonitorControlPrefs.PALM_HAND_LEFT to hs.palmHandLeft,
                        MonitorControlPrefs.PALM_HAND_RIGHT to hs.palmHandRight,
                    )) {
                        addRadioRow(
                            title = label,
                            selected = (curHandMode == mode),
                        ) {
                            MonitorControlPrefs.setFullSpacePalmHandMode(this@rebuildAppSettingsPage, mode)
                            FullSpaceSessionController.refreshPalmGesturePrefs(this@rebuildAppSettingsPage)
                            rebuildAppSettingsPage(preserveNavigation = true)
                        }
                    }
                    val curBarLayout = MonitorControlPrefs.getFullSpacePalmBarLayout(this@rebuildAppSettingsPage)
                    addSubPageRow(
                        id = "palm_bar_customize",
                        title = hs.palmBarCustomizeTitle,
                        summary = formatPalmBarSummary(curBarLayout, hs),
                    ) { sub ->
                        buildPalmBarCustomizeSubPage(sub, hs)
                    }
                }
            }
            val ns = AppI18n.notificationRelaySettings(this@rebuildAppSettingsPage)
            pane.addSection(ns.secNotifications) {
                val hasNotifPerm = HostNotificationRelay.hasNotificationPermission(this@rebuildAppSettingsPage)
                val relayPref = HostNotificationRelay.isEnabled(this@rebuildAppSettingsPage)
                addSwitchRow(
                    title = ns.relayTitle,
                    summary = if (hasNotifPerm || !relayPref) ns.relaySummary else ns.relayNeedPermSummary,
                    checked = relayPref && hasNotifPerm
                ) { next ->
                    if (next && !hasNotifPerm && Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        HostNotificationRelay.setEnabled(this@rebuildAppSettingsPage, true)
                        hostNotifRelayPermLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
                    } else {
                        HostNotificationRelay.setEnabled(this@rebuildAppSettingsPage, next)
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
                }
            }
            val kbs = AppI18n.keyboardPassthroughSettings(this@rebuildAppSettingsPage)
            pane.addSection(kbs.fullSpaceSecPerf) {
                addSwitchRow(
                    title = kbs.fullSpaceOffViewFpsTitle,
                    summary = kbs.fullSpaceOffViewFpsSummary,
                    checked = MonitorControlPrefs.isFullSpaceOffViewFpsThrottleEnabled(this@rebuildAppSettingsPage),
                ) { next ->
                    MonitorControlPrefs.setFullSpaceOffViewFpsThrottleEnabled(this@rebuildAppSettingsPage, next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
            }
            pane.addSection(s.appSettingsSecKeyboard) {
                addSwitchRow(
                    title = kbs.autoSoftKbTitle,
                    summary = kbs.autoSoftKbSummary,
                    checked = MonitorControlPrefs.isAutoNativeSoftKbFollowEnabled(this@rebuildAppSettingsPage),
                ) { next ->
                    MonitorControlPrefs.setAutoNativeSoftKbFollowEnabled(this@rebuildAppSettingsPage, next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
                addSwitchRow(
                    title = kbs.btEvgrabTitle,
                    summary = kbs.btEvgrabSummary,
                    checked = MonitorControlPrefs.isBtKbEvgrabEnabled(this@rebuildAppSettingsPage),
                ) { next ->
                    MonitorControlPrefs.setBtKbEvgrabEnabled(this@rebuildAppSettingsPage, next)
                    if (!next) {
                        BtKeyboardGrabBridge.releaseIfActive(this@rebuildAppSettingsPage)
                    }
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
                val curRemap = MonitorControlPrefs.getBtKbWinRemapMode(this@rebuildAppSettingsPage)
                addInfoRow(title = kbs.btWinRemapTitle, value = "")
                for ((mode, label) in listOf(
                    MonitorControlPrefs.BT_WIN_REMAP_OFF to kbs.btWinRemapOff,
                    MonitorControlPrefs.BT_WIN_REMAP_RIGHT_CTRL to kbs.btWinRemapRightCtrl,
                    MonitorControlPrefs.BT_WIN_REMAP_CAPS_LOCK to kbs.btWinRemapCapsLock,
                )) {
                    addRadioRow(
                        title = label,
                        selected = (curRemap == mode),
                    ) {
                        MonitorControlPrefs.setBtKbWinRemapMode(this@rebuildAppSettingsPage, mode)
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
                }
                addSwitchRow(
                    title = kbs.btAltTabFallbackTitle,
                    summary = kbs.btAltTabFallbackSummary,
                    checked = MonitorControlPrefs.isBtKbAltTabFallbackEnabled(this@rebuildAppSettingsPage),
                ) { next ->
                    MonitorControlPrefs.setBtKbAltTabFallbackEnabled(this@rebuildAppSettingsPage, next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
                val devUnlocked = XrDeveloperModeHelper.isDeveloperOptionsEnabled(this@rebuildAppSettingsPage)
                val dbgEnabled = XrDeveloperModeHelper.isAnyDebuggingEnabled(this@rebuildAppSettingsPage)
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
                        XrDeveloperModeHelper.openDeveloperOptionsSettings(this@rebuildAppSettingsPage)
                    } else {
                        XrDeveloperModeHelper.openDeviceInfoSettings(this@rebuildAppSettingsPage)
                    }
                }
                val curMousePct = PcKeyboardBridge.getMouseSpeedPct(this@rebuildAppSettingsPage)
                val curWheelPct = PcKeyboardBridge.getWheelSpeedPct(this@rebuildAppSettingsPage)
                addSliderRow(
                    title = s.pcKbMouseSpeedTitle,
                    value = curMousePct,
                    minValue = 25,
                    maxValue = 300,
                    stepValue = 5,
                    referenceValue = 100,
                ) { pct, persist ->
                    val liveWheel = PcKeyboardBridge.getWheelSpeedPct(this@rebuildAppSettingsPage)
                    PcKeyboardBridge.setSensitivityPrefs(this@rebuildAppSettingsPage, pct, liveWheel, persist = persist)
                }
                addSliderRow(
                    title = s.pcKbWheelSpeedTitle,
                    value = curWheelPct,
                    minValue = 25,
                    maxValue = 250,
                    stepValue = 5,
                    referenceValue = 100,
                ) { pct, persist ->
                    val liveMouse = PcKeyboardBridge.getMouseSpeedPct(this@rebuildAppSettingsPage)
                    PcKeyboardBridge.setSensitivityPrefs(this@rebuildAppSettingsPage, liveMouse, pct, persist = persist)
                }
                val imeEnabled = PcKeyboardBridge.isImeEnabled(this@rebuildAppSettingsPage)
                addSubPageRow(
                    id = "pc_kb_setup",
                    title = s.pcKbSettingsTitle,
                    summary = if (imeEnabled) s.imeStatusEnabled else s.pcKbSettingsSummary
                ) { sub ->
                    val nowEnabled = PcKeyboardBridge.isImeEnabled(this@rebuildAppSettingsPage)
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
                val hasPerm = ClipboardSyncCoordinator.hasMediaImagePermission(this@rebuildAppSettingsPage)
                val autoSyncPref = ClipboardSyncCoordinator.isAutoScreenshotSyncEnabled(this@rebuildAppSettingsPage)
                addSwitchRow(
                    title = s.xrScreenshotSyncTitle,
                    summary = if (hasPerm) s.xrScreenshotSyncSummaryOn else s.xrScreenshotSyncSummaryNeedPerm,
                    checked = autoSyncPref && hasPerm
                ) { next ->
                    prefs.edit().putBoolean(ClipboardSyncCoordinator.PREF_AUTO_SYNC_SCREENSHOTS, next).apply()
                    if (next) {
                        if (!ClipboardSyncCoordinator.hasMediaImagePermission(this@rebuildAppSettingsPage)) {
                            requestPermissions(arrayOf(ClipboardSyncCoordinator.mediaPermissionName()), 1003)
                        } else {
                            ClipboardSyncCoordinator.ensureScreenshotObserverRegistered(this@rebuildAppSettingsPage)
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
                            this@rebuildAppSettingsPage,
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
                    checked = HostColorStore.isMultiPcBorderEnabled(this@rebuildAppSettingsPage)
                ) { next ->
                    HostColorStore.setMultiPcBorderEnabled(this@rebuildAppSettingsPage, next)
                    updateHostTabsUi()
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
            }
            val tsStr = TailscaleI18n.s(this@rebuildAppSettingsPage)
            val tsSnap = EmbeddedTailscaleManager.currentSnapshot
            val tsSummary = when (tsSnap.mode) {
                EmbeddedTailscaleManager.Mode.OS_ACTIVE ->
                    AppI18n.fmt(tsStr.summaryOsActiveFmt, tsSnap.tailscaleIp)
                EmbeddedTailscaleManager.Mode.STARTING -> tsStr.summaryStarting
                EmbeddedTailscaleManager.Mode.NEEDS_LOGIN -> tsStr.summaryNeedLogin
                EmbeddedTailscaleManager.Mode.RUNNING ->
                    AppI18n.fmt(tsStr.summaryConnectedFmt, tsSnap.tailscaleIp)
                EmbeddedTailscaleManager.Mode.UNAVAILABLE -> tsStr.summaryUnavailable
                EmbeddedTailscaleManager.Mode.ERROR -> tsSnap.error.ifEmpty { tsStr.summaryOff }
                EmbeddedTailscaleManager.Mode.OFF -> tsStr.summaryOff
            }
            pane.addSection(tsStr.secTitle) {
                addSwitchRow(
                    title = tsStr.enableTitle,
                    summary = tsSummary,
                    checked = EmbeddedTailscaleManager.isEnabled(this@rebuildAppSettingsPage),
                    enabled = tsSnap.mode != EmbeddedTailscaleManager.Mode.UNAVAILABLE &&
                        tsSnap.mode != EmbeddedTailscaleManager.Mode.OS_ACTIVE,
                ) { next ->
                    EmbeddedTailscaleManager.setEnabled(this@rebuildAppSettingsPage, next)
                    rebuildAppSettingsPage(preserveNavigation = true)
                }
                if (tsSnap.mode == EmbeddedTailscaleManager.Mode.NEEDS_LOGIN) {
                    val loginSummary = when {
                        tsSnap.authUrl.isNotEmpty() -> "${tsStr.loginBtnSummary}\n${tsSnap.authUrl}"
                        tsSnap.error.isNotEmpty() -> "${tsStr.loginBtnSummary}\n${tsSnap.error}"
                        else -> tsStr.loginBtnSummary
                    }
                    addActionRow(
                        title = tsStr.loginBtn,
                        summary = loginSummary,
                    ) {
                        EmbeddedTailscaleManager.startLogin { url ->
                            if (url.isNotEmpty()) {
                                runOnUiThread {
                                    openExternalBrowserUrl(Uri.parse(url))
                                }
                            }
                        }
                    }
                }
                if (tsSnap.mode == EmbeddedTailscaleManager.Mode.RUNNING) {
                    addActionRow(
                        title = tsStr.logoutBtn,
                        summary = tsStr.logoutBtnSummary,
                        destructive = true,
                    ) {
                        EmbeddedTailscaleManager.logout()
                    }
                }
                val curHostTs = currentHost
                val curTokTs = currentToken()
                if (curHostTs != null && !curTokTs.isNullOrEmpty()) {
                    val hTs = lastHostTailscaleStatus
                    val hSummary = when {
                        hTs == null || !hTs.ok -> "..."
                        hTs.mode == "os_tailscale" -> AppI18n.fmt(tsStr.summaryOsActiveFmt, hTs.tailscaleIp)
                        hTs.backendState == "Running" && hTs.tailscaleIp.isNotEmpty() ->
                            AppI18n.fmt(tsStr.summaryConnectedFmt, hTs.tailscaleIp)
                        hTs.backendState == "NeedsLogin" -> tsStr.summaryNeedLogin
                        !hTs.enabled -> tsStr.summaryOff
                        else -> hTs.backendState
                    }
                    addSwitchRow(
                        title = tsStr.hostToggleTitle,
                        summary = hSummary,
                        checked = hTs?.enabled == true,
                        enabled = hTs?.mode != "os_tailscale",
                    ) { next ->
                        scope.launch {
                            val res = withContext(Dispatchers.IO) {
                                Desk2XRProtocol.configureHostTailscale(curHostTs.ip, curHostTs.port, curTokTs, enabled = next)
                            }
                            lastHostTailscaleStatus = res
                            rebuildAppSettingsPage(preserveNavigation = true)
                        }
                    }
                    if (hTs?.enabled == true && hTs.backendState == "NeedsLogin") {
                        addActionRow(
                            title = tsStr.hostLoginBtn,
                            summary = tsStr.loginBtnSummary,
                        ) {
                            scope.launch {
                                val res = withContext(Dispatchers.IO) {
                                    Desk2XRProtocol.configureHostTailscale(curHostTs.ip, curHostTs.port, curTokTs, action = "login")
                                }
                                lastHostTailscaleStatus = res
                                if (res.authUrl.isNotEmpty()) {
                                    openExternalBrowserUrl(Uri.parse(res.authUrl))
                                }
                                rebuildAppSettingsPage(preserveNavigation = true)
                            }
                        }
                    }
                    if (lastHostTailscaleStatus == null) {
                        scope.launch {
                            val st = withContext(Dispatchers.IO) {
                                Desk2XRProtocol.fetchHostTailscaleStatus(curHostTs.ip, curHostTs.port, curTokTs)
                            }
                            lastHostTailscaleStatus = st
                            if (isAppSettingsOpen) rebuildAppSettingsPage(preserveNavigation = true)
                        }
                    }
                }
            }
            if (currentHost != null || lastConnectedIp.isNotEmpty()) {
                val hKey = currentHostKey()
                val hName = currentHost?.name ?: hKey
                val savedProf = HostDisplayProfileStore.load(this@rebuildAppSettingsPage, hKey)
                val savedKbOn = HostDisplayProfileStore.isSavedKbShareEnabled(this@rebuildAppSettingsPage, hKey)
                val autoRestoreOn = HostDisplayProfileStore.isAutoRestoreEnabled(this@rebuildAppSettingsPage, hKey)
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
                        HostDisplayProfileStore.setAutoRestoreEnabled(this@rebuildAppSettingsPage, hKey, next)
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
                            this@rebuildAppSettingsPage,
                            hKey,
                            lastDisplayState?.arOnlyMode ?: false,
                            lastMonitors,
                            explicitKbShare = liveKbHere
                        )
                        Toast.makeText(
                            this@rebuildAppSettingsPage,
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
                        HostDisplayProfileStore.clear(this@rebuildAppSettingsPage, hKey)
                        Toast.makeText(
                            this@rebuildAppSettingsPage,
                            AppI18n.fmt(s.profileClearedToastFmt, hName),
                            Toast.LENGTH_SHORT
                        ).show()
                        rebuildAppSettingsPage(preserveNavigation = true)
                    }
                }
            }
            pane.addSection(s.appSettingsSecClipboard) {
                val hasPerm = ClipboardSyncCoordinator.hasMediaImagePermission(this@rebuildAppSettingsPage)
                val autoSyncPref = ClipboardSyncCoordinator.isAutoScreenshotSyncEnabled(this@rebuildAppSettingsPage)
                addSwitchRow(
                    title = s.xrScreenshotSyncTitle,
                    summary = if (hasPerm) s.xrScreenshotSyncSummaryOn else s.xrScreenshotSyncSummaryNeedPerm,
                    checked = autoSyncPref && hasPerm
                ) { next ->
                    prefs.edit().putBoolean(ClipboardSyncCoordinator.PREF_AUTO_SYNC_SCREENSHOTS, next).apply()
                    if (next) {
                        if (!ClipboardSyncCoordinator.hasMediaImagePermission(this@rebuildAppSettingsPage)) {
                            requestPermissions(arrayOf(ClipboardSyncCoordinator.mediaPermissionName()), 1003)
                        } else {
                            ClipboardSyncCoordinator.ensureScreenshotObserverRegistered(this@rebuildAppSettingsPage)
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
                val ds = AppI18n.discordFeedbackSettings(this@rebuildAppSettingsPage)
                addActionRow(
                    title = ds.joinDiscordBtn,
                    summary = ds.joinDiscordSummary
                ) {
                    openExternalBrowserUrl(Uri.parse(DISCORD_INVITE_URL))
                }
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
                    Toast.makeText(this@rebuildAppSettingsPage, s.feedbackDiagCopiedToast, Toast.LENGTH_SHORT).show()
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
                    val sysCode = AppI18n.detectSystemLangCode(this@rebuildAppSettingsPage)
                    val sysAutoLabel = "${s.langAutoSystem} (${AppI18n.autonymFor(sysCode)})"
                    val currentSaved = AppI18n.getSavedLangPref(this@rebuildAppSettingsPage)
                    sub.addSection(s.selectLanguageTitle) {
                        addRadioRow(
                            title = sysAutoLabel,
                            selected = (currentSaved == "auto")
                        ) {
                            appSettingsPage.popSubPage()
                            savedAppSettingsCatId = appSettingsPage.selectedCategoryId
                            savedAppSettingsSubPageId = null
                            AppI18n.setSavedLangPref(this@rebuildAppSettingsPage, "auto")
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
                                AppI18n.setSavedLangPref(this@rebuildAppSettingsPage, opt.code)
                                applyLanguageInPlace()
                            }
                        }
                    }
                }
            }
            pane.addSection(s.appSettingsSecAbout) {
                val (vName, vCode) = getAppVersionPair()
                addInfoRow(s.versionTitle, "Desk2XR $vName ($vCode)")
                val ds = AppI18n.discordFeedbackSettings(this@rebuildAppSettingsPage)
                addActionRow(
                    title = ds.changelogBtn,
                    summary = ds.changelogSummary
                ) {
                    openExternalBrowserUrl(buildChangelogUri())
                }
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

internal fun LauncherActivity.applyLanguageInPlace() {
    val reopenAppSettings = isAppSettingsOpen
    if (reopenAppSettings && isAppSettingsPageInitialized()) {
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
        if (isInitialSetupOverlayInitialized() && initialSetupOverlay.visibility == View.VISIBLE) {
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
    if (isInitialSetupOverlayInitialized() && initialSetupOverlay.visibility == View.VISIBLE) {
        initialSetupOverlay.refreshState(advanceIfPageCompleted = false)
    }
    lastDisplayState?.let { updateDisplayControlUi(it) }
    val connected = lastConnectedIp.isNotEmpty() && currentHost != null
    updateHostSelectorUi(connected)
    val s = AppI18n.s(this)
    val src = lastSources
    if (src != null && lastConnectedIp.isNotEmpty()) {
        renderSources(lastConnectedIp, src, isFreshSnapshot = false)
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
    if (isInitialSetupOpen && isInitialSetupOverlayInitialized()) {
        initialSetupOverlay.showWizard(savedInitialSetupPage)
    }
}

internal fun LauncherActivity.maybeAutoCheckOlderHostUpdate() {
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

internal fun LauncherActivity.applyLiveHostUpdateStatus(u: HostUpdateStatus, targetKey: String = currentHostKey()) {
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

internal fun LauncherActivity.updateHostUpdateBannerUi() {
    if (!isHostUpdateBannerInitialized()) return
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

internal fun LauncherActivity.updateHostSetupBannerUi() {
    if (!isHostSetupBannerInitialized()) return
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

internal fun LauncherActivity.isConnectedHostArm64(): Boolean =
    hostUpdateStatus.hostArch.equals("arm64", ignoreCase = true)

internal fun LauncherActivity.resurfaceVddSetupBanner() {
    val hk = currentHostKey()
    if (hk.isNotEmpty()) {
        dismissedHostSetupIssues.remove("$hk:vdd_missing")
        dismissedHostSetupIssues.remove("$hk:vdd_outdated")
    }
    updateHostSetupBannerUi()
}

internal fun LauncherActivity.showVddRequiredToast(updateStatusBar: Boolean = false) {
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

internal fun LauncherActivity.showArOnlyVddFallbackDialog() {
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

internal fun LauncherActivity.runRemoteHostSetupAction(action: String) {
    if (action == "reinstall_setup") {
        startRemoteHostUpdate(forceReinstallSetup = true)
        return
    }
    val h = currentHost ?: return
    val tok = currentToken() ?: return
    if (isHostSetupActionBtnInitialized()) {
        hostSetupActionBtn.isEnabled = false
    }
    scope.launch {
        val uiS = AppI18n.s(this@runRemoteHostSetupAction)
        try {
            val res = withContext(Dispatchers.IO) {
                Desk2XRProtocol.triggerHostSetupAction(h.ip, h.port, tok, action)
            }
            if (res.ok) {
                Toast.makeText(this@runRemoteHostSetupAction, uiS.hostSetupActionStartedToast, Toast.LENGTH_LONG).show()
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
                    this@runRemoteHostSetupAction,
                    AppI18n.fmt(uiS.hostSetupActionFailedFmt, res.error),
                    Toast.LENGTH_LONG
                ).show()
            }
        } catch (e: Exception) {
            Toast.makeText(
                this@runRemoteHostSetupAction,
                AppI18n.fmt(uiS.hostSetupActionFailedFmt, e.message ?: ""),
                Toast.LENGTH_LONG
            ).show()
        } finally {
            if (isHostSetupActionBtnInitialized()) {
                hostSetupActionBtn.isEnabled = true
            }
        }
    }
}

internal fun LauncherActivity.installedAppVersionName(): String {
    return try {
        packageManager.getPackageInfo(packageName, 0).versionName ?: ""
    } catch (_: Exception) {
        ""
    }
}

internal fun LauncherActivity.isInstalledFromGooglePlay(): Boolean {
    return try {
        val src = packageManager.getInstallSourceInfo(packageName)
        src.installingPackageName == "com.android.vending" ||
            src.initiatingPackageName == "com.android.vending"
    } catch (_: Throwable) {
        false
    }
}

internal fun LauncherActivity.resolveNewestKnownReleaseVer(): String {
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

internal fun LauncherActivity.refreshAppUpdateAvailability() {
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

internal fun LauncherActivity.fetchGithubLatestReleaseVersion(): String {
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

internal fun LauncherActivity.openPlayStoreForAppUpdate() {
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

internal fun LauncherActivity.openGithubReleasesForAppUpdate() {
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

internal fun LauncherActivity.onAppUpdateActionClicked() {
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

internal fun LauncherActivity.onAppUpdateDismissClicked() {
    if (isInstalledFromGooglePlay()) {
        dismissedPlayUpdateVersionCode = playAvailableUpdateInfo?.availableVersionCode() ?: -1
    } else {
        dismissedAppUpdateVer = resolveNewestKnownReleaseVer()
    }
    updateAppUpdateBannerUi()
}

internal fun LauncherActivity.updateAppUpdateBannerUi() {
    if (!isAppUpdateBannerInitialized()) return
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

internal fun LauncherActivity.checkHostUpdateFromSettings() {
    val h = currentHost ?: return
    val tok = currentToken() ?: return
    scope.launch {
        val uiS = AppI18n.s(this@checkHostUpdateFromSettings)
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
            Toast.makeText(this@checkHostUpdateFromSettings, msg, Toast.LENGTH_SHORT).show()
        } catch (e: Exception) {
            Toast.makeText(
                this@checkHostUpdateFromSettings,
                AppI18n.fmt(uiS.hostUpdateFailedFmt, e.message ?: ""),
                Toast.LENGTH_SHORT
            ).show()
        }
    }
}

internal fun LauncherActivity.startRemoteHostUpdate(forceReinstallSetup: Boolean = false) {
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
        val uiS = AppI18n.s(this@startRemoteHostUpdate)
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
                    this@startRemoteHostUpdate,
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
                        this@startRemoteHostUpdate,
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
                    this@startRemoteHostUpdate,
                    AppI18n.fmt(
                        AppI18n.s(this@startRemoteHostUpdate).hostUpdateDoneToastFmt,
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

private fun palmBarActionLabel(action: PalmBarAction, hs: HandGestureSettingsStrings): String = when (action) {
    PalmBarAction.LAUNCHER_TOGGLE -> hs.palmActLauncher
    PalmBarAction.PRESETS -> hs.palmActPresets
    PalmBarAction.START_MENU -> hs.palmActStartMenu
    PalmBarAction.STASH_ALL_MONITORS -> hs.palmActStashMonitors
    PalmBarAction.SPEAKER_MUTE -> hs.palmActSpeakerMute
    PalmBarAction.VR_TOGGLE -> hs.palmActVrToggle
    PalmBarAction.MIC_MUTE -> hs.palmActMicMute
    PalmBarAction.FOLLOW_TOGGLE -> hs.palmActFollow
    PalmBarAction.HOME_SPACE -> hs.palmActHomeSpace
    PalmBarAction.SOFT_KB -> hs.palmActSoftKb
    PalmBarAction.CONTROL_CENTER -> hs.palmActControlCenter
}

private fun palmBarActionShortHud(action: PalmBarAction, hs: HandGestureSettingsStrings): String = when (action) {
    PalmBarAction.LAUNCHER_TOGGLE -> hs.palmHudHome
    PalmBarAction.PRESETS -> hs.palmHudPresets
    PalmBarAction.START_MENU -> hs.palmHudStart
    PalmBarAction.STASH_ALL_MONITORS -> hs.palmHudStashMonitors
    PalmBarAction.SPEAKER_MUTE -> hs.palmHudMute
    PalmBarAction.VR_TOGGLE -> hs.palmHudEnterVr
    PalmBarAction.MIC_MUTE -> hs.palmHudMicOff
    PalmBarAction.FOLLOW_TOGGLE -> hs.palmHudFollow
    PalmBarAction.HOME_SPACE -> hs.palmHudHomeSpace
    PalmBarAction.SOFT_KB -> hs.palmHudKeyboard
    PalmBarAction.CONTROL_CENTER -> hs.palmHudControlCenter
}

private fun formatPalmBarSummary(layout: PalmBarLayout, hs: HandGestureSettingsStrings): String =
    layout.slots.mapIndexed { idx, act ->
        val name = palmBarActionShortHud(act, hs)
        if (idx == layout.centerIndex) "[$name]" else name
    }.joinToString(" • ")

internal fun LauncherActivity.buildPalmBarCustomizeSubPage(
    sub: SettingsTwoPaneView.SettingsPaneBuilder,
    hs: HandGestureSettingsStrings,
) {
    val act = this
    val layout = MonitorControlPrefs.getFullSpacePalmBarLayout(act)
    val saveAndRefresh: (PalmBarLayout) -> Unit = { next ->
        MonitorControlPrefs.setFullSpacePalmBarLayout(act, next)
        FullSpaceSessionController.refreshPalmGesturePrefs(act)
        act.rebuildAppSettingsPage(preserveNavigation = true)
    }

    fun makeMiniBtn(label: String, enabled: Boolean, highlight: Boolean = false, onClick: () -> Unit): TextView {
        val bgHex = when {
            !enabled -> "#191B1F"
            highlight -> MonochromeTokens.ACCENT_LIGHT
            else -> MonochromeTokens.SURFACE_CONTAINER_HIGH
        }
        val fgHex = when {
            !enabled -> MonochromeTokens.TEXT_DISABLED
            highlight -> MonochromeTokens.ON_ACCENT_DARK
            else -> MonochromeTokens.TEXT_PRIMARY
        }
        return TextView(act).apply {
            text = label
            textSize = 12.5f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            setTextColor(Color.parseColor(fgHex))
            gravity = Gravity.CENTER
            minWidth = dp(40)
            setPadding(dp(10), dp(7), dp(10), dp(7))
            background = GradientDrawable().apply {
                setColor(Color.parseColor(bgHex))
                cornerRadius = dp(10).toFloat()
                if (!highlight) {
                    setStroke(dp(1), Color.parseColor(MonochromeTokens.BORDER_SUBTLE))
                }
            }
            isClickable = enabled
            isFocusable = enabled
            alpha = if (enabled) 1.0f else 0.45f
            if (enabled) setOnClickListener { onClick() }
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT,
            ).apply {
                leftMargin = dp(6)
            }
        }
    }

    sub.addDescription(hs.palmBarCustomizeDesc)

    // Visual preview row of the active bar
    sub.addSection {
        val scroll = HorizontalScrollView(act).apply {
            isHorizontalScrollBarEnabled = false
            setPadding(dp(16), dp(14), dp(16), dp(14))
        }
        val row = LinearLayout(act).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        layout.slots.forEachIndexed { idx, slot ->
            val isCenter = idx == layout.centerIndex
            val chip = TextView(act).apply {
                text = palmBarActionShortHud(slot, hs)
                textSize = 12.5f
                typeface = if (isCenter) Typeface.create("sans-serif-medium", Typeface.NORMAL) else Typeface.DEFAULT
                setTextColor(Color.parseColor(if (isCenter) MonochromeTokens.ON_ACCENT_DARK else MonochromeTokens.TEXT_PRIMARY))
                gravity = Gravity.CENTER
                setPadding(dp(12), dp(8), dp(12), dp(8))
                background = GradientDrawable().apply {
                    setColor(Color.parseColor(if (isCenter) MonochromeTokens.ACCENT_LIGHT else MonochromeTokens.SURFACE_CONTAINER_HIGH))
                    cornerRadius = dp(999).toFloat()
                    if (!isCenter) {
                        setStroke(dp(1), Color.parseColor(MonochromeTokens.BORDER_SUBTLE))
                    }
                }
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                ).apply {
                    if (idx > 0) leftMargin = dp(6)
                }
            }
            row.addView(chip)
        }
        scroll.addView(row)
        addCustomView(scroll)
    }

    // Active buttons editor
    sub.addSection(hs.palmBarSecActive) {
        layout.slots.forEachIndexed { idx, action ->
            val isCenter = idx == layout.centerIndex
            val offset = idx - layout.centerIndex
            val badgeText = when {
                isCenter -> hs.palmBarCenterBadge
                offset < 0 -> AppI18n.fmt(hs.palmBarLeftBadgeFmt, -offset)
                else -> AppI18n.fmt(hs.palmBarRightBadgeFmt, offset)
            }
            val row = LinearLayout(act).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                minimumHeight = dp(58)
                setPadding(dp(18), dp(10), dp(16), dp(10))
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                )
            }
            val badge = TextView(act).apply {
                text = badgeText
                textSize = 11.5f
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                setTextColor(Color.parseColor(if (isCenter) MonochromeTokens.ON_ACCENT_DARK else MonochromeTokens.TEXT_SECONDARY))
                gravity = Gravity.CENTER
                minWidth = dp(44)
                setPadding(dp(8), dp(4), dp(8), dp(4))
                background = GradientDrawable().apply {
                    setColor(Color.parseColor(if (isCenter) MonochromeTokens.ACCENT_LIGHT else MonochromeTokens.SURFACE_CONTAINER_HIGH))
                    cornerRadius = dp(8).toFloat()
                }
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                ).apply {
                    rightMargin = dp(12)
                }
            }
            val titleTv = TextView(act).apply {
                text = palmBarActionLabel(action, hs)
                textSize = 15f
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
            row.addView(badge)
            row.addView(titleTv)

            // Move left
            row.addView(makeMiniBtn("←", enabled = idx > 0) {
                val list = layout.slots.toMutableList()
                val tmp = list[idx - 1]
                list[idx - 1] = list[idx]
                list[idx] = tmp
                val nextCenter = when (layout.centerIndex) {
                    idx -> idx - 1
                    idx - 1 -> idx
                    else -> layout.centerIndex
                }
                saveAndRefresh(PalmBarLayout.sanitize(list, nextCenter))
            })

            // Move right
            row.addView(makeMiniBtn("→", enabled = idx < layout.slots.lastIndex) {
                val list = layout.slots.toMutableList()
                val tmp = list[idx + 1]
                list[idx + 1] = list[idx]
                list[idx] = tmp
                val nextCenter = when (layout.centerIndex) {
                    idx -> idx + 1
                    idx + 1 -> idx
                    else -> layout.centerIndex
                }
                saveAndRefresh(PalmBarLayout.sanitize(list, nextCenter))
            })

            // Set as center anchor (only if wings stay within MAX_WING)
            val canSetCenter = !isCenter &&
                idx <= PalmBarLayout.MAX_WING &&
                (layout.slots.lastIndex - idx) <= PalmBarLayout.MAX_WING
            row.addView(makeMiniBtn(hs.palmBarSetCenterBtn, enabled = canSetCenter, highlight = isCenter) {
                saveAndRefresh(PalmBarLayout.sanitize(layout.slots, idx))
            })

            // Remove (keep at least 1 button)
            val canRemove = layout.slots.size > 1
            row.addView(makeMiniBtn("×", enabled = canRemove) {
                val list = layout.slots.toMutableList()
                list.removeAt(idx)
                val nextCenter = when {
                    idx < layout.centerIndex -> layout.centerIndex - 1
                    idx == layout.centerIndex -> layout.centerIndex.coerceIn(0, list.lastIndex)
                    else -> layout.centerIndex
                }
                saveAndRefresh(PalmBarLayout.sanitize(list, nextCenter))
            })

            addCustomView(row)
        }
    }

    // Available actions to add
    val unused = PalmBarAction.entries.filter { it !in layout.slots && it != PalmBarAction.VR_TOGGLE }
    sub.addSection(hs.palmBarSecAvailable) {
        if (unused.isEmpty()) {
            addStaticRow(hs.palmBarAllAdded, null)
        } else {
            val canAddLeft = layout.leftCount < PalmBarLayout.MAX_WING
            val canAddRight = layout.rightCount < PalmBarLayout.MAX_WING
            for (action in unused) {
                val row = LinearLayout(act).apply {
                    orientation = LinearLayout.HORIZONTAL
                    gravity = Gravity.CENTER_VERTICAL
                    minimumHeight = dp(56)
                    setPadding(dp(20), dp(10), dp(16), dp(10))
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT,
                    )
                }
                val titleTv = TextView(act).apply {
                    text = palmBarActionLabel(action, hs)
                    textSize = 15f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
                    maxLines = 1
                    ellipsize = TextUtils.TruncateAt.END
                    layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
                }
                row.addView(titleTv)
                row.addView(makeMiniBtn(hs.palmBarAddLeftBtn, enabled = canAddLeft) {
                    val list = listOf(action) + layout.slots
                    saveAndRefresh(PalmBarLayout.sanitize(list, layout.centerIndex + 1))
                })
                row.addView(makeMiniBtn(hs.palmBarAddRightBtn, enabled = canAddRight) {
                    val list = layout.slots + action
                    saveAndRefresh(PalmBarLayout.sanitize(list, layout.centerIndex))
                })
                addCustomView(row)
            }
        }
    }

    // Reset row
    sub.addSection {
        addActionRow(
            title = hs.palmBarResetTitle,
            summary = hs.palmBarResetSummary,
        ) {
            saveAndRefresh(PalmBarLayout.DEFAULT)
        }
    }
}


