package com.k_root.desk2xr

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.os.Handler
import android.os.Looper
import android.view.View
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity

/**
 * Shared coordinator and two-pane translucent Android-Settings controller for per-monitor settings.
 * Renders as a full-window ~7% translucent Two-Pane Settings UI over either the live StreamWindowActivity
 * or the dimmed thumbnail preview in LauncherActivity, with in-pane sub-page navigation.
 */
object MonitorSettingsCoordinator {
    data class SessionSnapshot(
        val ip: String = "",
        val port: Int = Desk2XRProtocol.DEFAULT_TCP_PORT,
        val token: String = "",
        val hostKey: String = "",
        val hostName: String = "",
        val arOnlyMode: Boolean = false,
        val virtualCount: Int = 0,
        val selectedFps: Int = 72,
        val selectedBitrateMbps: Int = 50,
        val selectedCodec: String = "hevc10",
        val monitors: List<MonitorItem> = emptyList(),
    )

    private val mainHandler = Handler(Looper.getMainLooper())

    @Volatile
    var activeMonitorId: String? = null
        private set

    @Volatile
    var activeHostKey: String? = null
        private set

    @Volatile
    var snapshot: SessionSnapshot = SessionSnapshot()
        private set

    @Volatile
    var onActiveMonitorChanged: ((String?) -> Unit)? = null

    @Volatile
    var onRequestOpenDisplay: ((MonitorItem) -> Unit)? = null

    @Volatile
    var onRequestOpenWindow: ((String) -> Unit)? = null

    @Volatile
    var onRequestDeleteVirtual: ((String) -> Unit)? = null

    @Volatile
    var onStatusMessage: ((String) -> Unit)? = null

    fun updateSession(newSnapshot: SessionSnapshot) {
        snapshot = newSnapshot
    }

    fun setActiveMonitor(monitorId: String?, hostKey: String = snapshot.hostKey) {
        val normHost = if (monitorId == null) null else hostKey
        if (activeMonitorId == monitorId && activeHostKey == normHost) return
        activeMonitorId = monitorId
        activeHostKey = normHost
        val cb = onActiveMonitorChanged ?: return
        mainHandler.post { cb.invoke(if (normHost == snapshot.hostKey) monitorId else null) }
    }

    fun clearIfMatches(monitorId: String, hostKey: String = "") {
        if (activeMonitorId == monitorId && (hostKey.isEmpty() || activeHostKey.isNullOrEmpty() || activeHostKey == hostKey)) {
            setActiveMonitor(null)
        }
    }

    fun closeEverywhere(onCloseLauncher: (() -> Unit)? = null) {
        setActiveMonitor(null)
        StreamWindowRegistry.closeAllSettingsOverlays()
        onCloseLauncher?.invoke()
    }

    fun postStatus(msg: String) {
        val cb = onStatusMessage ?: return
        mainHandler.post { cb.invoke(msg) }
    }
}

class MonitorSettingsPageController(
    private val activity: AppCompatActivity,
    private val onRequestClose: () -> Unit,
) {
    companion object {
        const val PRESET_STAGE_ID = "__DEFAULT_VIRTUAL_PRESET__"
    }

    private val pageView = SettingsTwoPaneView(activity, translucent = true, onExit = onRequestClose)
    val rootView: View = pageView.rootLayout

    private fun SettingsTwoPaneView.PreferenceCardBuilder.addVirtualDisplayModeControls(
        s: AppStrings,
        curW: Int,
        curH: Int,
        curHz: Int,
        curDpi: Int,
        onApplyResolution: (newW: Int, newH: Int, newHz: Int) -> Unit,
        onApplyDpi: (newDpi: Int) -> Unit,
    ) {
        val sel = VirtualResolutionMatrix.infer(curW, curH)
        val visibleTiers = VirtualResTier.entries.distinctBy { tier ->
            VirtualResolutionMatrix.resolveDimensions(tier, sel.aspect, sel.portrait)
        }
        addExpandableChoiceRow(
            id = "res_tier",
            title = s.monitorResTierRowTitle,
            summary = "${VirtualResolutionMatrix.labelForTier(sel.tier, s)}  •  ${curW} × ${curH}",
            choices = visibleTiers.map { tier ->
                val (tw, th) = VirtualResolutionMatrix.resolveDimensions(tier, sel.aspect, sel.portrait)
                ExpandableChoiceItem(
                    title = VirtualResolutionMatrix.labelForTier(tier, s),
                    summary = "$tw × $th",
                    selected = (tier == sel.tier || (sel.exactMatch && tw == curW && th == curH))
                ) {
                    onApplyResolution(tw, th, curHz)
                }
            }
        )
        addExpandableChoiceRow(
            id = "res_aspect",
            title = s.monitorAspectRatioRowTitle,
            summary = VirtualResolutionMatrix.labelForAspect(sel.aspect, sel.portrait, s),
            choices = VirtualAspectRatio.entries.map { ar ->
                val effPortrait = if (ar == VirtualAspectRatio.AR_32_9) false else sel.portrait
                val (aw, ah) = VirtualResolutionMatrix.resolveDimensions(sel.tier, ar, effPortrait)
                ExpandableChoiceItem(
                    title = VirtualResolutionMatrix.labelForAspect(ar, effPortrait, s),
                    summary = "$aw × $ah",
                    selected = (ar == sel.aspect)
                ) {
                    onApplyResolution(aw, ah, curHz)
                }
            }
        )
        if (sel.aspect != VirtualAspectRatio.AR_32_9) {
            addSwitchRow(
                title = s.monitorPortraitTitle,
                summary = AppI18n.fmt(s.monitorPortraitSummaryFmt, curW, curH),
                checked = sel.portrait
            ) { nextPortrait ->
                val (pw, ph) = VirtualResolutionMatrix.resolveDimensions(sel.tier, sel.aspect, nextPortrait)
                onApplyResolution(pw, ph, curHz)
            }
        }
        val hzChoices = listOf(
            72 to s.hz72Recommended,
            60 to "60 Hz",
        )
        addExpandableChoiceRow(
            id = "res_hz",
            title = s.monitorRefreshRateRowTitle,
            summary = "${curHz} Hz",
            choices = hzChoices.map { (hzVal, label) ->
                ExpandableChoiceItem(
                    title = label,
                    selected = (hzVal == curHz)
                ) {
                    onApplyResolution(curW, curH, hzVal)
                }
            }
        )
        val dpiOptions = listOf(
            100 to s.dpi100Game,
            125 to "125%",
            150 to "150%",
            175 to "175%",
            200 to s.dpi200Crisp,
        )
        addExpandableChoiceRow(
            id = "monitor_dpi",
            title = s.monitorDpiRowTitle,
            summary = "${curDpi}%",
            choices = dpiOptions.map { (dpiVal, label) ->
                ExpandableChoiceItem(
                    title = label,
                    selected = (dpiVal == curDpi)
                ) {
                    onApplyDpi(dpiVal)
                }
            }
        )
    }

    fun bindDefaultVirtualPreset(
        resetScroll: Boolean = true,
        onPresetChanged: (() -> Unit)? = null,
    ) {
        val preset = MonitorControlPrefs.getDefaultVirtualPreset(activity)
        val s = AppI18n.s(activity)
        pageView.setHeader(
            s.defaultVirtSettingsTitle,
            "${preset.width}x${preset.height} @ ${preset.hz}Hz • ${preset.dpi}%"
        )

        fun updatePreset(next: MonitorControlPrefs.DefaultVirtualPreset) {
            MonitorControlPrefs.saveDefaultVirtualPreset(activity, next)
            onPresetChanged?.invoke()
            bindDefaultVirtualPreset(resetScroll = false, onPresetChanged = onPresetChanged)
        }

        val categories = listOf(
            SettingsTwoPaneView.CategorySpec(
                id = "display",
                icon = SettingsIcon.DISPLAY,
                title = s.monitorCatDisplay,
                summary = "${preset.width}x${preset.height} • ${preset.dpi}%"
            ) { pane ->
                pane.addDescription(s.defaultVirtPresetDesc)
                pane.addSection(s.monitorSecDisplayConfig) {
                    addVirtualDisplayModeControls(
                        s = s,
                        curW = preset.width,
                        curH = preset.height,
                        curHz = preset.hz,
                        curDpi = preset.dpi,
                        onApplyResolution = { newW, newH, newHz ->
                            updatePreset(preset.copy(width = newW, height = newH, hz = newHz))
                        },
                        onApplyDpi = { newDpi ->
                            updatePreset(preset.copy(dpi = newDpi))
                        }
                    )
                    addSwitchRow(
                        title = if (preset.aspectLocked) s.aspectLockOn else s.aspectLockOff,
                        summary = s.monitorAspectLockSummary,
                        checked = preset.aspectLocked
                    ) { next ->
                        updatePreset(preset.copy(aspectLocked = next))
                    }
                }
            },
            SettingsTwoPaneView.CategorySpec(
                id = "input",
                icon = SettingsIcon.INPUT,
                title = s.monitorCatInput,
                summary = if (!preset.touchEnabled) {
                    s.screenCtrlOff
                } else if (preset.preferTouchMode) {
                    s.monitorInputModeTouchLabel
                } else {
                    s.monitorInputModeMouseLabel
                }
            ) { pane ->
                pane.addDescription(s.defaultVirtPresetDesc)
                pane.addSection(s.monitorSecPointer) {
                    addSwitchRow(
                        title = s.monitorTouchEnableTitle,
                        summary = s.monitorTouchEnableSummary,
                        checked = preset.touchEnabled
                    ) { next ->
                        updatePreset(preset.copy(touchEnabled = next))
                    }
                    addExpandableChoiceRow(
                        id = "input_mode",
                        title = s.monitorInputModeTitle,
                        summary = if (preset.preferTouchMode) s.monitorInputModeTouchLabel else s.monitorInputModeMouseLabel,
                        choices = listOf(
                            ExpandableChoiceItem(
                                title = s.monitorInputModeTouchLabel,
                                selected = preset.preferTouchMode
                            ) {
                                updatePreset(preset.copy(preferTouchMode = true))
                            },
                            ExpandableChoiceItem(
                                title = s.monitorInputModeMouseLabel,
                                selected = !preset.preferTouchMode
                            ) {
                                updatePreset(preset.copy(preferTouchMode = false))
                            }
                        )
                    )
                }
            }
        )

        pageView.setCategories(
            list = categories,
            initialCategoryId = if (resetScroll) "display" else null,
            preserveNavigation = !resetScroll
        )
    }

    fun handleBackPressed(): Boolean = pageView.handleBackPressed()

    fun updateHeaderStatsOnly(
        monitor: MonitorItem,
        liveAct: StreamPanelSession?,
        isOpen: Boolean,
        hostName: String = "",
        sourceType: String = liveAct?.sourceTypeForRegistry() ?: "monitor",
    ) {
        val s = AppI18n.s(activity)
        val isWindow = (sourceType == "window")
        val baseSub = if (isWindow) {
            "${monitor.width}×${monitor.height}"
        } else {
            "${monitor.width}x${monitor.height} @ ${monitor.refreshHz}Hz"
        }
        val sub = when {
            liveAct != null -> "$baseSub  •  ${liveAct.latestStatsLine}"
            isOpen -> "$baseSub  •  ${s.gearStarting}"
            else -> baseSub
        }
        val itemLabel = if (isWindow) monitor.name.ifEmpty { monitor.id } else monitor.id
        val titleText = if (hostName.isNotEmpty()) "$hostName • $itemLabel" else itemLabel
        pageView.setHeader(titleText, sub)
    }

    fun bind(
        monitor: MonitorItem,
        liveAct: StreamPanelSession?,
        resetScroll: Boolean = true,
        explicitSession: MonitorSettingsCoordinator.SessionSnapshot? = null,
        sourceType: String = liveAct?.sourceTypeForRegistry() ?: "monitor",
    ) {
        val snap = explicitSession ?: liveAct?.buildHostSessionSnapshot(monitor) ?: MonitorSettingsCoordinator.snapshot
        val ip = snap.ip
        val port = snap.port
        val token = snap.token
        val hostKey = snap.hostKey.ifEmpty { ip }
        val hostName = snap.hostName
        val isWindow = (sourceType == "window")
        val uri = StreamWindowRegistry.buildUri(hostKey, sourceType, monitor.id)
        val activeStreamAct = liveAct ?: StreamWindowRegistry.getActivity(uri)
        val isOpen = activeStreamAct != null || StreamWindowRegistry.isOpen(activity, uri)
        val s = AppI18n.s(activity)

        updateHeaderStatsOnly(monitor, activeStreamAct, isOpen, hostName, sourceType)

        val touchOn = activeStreamAct?.isTouchEnabled() ?: MonitorControlPrefs.isTouchEnabled(activity, sourceType, monitor.id, hostKey)
        val preferTouch = activeStreamAct?.isPreferTouchModeNow() ?: MonitorControlPrefs.isPreferTouchMode(activity, sourceType, monitor.id, hostKey)
        val aspectLocked = activeStreamAct?.isAspectLockedNow() ?: MonitorControlPrefs.isAspectLocked(activity, sourceType, monitor.id, hostKey)
        val rightArmed = activeStreamAct?.isRightClickArmedNow() ?: false

        val categories = ArrayList<SettingsTwoPaneView.CategorySpec>(3)

        // Category 1: Display
        categories.add(
            SettingsTwoPaneView.CategorySpec(
                id = "display",
                icon = SettingsIcon.DISPLAY,
                title = s.monitorCatDisplay,
                summary = if (isWindow) {
                    "${monitor.width}×${monitor.height}"
                } else {
                    "${monitor.width}x${monitor.height} • ${monitor.dpiPercent}%"
                }
            ) { pane ->
                if (!isWindow || isOpen || MonitorSettingsCoordinator.onRequestOpenWindow != null) {
                    pane.addMasterSwitchBar(s.monitorMasterSwitchTitle, isOpen) { targetOpen ->
                        if (!targetOpen && isOpen) {
                            onRequestClose()
                            StreamWindowRegistry.close(activity, uri)
                        } else if (targetOpen && !isOpen && ip.isNotEmpty()) {
                            onRequestClose()
                            if (isWindow) {
                                MonitorSettingsCoordinator.onRequestOpenWindow?.invoke(monitor.id)
                            } else {
                                MonitorSettingsCoordinator.onRequestOpenDisplay?.invoke(monitor)
                            }
                        }
                    }
                }
                pane.addSection(s.monitorSecDisplayConfig) {
                    if (!isWindow && monitor.isVirtual && ip.isNotEmpty() && token.isNotEmpty()) {
                        addVirtualDisplayModeControls(
                            s = s,
                            curW = monitor.width,
                            curH = monitor.height,
                            curHz = monitor.refreshHz,
                            curDpi = monitor.dpiPercent,
                            onApplyResolution = { newW, newH, newHz ->
                                if (newW != monitor.width || newH != monitor.height) {
                                    (liveAct ?: StreamWindowRegistry.getActivity(uri))?.notifyExplicitResolutionRequested(newW, newH)
                                }
                                val keepDpi = if (monitor.dpiPercent in 100..300) monitor.dpiPercent else 0
                                val nextMonitor = monitor.copy(
                                    width = newW,
                                    height = newH,
                                    refreshHz = newHz
                                )
                                bind(nextMonitor, liveAct, resetScroll = false, explicitSession = snap, sourceType = sourceType)
                                applyVirtualResolution(
                                    ip, port, token, hostKey, monitor,
                                    DisplayModeOption(newW, newH, newHz, "${newW}x${newH}@${newHz}Hz", keepDpi),
                                    liveAct, snap
                                )
                            },
                            onApplyDpi = { newDpi ->
                                val nextMonitor = monitor.copy(dpiPercent = newDpi)
                                bind(nextMonitor, liveAct, resetScroll = false, explicitSession = snap, sourceType = sourceType)
                                applyVirtualDpi(ip, port, token, hostKey, monitor, newDpi, liveAct, snap)
                            }
                        )
                    }
                    addSwitchRow(
                        title = if (aspectLocked) s.aspectLockOn else s.aspectLockOff,
                        summary = s.monitorAspectLockSummary,
                        checked = aspectLocked
                    ) { next ->
                        MonitorControlPrefs.setAspectLocked(activity, sourceType, monitor.id, next, hostKey)
                        if (!isWindow && monitor.isVirtual) {
                            HostDisplayProfileStore.updateVirtualMonitorInputPrefs(activity, hostKey, monitor.id)
                        }
                        (liveAct ?: StreamWindowRegistry.getActivity(uri))?.setAspectLockedFromControl(next)
                            ?: bind(monitor, null, resetScroll = false, explicitSession = snap, sourceType = sourceType)
                    }
                    addActionRow(
                        title = s.native1To1Size,
                        summary = s.monitorNativeSizeSummary,
                        enabled = activeStreamAct != null
                    ) {
                        val streamAct = liveAct ?: StreamWindowRegistry.getActivity(uri)
                        if (streamAct == null) {
                            Toast.makeText(activity, s.turnDisplayOnFirstToast, Toast.LENGTH_SHORT).show()
                        } else {
                            streamAct.applyNative1To1FromControl()
                        }
                    }
                    val spatialOn = if (isWindow) {
                        FullSpaceSessionController.isAppWindowSpatialAudioEnabled(hostKey, monitor.id, activity)
                    } else {
                        FullSpaceSessionController.isHostSpatialAudioEnabled(hostKey, activity)
                    }
                    addSwitchRow(
                        title = if (isWindow) s.monitorSpatialAudioAppTitle else s.monitorSpatialAudioHostTitle,
                        summary = if (isWindow) s.monitorSpatialAudioAppSummary else s.monitorSpatialAudioHostSummary,
                        checked = spatialOn
                    ) { next ->
                        if (isWindow) {
                            FullSpaceSessionController.setAppWindowSpatialAudioEnabled(hostKey, monitor.id, next, activity)
                        } else {
                            FullSpaceSessionController.setHostSpatialAudioEnabled(hostKey, next, activity)
                        }
                        bind(monitor, liveAct, resetScroll = false, explicitSession = snap, sourceType = sourceType)
                    }
                }
                if (!isWindow && monitor.isVirtual && ip.isNotEmpty() && token.isNotEmpty()) {
                    val cannotDeleteLast = snap.arOnlyMode && snap.virtualCount <= 1
                    pane.addSection(s.monitorCatManage) {
                        addActionRow(
                            title = s.deleteVirtualMonitorBtn,
                            summary = if (cannotDeleteLast) s.cannotDeleteLastArOnlyToast else s.deleteVirtualSummary,
                            destructive = true,
                            enabled = !cannotDeleteLast
                        ) {
                            if (cannotDeleteLast) {
                                Toast.makeText(activity, s.cannotDeleteLastArOnlyToast, Toast.LENGTH_SHORT).show()
                                return@addActionRow
                            }
                            onRequestClose()
                            if (MonitorSettingsCoordinator.snapshot.hostKey == hostKey &&
                                MonitorSettingsCoordinator.onRequestDeleteVirtual != null
                            ) {
                                MonitorSettingsCoordinator.onRequestDeleteVirtual?.invoke(monitor.id)
                            } else {
                                deleteVirtualMonitorFallback(ip, port, token, hostKey, monitor.id)
                            }
                        }
                    }
                }
            }
        )

        // Category 2: Input & Control
        categories.add(
            SettingsTwoPaneView.CategorySpec(
                id = "input",
                icon = SettingsIcon.INPUT,
                title = s.monitorCatInput,
                summary = if (!touchOn) s.screenCtrlOff else if (preferTouch) s.monitorInputModeTouchLabel else s.monitorInputModeMouseLabel
            ) { pane ->
                pane.addSection(s.monitorSecPointer) {
                    addSwitchRow(
                        title = s.monitorTouchEnableTitle,
                        summary = s.monitorTouchEnableSummary,
                        checked = touchOn
                    ) { next ->
                        MonitorControlPrefs.setTouchEnabled(activity, sourceType, monitor.id, next, hostKey)
                        if (!isWindow && monitor.isVirtual) {
                            HostDisplayProfileStore.updateVirtualMonitorInputPrefs(activity, hostKey, monitor.id)
                        }
                        (liveAct ?: StreamWindowRegistry.getActivity(uri))?.setTouchEnabledFromControl(next)
                            ?: bind(monitor, null, resetScroll = false, explicitSession = snap, sourceType = sourceType)
                    }
                    addExpandableChoiceRow(
                        id = "input_mode",
                        title = s.monitorInputModeTitle,
                        summary = if (preferTouch) s.monitorInputModeTouchLabel else s.monitorInputModeMouseLabel,
                        choices = listOf(
                            ExpandableChoiceItem(
                                title = s.monitorInputModeTouchLabel,
                                selected = preferTouch
                            ) {
                                MonitorControlPrefs.setPreferTouchMode(activity, sourceType, monitor.id, true, hostKey)
                                if (!isWindow && monitor.isVirtual) {
                                    HostDisplayProfileStore.updateVirtualMonitorInputPrefs(activity, hostKey, monitor.id)
                                }
                                (liveAct ?: StreamWindowRegistry.getActivity(uri))?.setPreferTouchModeFromControl(true)
                                    ?: bind(monitor, null, resetScroll = false, explicitSession = snap, sourceType = sourceType)
                            },
                            ExpandableChoiceItem(
                                title = s.monitorInputModeMouseLabel,
                                selected = !preferTouch
                            ) {
                                MonitorControlPrefs.setPreferTouchMode(activity, sourceType, monitor.id, false, hostKey)
                                if (!isWindow && monitor.isVirtual) {
                                    HostDisplayProfileStore.updateVirtualMonitorInputPrefs(activity, hostKey, monitor.id)
                                }
                                (liveAct ?: StreamWindowRegistry.getActivity(uri))?.setPreferTouchModeFromControl(false)
                                    ?: bind(monitor, null, resetScroll = false, explicitSession = snap, sourceType = sourceType)
                            }
                        )
                    )
                    addSwitchRow(
                        title = s.monitorRightClickTitle,
                        summary = s.monitorRightClickSummary,
                        checked = rightArmed,
                        enabled = activeStreamAct != null
                    ) { next ->
                        val streamAct = liveAct ?: StreamWindowRegistry.getActivity(uri)
                        if (streamAct == null) {
                            Toast.makeText(activity, s.turnDisplayOnFirstToast, Toast.LENGTH_SHORT).show()
                        } else {
                            streamAct.setRightClickArmedFromControl(next)
                            bind(monitor, liveAct, resetScroll = false, explicitSession = snap, sourceType = sourceType)
                        }
                    }
                    if (PcKeyboardBridge.isRunning || XrDeveloperModeHelper.isDeveloperOptionsEnabled(activity)) {
                        addSliderRow(
                            title = s.pcKbMouseSpeedTitle,
                            value = PcKeyboardBridge.getMouseSpeedPct(activity),
                            minValue = 25,
                            maxValue = 300,
                            stepValue = 5,
                            referenceValue = 100,
                        ) { pct, persist ->
                            val liveWheel = PcKeyboardBridge.getWheelSpeedPct(activity)
                            PcKeyboardBridge.setSensitivityPrefs(activity, pct, liveWheel, persist = persist)
                        }
                        addSliderRow(
                            title = s.pcKbWheelSpeedTitle,
                            value = PcKeyboardBridge.getWheelSpeedPct(activity),
                            minValue = 25,
                            maxValue = 250,
                            stepValue = 5,
                            referenceValue = 100,
                        ) { pct, persist ->
                            val liveMouse = PcKeyboardBridge.getMouseSpeedPct(activity)
                            PcKeyboardBridge.setSensitivityPrefs(activity, liveMouse, pct, persist = persist)
                        }
                    }
                }
                pane.addSection(s.monitorSecKeyboard) {
                    val quickDeckOn = MonitorControlPrefs.isQuickDeckEnabled(activity, sourceType, monitor.id, hostKey)
                    addSwitchRow(
                        title = s.monitorQuickDeckTitle,
                        summary = s.monitorQuickDeckSummary,
                        checked = quickDeckOn,
                        enabled = activeStreamAct != null
                    ) { next ->
                        MonitorControlPrefs.setQuickDeckEnabled(activity, sourceType, monitor.id, next, hostKey)
                        val streamAct = liveAct ?: StreamWindowRegistry.getActivity(uri)
                        streamAct?.setQuickDeckEnabledFromControl(next)
                            ?: bind(monitor, null, resetScroll = false, explicitSession = snap, sourceType = sourceType)
                    }
                    addActionRow(
                        title = s.softKbBtn,
                        summary = s.monitorSoftKbSummary,
                        enabled = activeStreamAct != null
                    ) {
                        val streamAct = liveAct ?: StreamWindowRegistry.getActivity(uri)
                        if (streamAct == null) {
                            Toast.makeText(activity, s.turnDisplayOnFirstToast, Toast.LENGTH_SHORT).show()
                        } else {
                            onRequestClose()
                            streamAct.openSoftKeyboardFromControl()
                        }
                    }
                }
            }
        )

        // Category 3: Windows & Tools
        categories.add(
            SettingsTwoPaneView.CategorySpec(
                id = "tools",
                icon = SettingsIcon.TOOLS,
                title = s.monitorCatTools,
                summary = if (isWindow) s.resyncBtn else s.fitOverflowWindowsBtn
            ) { pane ->
                pane.addSection(s.monitorSecUtilities) {
                    if (!isWindow && ip.isNotEmpty() && token.isNotEmpty()) {
                        addActionRow(
                            title = s.fitOverflowWindowsBtn,
                            summary = s.monitorFitWindowsSummary
                        ) {
                            triggerFitMonitorWindows(ip, port, token, monitor)
                        }
                    }
                    addActionRow(
                        title = s.resyncBtn,
                        summary = s.monitorResyncSummary,
                        enabled = activeStreamAct != null
                    ) {
                        val streamAct = liveAct ?: StreamWindowRegistry.getActivity(uri)
                        if (streamAct == null) {
                            Toast.makeText(activity, s.turnDisplayOnFirstToast, Toast.LENGTH_SHORT).show()
                        } else {
                            streamAct.requestIdrFromControl()
                        }
                    }
                    if (ip.isNotEmpty() && token.isNotEmpty()) {
                        addActionRow(
                            title = s.monitorLockPcTitle,
                            summary = s.monitorLockPcSummary,
                            enabled = true
                        ) {
                            val targetName = hostName.ifEmpty { ip }
                            Thread {
                                val res = Desk2XRProtocol.lockHostWorkstation(ip, port, token)
                                activity.runOnUiThread {
                                    val st = AppI18n.s(activity)
                                    val msg = when (res) {
                                        Desk2XRProtocol.LockPcResult.OK -> AppI18n.fmt(st.pcLockedToastFmt, targetName)
                                        Desk2XRProtocol.LockPcResult.UNSUPPORTED_HOST -> st.pcLockNeedHostUpdateToast
                                        Desk2XRProtocol.LockPcResult.FAILED -> AppI18n.fmt(st.pcLockFailedToastFmt, targetName)
                                    }
                                    Toast.makeText(activity, msg, Toast.LENGTH_SHORT).show()
                                }
                            }.start()
                        }
                    }
                }
            }
        )

        pageView.setCategories(
            list = categories,
            initialCategoryId = if (resetScroll) "display" else null,
            preserveNavigation = !resetScroll
        )
    }

    private fun applyVirtualResolution(
        ip: String,
        port: Int,
        token: String,
        hostKey: String,
        monitor: MonitorItem,
        opt: DisplayModeOption,
        liveAct: StreamPanelSession?,
        snap: MonitorSettingsCoordinator.SessionSnapshot,
    ) {
        val s = AppI18n.s(activity)
        val msg = AppI18n.fmt(s.changingResFmt, monitor.id, opt.width, opt.height, opt.hz)
        MonitorSettingsCoordinator.postStatus(msg)
        val prevPrefArea = MonitorControlPrefs.getPreferredPixelArea(activity, monitor.id, hostKey)
        Thread {
            try {
                MonitorControlPrefs.setPreferredPixelArea(
                    activity, monitor.id, opt.width.toLong() * opt.height.toLong(), hostKey
                )
                Desk2XRProtocol.setMonitorResolution(
                    ip, port, token, monitor.id, opt.width, opt.height, opt.hz, opt.dpi
                )
                try {
                    val s2 = Desk2XRProtocol.fetchSources(ip, port, token)
                    val d2 = Desk2XRProtocol.fetchDisplayState(ip, port, token)
                    HostDisplayProfileStore.saveFromLiveState(activity, hostKey, d2.arOnlyMode, s2.monitors)
                } catch (_: Exception) {
                }
                StreamWindowRegistry.notifySourceInvalidated(hostKey)
            } catch (e: Exception) {
                if (prevPrefArea > 0L) {
                    MonitorControlPrefs.setPreferredPixelArea(activity, monitor.id, prevPrefArea, hostKey)
                }
                val err = AppI18n.fmt(AppI18n.s(activity).resChangeErrorFmt, e.message ?: "")
                MonitorSettingsCoordinator.postStatus(err)
                activity.runOnUiThread {
                    val uri = StreamWindowRegistry.buildUri(hostKey, "monitor", monitor.id)
                    (liveAct ?: StreamWindowRegistry.getActivity(uri))?.notifyExplicitResolutionRequested(
                        monitor.width,
                        monitor.height
                    )
                    if (rootView.parent != null && MonitorSettingsCoordinator.activeMonitorId == monitor.id) {
                        bind(monitor, liveAct, resetScroll = false, explicitSession = snap)
                    }
                    Toast.makeText(activity, err, Toast.LENGTH_SHORT).show()
                }
            }
        }.start()
    }

    private fun applyVirtualDpi(
        ip: String,
        port: Int,
        token: String,
        hostKey: String,
        monitor: MonitorItem,
        selectedDpi: Int,
        liveAct: StreamPanelSession?,
        snap: MonitorSettingsCoordinator.SessionSnapshot,
    ) {
        val s = AppI18n.s(activity)
        val msg = AppI18n.fmt(s.changingDpiFmt, monitor.id, selectedDpi)
        MonitorSettingsCoordinator.postStatus(msg)
        Thread {
            try {
                Desk2XRProtocol.setMonitorDpi(ip, port, token, monitor.id, selectedDpi)
                try {
                    val s2 = Desk2XRProtocol.fetchSources(ip, port, token)
                    val d2 = Desk2XRProtocol.fetchDisplayState(ip, port, token)
                    HostDisplayProfileStore.saveFromLiveState(activity, hostKey, d2.arOnlyMode, s2.monitors)
                } catch (_: Exception) {
                }
                StreamWindowRegistry.notifySourceInvalidated(hostKey)
            } catch (e: Exception) {
                val err = AppI18n.fmt(AppI18n.s(activity).dpiChangeErrorFmt, e.message ?: "")
                MonitorSettingsCoordinator.postStatus(err)
                activity.runOnUiThread {
                    if (rootView.parent != null && MonitorSettingsCoordinator.activeMonitorId == monitor.id) {
                        bind(monitor, liveAct, resetScroll = false, explicitSession = snap)
                    }
                    Toast.makeText(activity, err, Toast.LENGTH_SHORT).show()
                }
            }
        }.start()
    }

    private fun triggerFitMonitorWindows(ip: String, port: Int, token: String, monitor: MonitorItem) {
        Thread {
            try {
                val res = Desk2XRProtocol.fitMonitorWindows(ip, port, token, monitor.id)
                activity.runOnUiThread {
                    val uiS = AppI18n.s(activity)
                    val msg = if (res.fittedCount > 0) {
                        val names = res.titles.take(2).joinToString(", ")
                        if (names.isNotEmpty()) {
                            AppI18n.fmt(uiS.fittedWindowsWithNamesFmt, monitor.id, res.fittedCount, names)
                        } else {
                            AppI18n.fmt(uiS.fittedWindowsFmt, monitor.id, res.fittedCount)
                        }
                    } else {
                        AppI18n.fmt(uiS.noOverflowWindowsFmt, monitor.id)
                    }
                    MonitorSettingsCoordinator.postStatus(msg)
                    Toast.makeText(activity, msg, Toast.LENGTH_SHORT).show()
                }
            } catch (e: Exception) {
                activity.runOnUiThread {
                    val err = AppI18n.fmt(AppI18n.s(activity).fitWindowErrorFmt, e.message ?: "")
                    MonitorSettingsCoordinator.postStatus(err)
                    Toast.makeText(activity, err, Toast.LENGTH_SHORT).show()
                }
            }
        }.start()
    }

    private fun deleteVirtualMonitorFallback(
        ip: String,
        port: Int,
        token: String,
        hostKey: String,
        monitorId: String
    ) {
        StreamWindowRegistry.close(activity, StreamWindowRegistry.buildUri(hostKey, "monitor", monitorId))
        Thread {
            try {
                Desk2XRProtocol.removeVirtualMonitor(ip, port, token, monitorId)
                MonitorControlPrefs.clearVirtualMonitorPrefs(activity, monitorId, hostKey)
                try {
                    val s2 = Desk2XRProtocol.fetchSources(ip, port, token)
                    val d2 = Desk2XRProtocol.fetchDisplayState(ip, port, token)
                    HostDisplayProfileStore.saveFromLiveState(activity, hostKey, d2.arOnlyMode, s2.monitors)
                } catch (_: Exception) {
                }
                StreamWindowRegistry.notifySourceInvalidated(hostKey)
            } catch (e: Exception) {
                activity.runOnUiThread {
                    val err = AppI18n.fmt(AppI18n.s(activity).deleteVirtualMonitorErrorFmt, e.message ?: "")
                    Toast.makeText(activity, err, Toast.LENGTH_SHORT).show()
                }
            }
        }.start()
    }
}
