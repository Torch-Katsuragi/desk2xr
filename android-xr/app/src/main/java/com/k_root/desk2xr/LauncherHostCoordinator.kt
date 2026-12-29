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

internal fun LauncherActivity.updateHostSelectorUi(connected: Boolean) {
    isCurrentHostConnected = connected
    if (connected) {
        isInitialHostSearching = false
    }
    updateLockPcButtonUi()
    updateHostTabsUi()
}

internal fun LauncherActivity.updateLockPcButtonUi() {
    if (!isLockPcBtnInitialized()) return
    val s = AppI18n.s(this)
    val canLock = (currentHost != null && isCurrentHostConnected)
    lockPcBtn.text = s.sidebarLockPcBtn
    stylePillButton(
        lockPcBtn,
        if (canLock) MonochromeTokens.SURFACE_CONTAINER_HIGH else "#16171A",
        Color.parseColor(if (canLock) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_DISABLED),
        cornerDp = 10,
        strokeHex = MonochromeTokens.BORDER_SUBTLE
    )
}

internal fun LauncherActivity.lockCurrentHostPc() {
    val h = currentHost
    val ip = h?.ip?.takeIf { it.isNotEmpty() } ?: lastConnectedIp
    val port = h?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
    val token = currentToken()
    val s = AppI18n.s(this)
    if (ip.isEmpty() || token.isNullOrEmpty() || !isCurrentHostConnected) {
        Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
        return
    }
    val targetName = h?.name ?: ip
    scope.launch {
        val res = withContext(Dispatchers.IO) {
            Desk2XRProtocol.lockHostWorkstation(ip, port, token)
        }
        if (res == Desk2XRProtocol.LockPcResult.OK) {
            notifyLauncherHostSecureDesktopState(true, lastMonitors, fromLivePush = true, forceReopen = true)
        }
        val uiS = AppI18n.s(this@lockCurrentHostPc)
        val msg = when (res) {
            Desk2XRProtocol.LockPcResult.OK -> AppI18n.fmt(uiS.pcLockedToastFmt, targetName)
            Desk2XRProtocol.LockPcResult.UNSUPPORTED_HOST -> uiS.pcLockNeedHostUpdateToast
            Desk2XRProtocol.LockPcResult.FAILED -> AppI18n.fmt(uiS.pcLockFailedToastFmt, targetName)
        }
        Toast.makeText(this@lockCurrentHostPc, msg, Toast.LENGTH_SHORT).show()
    }
}

internal fun LauncherActivity.upsertOnlineHost(host: DiscoveredHost) {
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

internal fun LauncherActivity.pickFallbackOnlinePairedHost(excludeHostId: String = ""): DiscoveredHost? {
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

internal fun LauncherActivity.syncDiscoveredAddressesToSavedHosts(found: List<DiscoveredHost>) {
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

internal fun LauncherActivity.refreshOnlineHostsQuietly(
    includeSubnetSweep: Boolean = false,
    unicastSavedOnly: Boolean = false,
    isBackgroundHeartbeat: Boolean = false,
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
                    this@refreshOnlineHostsQuietly,
                    allSaved,
                    includeSubnetSweepFallback = includeSubnetSweep
                )
            }
            syncDiscoveredAddressesToSavedHosts(found)
            val curKeySnapshot = currentHostKey()
            val foundKeys = found.map { it.hostId.ifEmpty { it.ip } }.toSet()
            val mergedFound = found.toMutableList()
            if (isBackgroundHeartbeat && EmbeddedTailscaleManager.currentSnapshot.mode == EmbeddedTailscaleManager.Mode.RUNNING) {
                for (h in found) {
                    tailscaleMissGraceByHostId.remove(h.hostId)
                }
                for (prev in discoveredHosts) {
                    if (prev.hostId !in foundKeys && HostDiscovery.isTailscaleOrCgnatAddress(prev.ip)) {
                        val misses = (tailscaleMissGraceByHostId[prev.hostId] ?: 0) + 1
                        val maxGraceMisses = if (EmbeddedTailscaleManager.onlinePeerIps().any { it == prev.ip || it in prev.addresses }) 3 else 1
                        if (misses <= maxGraceMisses) {
                            tailscaleMissGraceByHostId[prev.hostId] = misses
                            mergedFound.add(prev)
                        } else {
                            tailscaleMissGraceByHostId.remove(prev.hostId)
                        }
                    }
                }
            } else {
                tailscaleMissGraceByHostId.clear()
            }
            val mergedFoundKeys = mergedFound.map { it.hostId.ifEmpty { it.ip } }.toSet()
            val confirmedLostKeys = ArrayList<String>()
            val vanishedActiveBgKeys = StreamWindowRegistry.activeHostKeys()
                .filter { it.isNotEmpty() && it != curKeySnapshot && it !in mergedFoundKeys }
            if (vanishedActiveBgKeys.isNotEmpty()) {
                for (activeKey in vanishedActiveBgKeys) {
                    val saved = allSaved.firstOrNull { it.hostId == activeKey }
                    val probed = if (saved != null) {
                        withContext(Dispatchers.IO) {
                            HostDiscovery.probeSavedHostFast(saved, 800)
                        }
                    } else {
                        val snap = StreamWindowRegistry.findDiscoveredHostForActiveStream(activeKey)
                        if (snap != null && snap.ip.isNotEmpty()) {
                            withContext(Dispatchers.IO) {
                                Desk2XRProtocol.fetchHostInfo(snap.ip, snap.port, 700)
                            }
                        } else {
                            null
                        }
                    }
                    if (probed != null) {
                        mergedFound.add(probed)
                    } else {
                        confirmedLostKeys.add(activeKey)
                    }
                }
            }
            discoveredHosts = mergedFound
            isInitialHostSearching = false
            for (lostKey in confirmedLostKeys) {
                handleUnexpectedHostDisconnect(lostKey)
            }
            updateHostTabsUi()
            if (!isManuallyDisconnectedStandby && !isCurrentHostConnected && connectingHostKey.isEmpty()) {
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

internal fun LauncherActivity.updateHostTabsUi() {
    if (!isHostTabsScrollInitialized() || !isHostTabsRowInitialized()) return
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

    if (isDisplayCanvasInitialized() && curKey.isNotEmpty()) {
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

internal fun LauncherActivity.refreshOrAutoConnect() {
    val h = currentHost
    if (h != null) {
        connectToHost(h)
        refreshOnlineHostsQuietly(includeSubnetSweep = true)
    } else {
        autoDiscoverAndLoad()
    }
}

internal fun LauncherActivity.autoDiscoverAndLoad() {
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
        val found = HostDiscovery.discoverAll(this@autoDiscoverAndLoad, allSaved, includeSubnetSweepFallback = true)
        syncDiscoveredAddressesToSavedHosts(found)
        discoveredHosts = found
        isInitialHostSearching = false

        val st = AppI18n.s(this@autoDiscoverAndLoad)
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

internal fun LauncherActivity.disconnectHostTab(disc: DiscoveredHost) {
    val key = disc.hostId.ifEmpty { disc.ip }
    val wasCurrent = (currentHostKey() == key && isCurrentHostConnected)
    val tok = HostStore.findToken(prefs, disc) ?: (if (wasCurrent) currentToken() else null)
    val targetIp = (if (wasCurrent) currentHost?.ip else null)?.ifEmpty { disc.ip } ?: disc.ip

    activatedSessionHostKeys.remove(key)
    autoKbAttemptedTransportIsUsb.remove(key)
    explicitPhysicalLitHosts.remove(key)
    autoBlackoutInitializedHosts.remove(key)
    pendingPostUnlockSetupHosts.remove(key)
    if (connectingHostKey == key) connectingHostKey = ""
    if (appsIsolationRecheckInFlightHostKey == key) appsIsolationRecheckInFlightHostKey = ""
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
        appIconGrid.clear()
        lastRenderedWindowsSig = ""
        val s = AppI18n.s(this)
        stageTabMonitorsBtn.text = AppI18n.fmt(s.stageTabMonitorsFmt, 0)
        stageTabAppsBtn.text = AppI18n.fmt(s.stageTabAppsFmt, 0)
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

internal fun LauncherActivity.handleUnexpectedHostDisconnect(lostKey: String) {
    if (lostKey.isEmpty()) return
    val wasCurrent = (currentHostKey() == lostKey)
    activatedSessionHostKeys.remove(lostKey)
    autoKbAttemptedTransportIsUsb.remove(lostKey)
    explicitPhysicalLitHosts.remove(lostKey)
    autoBlackoutInitializedHosts.remove(lostKey)
    pendingPostUnlockSetupHosts.remove(lostKey)
    if (connectingHostKey == lostKey) connectingHostKey = ""
    if (appsIsolationRecheckInFlightHostKey == lostKey) appsIsolationRecheckInFlightHostKey = ""
    if (wasCurrent) {
        closeAllMonitorSettings()
    }
    StreamWindowRegistry.closeAllForHost(this, lostKey)
    AudioBridge.updatePrimaryMonitorForHost(lostKey, null)
    if (AudioBridge.isActiveForHost(lostKey)) {
        AudioBridge.stopHost(lostKey)
    }
    if (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForHost(lostKey)) {
        PcKeyboardBridge.stop(restoreKeyboard = true, context = this)
    }
    if (XrViewShareController.isActiveForHost(lostKey)) {
        XrViewShareController.stop(this)
    }
    discoveredHosts = discoveredHosts.filterNot { it.hostId == lostKey || it.ip == lostKey }
    if (wasCurrent) {
        isCurrentHostConnected = false
        lastMonitors = emptyList()
        lastSources = null
        lastDisplayState = null
        hostUpdateStatus = HostUpdateStatus()
        isHostUpdatePolling = false
        userInitiatedUpdateHostKey = ""
        updateHostUpdateBannerUi()
        displayCanvas.clearThumbnails()
        displayCanvas.setState(emptyList(), emptySet(), Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
        appIconGrid.clear()
        lastRenderedWindowsSig = ""
        syncEmbeddedTaskbarDockState()
        val s = AppI18n.s(this)
        stageTabMonitorsBtn.text = AppI18n.fmt(s.stageTabMonitorsFmt, 0)
        stageTabAppsBtn.text = AppI18n.fmt(s.stageTabAppsFmt, 0)
        updateHostSelectorUi(connected = false)
        val nextHost = pickFallbackOnlinePairedHost(lostKey)
        if (nextHost != null) {
            connectToHost(nextHost)
        }
    } else {
        updateHostTabsUi()
        updateAudioControlUi()
        updatePcKbControlUi()
        updateXrViewControlUi()
        refreshToggleStates()
    }
}

internal fun LauncherActivity.handleFocusedStreamHostSwitch(focusedHostKey: String) {
    if (focusedHostKey.isEmpty() || isFinishing || isDestroyed) return
    if (focusedHostKey == currentHostKey() && isCurrentHostConnected) return
    if (isBusyTopology || isHostUpdatePolling) return
    if (FullSpaceSessionController.isSpaceTransitionInProgress()) return
    val targetHost = discoveredHosts.firstOrNull { it.hostId == focusedHostKey || it.ip == focusedHostKey }
        ?: StreamWindowRegistry.findDiscoveredHostForActiveStream(focusedHostKey)
        ?: HostStore.loadAll(prefs).firstOrNull { it.hostId == focusedHostKey }?.let { saved ->
            val ip = saved.addresses.firstOrNull().orEmpty()
            if (ip.isNotEmpty()) {
                DiscoveredHost(
                    hostId = saved.hostId,
                    ip = ip,
                    name = saved.name,
                    port = saved.port,
                    addresses = saved.addresses,
                )
            } else {
                null
            }
        }
        ?: return
    if (HostStore.findToken(prefs, targetHost).isNullOrEmpty()) return
    connectToHost(targetHost, fromStreamFocus = true)
}

private fun isSecureDesktopTopologyError(msg: String?): Boolean {
    if (msg.isNullOrEmpty()) return false
    val low = msg.lowercase()
    return low.contains("secure_desktop") || low.contains("_failed_5")
}

internal fun LauncherActivity.maybeRunDeferredPostUnlockSetup(hostKey: String) {
    if (hostKey.isEmpty() ||
        hostKey !in pendingPostUnlockSetupHosts ||
        currentHostKey() != hostKey ||
        !isCurrentHostConnected ||
        isBusyTopology ||
        postUnlockSetupInFlightHostKey == hostKey
    ) {
        return
    }
    val h = currentHost ?: return
    val ip = h.ip.ifEmpty { lastConnectedIp }
    val port = h.port
    val tok = currentToken().orEmpty()
    if (ip.isEmpty() || tok.isEmpty()) return

    pendingPostUnlockSetupHosts.remove(hostKey)
    postUnlockSetupInFlightHostKey = hostKey
    scope.launch {
        try {
            delay(280L)
            if (currentHostKey() != hostKey || !isCurrentHostConnected) return@launch
            val (freshRes, freshSt) = withContext(Dispatchers.IO) {
                val s = Desk2XRProtocol.fetchSources(ip, port, tok)
                val d = runCatching { Desk2XRProtocol.fetchDisplayState(ip, port, tok) }.getOrNull()
                s to d
            }
            if (currentHostKey() != hostKey || !isCurrentHostConnected) return@launch
            if (freshRes.secureDesktopActive) {
                pendingPostUnlockSetupHosts.add(hostKey)
                return@launch
            }
            isBusyTopology = true
            try {
                var postUnlockSt = freshSt
                if (resolveStageModeForHost(hostKey) == "apps") {
                    val (isoSt, isoRes) = ensureAppsModeDisplayIsolationSuspend(h, hostKey, tok, freshSt)
                    val useRes = isoRes ?: freshRes
                    if (isoSt != null) {
                        postUnlockSt = isoSt
                        lastDisplayState = isoSt
                        updateDisplayControlUi(isoSt)
                    } else if (freshSt != null) {
                        lastDisplayState = freshSt
                        updateDisplayControlUi(freshSt)
                    }
                    lastMonitors = useRes.monitors
                    recordHostMonitors(hostKey, useRes.monitors)
                    lastSources = useRes
                    StreamWindowRegistry.reconcileWithSources(this@maybeRunDeferredPostUnlockSetup, hostKey, useRes)
                    renderSources(ip, useRes)
                    updateBulkMonitorButton()
                } else {
                    val prof = HostDisplayProfileStore.load(this@maybeRunDeferredPostUnlockSetup, hostKey)
                    if (freshSt != null && freshSt.vddAvailable &&
                        HostDisplayProfileStore.isAutoRestoreEnabled(this@maybeRunDeferredPostUnlockSetup, hostKey) &&
                        prof != null && HostDisplayProfileStore.needsRestore(prof, freshSt, freshRes.monitors)
                    ) {
                        val (rRes, rSt) = withContext(Dispatchers.IO) {
                            HostDisplayProfileStore.applyProfileToHost(
                                this@maybeRunDeferredPostUnlockSetup,
                                ip, port, tok, prof, freshSt, freshRes.monitors
                            )
                        }
                        postUnlockSt = rSt
                        lastMonitors = rRes.monitors
                        recordHostMonitors(hostKey, rRes.monitors)
                        lastSources = rRes
                        lastDisplayState = rSt
                        updateDisplayControlUi(rSt)
                        StreamWindowRegistry.reconcileWithSources(this@maybeRunDeferredPostUnlockSetup, hostKey, rRes)
                        renderSources(ip, rRes)
                        if (!suppressStartupAutoOpenFromFullSpaceExit && rSt.arOnlyMode &&
                            StreamWindowRegistry.openMonitorCountForHost(hostKey) == 0
                        ) {
                            openMonitorBatch(ip, hostKey, rRes.monitors.filter { it.isVirtual }, rRes.monitors)
                        }
                        updateBulkMonitorButton()
                    } else {
                        lastMonitors = freshRes.monitors
                        recordHostMonitors(hostKey, freshRes.monitors)
                        lastSources = freshRes
                        if (freshSt != null) {
                            lastDisplayState = freshSt
                            updateDisplayControlUi(freshSt)
                        }
                        renderSources(ip, freshRes)
                        updateBulkMonitorButton()
                    }
                }
                val curSt = postUnlockSt
                if (curSt != null && !curSt.arOnlyMode && curSt.physicalActiveCount > 0) {
                    autoBlackoutInitializedHosts.add(hostKey)
                    if (!curSt.physicalBlackout && hostKey !in explicitPhysicalLitHosts) {
                        val blkSt = runCatching {
                            withContext(Dispatchers.IO) {
                                Desk2XRProtocol.setPhysicalBlackout(ip, port, tok, true)
                            }
                        }.getOrNull()
                        if (blkSt != null) {
                            lastDisplayState = blkSt
                            updateDisplayControlUi(blkSt)
                        }
                    }
                }
            } finally {
                isBusyTopology = false
            }
        } catch (e: Exception) {
            if (isSecureDesktopTopologyError(e.message)) {
                pendingPostUnlockSetupHosts.add(hostKey)
            }
        } finally {
            if (postUnlockSetupInFlightHostKey == hostKey) {
                postUnlockSetupInFlightHostKey = ""
            }
        }
    }
}

internal fun LauncherActivity.connectToHost(host: DiscoveredHost, fromStreamFocus: Boolean = false) {
    isManuallyDisconnectedStandby = false
    val prevConnectedHost = if (isCurrentHostConnected) currentHost else null
    val prevHostKey = currentHostKey()
    currentHost = host
    val nextKey = host.hostId.ifEmpty { host.ip }
    val targetStageMode = resolveStageModeForHost(nextKey)
    if (stageMode != targetStageMode || nextKey != prevHostKey) {
        stageMode = targetStageMode
        updateStageModeUi()
        updateBulkMonitorButton()
    }
    if (nextKey != prevHostKey) {
        isHostUpdatePolling = false
        userInitiatedUpdateHostKey = ""
        lastHostTailscaleStatus = null
        hostUpdateStatus = host.updateStatus
        updateHostUpdateBannerUi()
    }
    val token = HostStore.findToken(prefs, host)
    if (token.isNullOrEmpty()) {
        updateHostSelectorUi(connected = false)
        if (!fromStreamFocus) {
            promptForPin(host)
        }
        return
    }

    val reqGen = ++connectHostGeneration
    connectingHostKey = nextKey
    if (fromStreamFocus) {
        if (nextKey != prevHostKey) {
            displayCanvas.clearThumbnails()
            val cachedMons = knownMonitorsByHost[nextKey]
            if (!cachedMons.isNullOrEmpty()) {
                lastMonitors = cachedMons
                displayCanvas.setHostAccentColor(HostColorStore.colorIntForHost(this, nextKey))
            }
        }
        updateHostSelectorUi(connected = true)
    }
    statusText.text = AppI18n.fmt(AppI18n.s(this).connectingToFmt, host.name)
    scope.launch {
        try {
            var activeHost = host
            var activeToken: String = token
            val (res, st, pingUpd) = withContext(Dispatchers.IO) {
                val isTs = HostDiscovery.isTailscaleOrCgnatAddress(activeHost.ip)
                val maxAttempts = if (isTs) 3 else 1
                val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == activeHost.hostId }
                var lastErr: Exception? = null
                var resultTriple: Triple<SourcesResult, DisplayState?, HostUpdateStatus>? = null
                for (attempt in 1..maxAttempts) {
                    try {
                        if (attempt >= 2 && saved != null) {
                            delay(if (attempt == 2) 1200L else 2000L)
                            val altHost = HostDiscovery.probeSavedHostFast(saved, 1500)
                            if (altHost != null) {
                                val altTok = HostStore.findTokenByIdOrIp(
                                    prefs,
                                    altHost.hostId,
                                    altHost.ip,
                                    saved.addresses
                                ) ?: activeToken
                                activeHost = altHost
                                activeToken = altTok
                            }
                        }
                        val tok = activeToken
                        val s = Desk2XRProtocol.fetchSources(activeHost.ip, activeHost.port, tok)
                        val d = try {
                            Desk2XRProtocol.fetchDisplayState(activeHost.ip, activeHost.port, tok)
                        } catch (_: Exception) {
                            null
                        }
                        val u = try {
                            Desk2XRProtocol.pingHost(activeHost.ip, activeHost.port, tok)
                        } catch (_: Exception) {
                            activeHost.updateStatus
                        }
                        resultTriple = Triple(s, d, u)
                        break
                    } catch (se: SecurityException) {
                        throw se
                    } catch (err: Exception) {
                        lastErr = err
                        if (attempt == 1 && !isTs && saved != null) {
                            val altHost = HostDiscovery.probeSavedHostFast(saved, 900)
                            if (altHost != null) {
                                val altTok = HostStore.findTokenByIdOrIp(
                                    prefs,
                                    altHost.hostId,
                                    altHost.ip,
                                    saved.addresses
                                ) ?: activeToken
                                activeHost = altHost
                                activeToken = altTok
                                val tok = activeToken
                                val s = Desk2XRProtocol.fetchSources(activeHost.ip, activeHost.port, tok)
                                val d = try {
                                    Desk2XRProtocol.fetchDisplayState(activeHost.ip, activeHost.port, tok)
                                } catch (_: Exception) {
                                    null
                                }
                                val u = try {
                                    Desk2XRProtocol.pingHost(activeHost.ip, activeHost.port, tok)
                                } catch (_: Exception) {
                                    activeHost.updateStatus
                                }
                                resultTriple = Triple(s, d, u)
                                break
                            }
                        }
                    }
                }
                resultTriple ?: throw (lastErr ?: java.io.IOException("connect_failed"))
            }
            if (reqGen != connectHostGeneration) return@launch
            val activeHostKey = activeHost.hostId.ifEmpty { activeHost.ip }
            var hostStageMode = resolveStageModeForHost(activeHostKey)
            if (!hasExplicitStageModeForHost(activeHostKey) &&
                st != null && !st.vddAvailable &&
                (res.windows.isNotEmpty() || res.shellTaskbar?.items?.any { it.kind == "app" } == true)
            ) {
                hostStageMode = "apps"
                stageModeByHost[activeHostKey] = "apps"
            }
            if (stageMode != hostStageMode) {
                stageMode = hostStageMode
                updateStageModeUi()
                updateBulkMonitorButton()
            }
            selectedCodec = resolveCodecForHost(activeHostKey, activeHost.recommendedCodec)
            val initiallySecure = res.secureDesktopActive || (pingUpd.secureDesktopActive == true)
            if (!initiallySecure) {
                pendingPostUnlockSetupHosts.remove(activeHostKey)
            }
            var finalRes = res
            var finalSt = st
            var didAutoRestore = false
            if (hostStageMode == "apps") {
                StreamWindowRegistry.closeMonitorsForHost(this@connectToHost, activeHostKey)
                val prof = HostDisplayProfileStore.load(this@connectToHost, activeHostKey)
                if (!fromStreamFocus && loadPreAppsDisplaySnapshot(activeHostKey) == null) {
                    if (HostDisplayProfileStore.isAutoRestoreEnabled(this@connectToHost, activeHostKey) && prof != null) {
                        savePreAppsDisplaySnapshot(
                            activeHostKey,
                            LauncherActivity.PreAppsDisplaySnapshot(
                                wasArOnly = prof.arOnlyMode,
                                virtualCount = prof.virtualMonitors.size,
                                wasBlackout = (activeHostKey !in explicitPhysicalLitHosts),
                            )
                        )
                    } else if (finalSt != null) {
                        savePreAppsDisplaySnapshot(
                            activeHostKey,
                            LauncherActivity.PreAppsDisplaySnapshot(
                                wasArOnly = finalSt.arOnlyMode,
                                virtualCount = finalSt.virtualCount,
                                wasBlackout = finalSt.physicalBlackout,
                            )
                        )
                    }
                }
                if (!fromStreamFocus && finalSt != null && !isBusyTopology && activeHostKey !in restoringHostKeys) {
                    if (initiallySecure) {
                        pendingPostUnlockSetupHosts.add(activeHostKey)
                    } else {
                        isBusyTopology = true
                        try {
                            val (isoSt, isoRes) = ensureAppsModeDisplayIsolationSuspend(
                                activeHost, activeHostKey, activeToken ?: "", finalSt
                            )
                            if (isoSt != null) finalSt = isoSt
                            if (isoRes != null) finalRes = isoRes
                        } catch (e: Exception) {
                            if (isSecureDesktopTopologyError(e.message)) {
                                pendingPostUnlockSetupHosts.add(activeHostKey)
                            }
                        } finally {
                            isBusyTopology = false
                        }
                    }
                }
            } else {
                if (!fromStreamFocus) {
                    StreamWindowRegistry.closeAppAndShellWindowsForHost(this@connectToHost, activeHostKey)
                }
                if (!fromStreamFocus && finalSt != null && finalSt.vddAvailable && !isBusyTopology &&
                    activeHostKey !in restoringHostKeys &&
                    HostDisplayProfileStore.isAutoRestoreEnabled(this@connectToHost, activeHostKey)
                ) {
                    val prof = HostDisplayProfileStore.load(this@connectToHost, activeHostKey)
                    if (prof != null && HostDisplayProfileStore.needsRestore(prof, finalSt, finalRes.monitors)) {
                        if (initiallySecure) {
                            pendingPostUnlockSetupHosts.add(activeHostKey)
                        } else {
                            restoringHostKeys.add(activeHostKey)
                            isBusyTopology = true
                            statusText.text = AppI18n.fmt(AppI18n.s(this@connectToHost).restoringSavedProfileFmt, activeHost.name)
                            try {
                                val (rRes, rSt) = withContext(Dispatchers.IO) {
                                    HostDisplayProfileStore.applyProfileToHost(
                                        this@connectToHost,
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
                            } catch (e: Exception) {
                                if (isSecureDesktopTopologyError(e.message)) {
                                    pendingPostUnlockSetupHosts.add(activeHostKey)
                                }
                            } finally {
                                isBusyTopology = false
                                restoringHostKeys.remove(activeHostKey)
                            }
                        }
                    }
                }
            }

            if (activeHostKey.isNotEmpty() && activeHostKey !in autoBlackoutInitializedHosts) {
                if (initiallySecure) {
                    pendingPostUnlockSetupHosts.add(activeHostKey)
                } else {
                    val curSt = finalSt
                    if (curSt != null && !curSt.arOnlyMode && curSt.physicalActiveCount > 0) {
                        autoBlackoutInitializedHosts.add(activeHostKey)
                        if (!curSt.physicalBlackout && activeHostKey !in explicitPhysicalLitHosts) {
                            finalSt = runCatching {
                                withContext(Dispatchers.IO) {
                                    Desk2XRProtocol.setPhysicalBlackout(activeHost.ip, activeHost.port, activeToken ?: "", true)
                                }
                            }.getOrDefault(curSt)
                        }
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
            if (!fromStreamFocus) {
                val activeOtherAudio = AudioBridge.isActiveForOtherHost(activeHostKey)
                val hasExplicitHostSpkPref = prefs.contains("speaker_on_$activeHostKey")
                val savedHostSpk = if (hasExplicitHostSpkPref) {
                    prefs.getBoolean("speaker_on_$activeHostKey", false)
                } else {
                    !activeOtherAudio && prefs.getBoolean("speaker_on", false)
                }
                val wantSpk = AudioBridge.isSpeakerOn(activeHostKey) || savedHostSpk || (!hasExplicitHostSpkPref && finalSt?.arOnlyMode == true)
                val curMic = AudioBridge.isMicOn(activeHostKey)
                if (wantSpk) {
                    prefs.edit().putBoolean("speaker_on_$activeHostKey", true).putBoolean("speaker_on", true).apply()
                }
                if (wantSpk || curMic) {
                    AudioBridge.updateConfig(
                        activeHost.ip, activeHost.port, activeToken ?: "",
                        wantSpk, curMic, AudioBridge.mutePcOn,
                        context = this@connectToHost, hostId = activeHostKey,
                        hostName = activeHost.name
                    )
                }
                if (!activeToken.isNullOrEmpty()) {
                    maybeAutoRestorePcKbForHost(activeHost, activeToken)
                }
            }
            showOnboardingCard(false)
            StreamWindowRegistry.reconcileWithSources(this@connectToHost, currentHostKey(), finalRes)
            if (hostStageMode != "apps" && !suppressStartupAutoOpenFromFullSpaceExit && didAutoRestore && finalSt?.arOnlyMode == true && StreamWindowRegistry.openMonitorCountForHost(activeHostKey) == 0) {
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
            seedKnownAppWindowsBaseline(activeHostKey, finalRes.windows)
            renderSources(activeHost.ip, finalRes)
            updateBulkMonitorButton()
            updateHostSelectorUi(connected = true)
            updateAudioControlUi()
            updatePcKbControlUi()
            updateXrViewControlUi()
            refreshToggleStates()
            refreshThumbnailsNow()
            val uiStr = AppI18n.s(this@connectToHost)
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
            if (reqGen != connectHostGeneration) return@launch
            if (!fromStreamFocus) {
                HostStore.clearToken(prefs, host)
                updateHostSelectorUi(connected = false)
                promptForPin(host)
            }
        } catch (e: Exception) {
            if (reqGen != connectHostGeneration) return@launch
            if (fromStreamFocus) {
                if (prevConnectedHost != null && prevConnectedHost.hostId != host.hostId) {
                    currentHost = prevConnectedHost
                    updateHostSelectorUi(connected = true)
                }
                return@launch
            }
            val keepOnlineTsTab = HostDiscovery.isTailscaleOrCgnatAddress(host.ip) &&
                EmbeddedTailscaleManager.onlinePeerIps().any { it == host.ip || it in host.addresses }
            if (!keepOnlineTsTab) {
                discoveredHosts = discoveredHosts.filterNot { it.hostId == host.hostId }
            }
            val fallback = if (
                prevConnectedHost != null &&
                prevConnectedHost.hostId != host.hostId &&
                discoveredHosts.any { it.hostId == prevConnectedHost.hostId }
            ) {
                prevConnectedHost
            } else {
                pickFallbackOnlinePairedHost(host.hostId)
            }
            val errMsg = AppI18n.fmt(AppI18n.s(this@connectToHost).connectErrorFmt, host.name, e.message ?: "")
            if (!isManuallyDisconnectedStandby && fallback != null) {
                Toast.makeText(this@connectToHost, errMsg, Toast.LENGTH_SHORT).show()
                connectToHost(fallback)
            } else {
                lastMonitors = emptyList()
                lastSources = null
                displayCanvas.clearThumbnails()
                displayCanvas.setState(emptyList(), emptySet(), Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
                appIconGrid.clear()
                lastRenderedWindowsSig = ""
                updateHostSelectorUi(connected = false)
                refreshOnlineHostsQuietly(includeSubnetSweep = false)
                showOnboardingCard(true)
                statusText.text = errMsg
            }
        } finally {
            if (reqGen == connectHostGeneration) {
                connectingHostKey = ""
            }
        }
    }
}

internal fun LauncherActivity.syncSourcesQuietly(ensureAppsIsolation: Boolean = false) {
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
            val syncedKey = activeHost.hostId.ifEmpty { activeHost.ip }
            activatedSessionHostKeys.add(syncedKey)
            val wantStage = resolveStageModeForHost(syncedKey)
            if (stageMode != wantStage) {
                stageMode = wantStage
                updateStageModeUi()
            }
            var syncedRes = res
            var syncedSt = st
            if (syncedRes.secureDesktopActive && wantStage == "apps") {
                pendingPostUnlockSetupHosts.add(syncedKey)
            } else if (ensureAppsIsolation && !syncedRes.secureDesktopActive && wantStage == "apps" &&
                syncedSt != null && !isBusyTopology && connectingHostKey.isEmpty()
            ) {
                val needsArOnly = syncedSt.vddAvailable && !syncedSt.arOnlyMode
                val needsBlackout = !syncedSt.vddAvailable && !syncedSt.arOnlyMode &&
                    syncedSt.physicalActiveCount > 0 && !syncedSt.physicalBlackout &&
                    syncedKey !in explicitPhysicalLitHosts
                val nowUptime = android.os.SystemClock.uptimeMillis()
                if ((needsArOnly || needsBlackout) &&
                    appsIsolationRecheckInFlightHostKey != syncedKey &&
                    (nowUptime - lastAppsIsolationAttemptMs) >= 5000L
                ) {
                    isBusyTopology = true
                    appsIsolationRecheckInFlightHostKey = syncedKey
                    lastAppsIsolationAttemptMs = nowUptime
                    try {
                        val (isoSt, isoRes) = ensureAppsModeDisplayIsolationSuspend(
                            activeHost, syncedKey, activeTok, syncedSt
                        )
                        if (isoSt != null) syncedSt = isoSt
                        if (isoRes != null) syncedRes = isoRes
                    } catch (e: Exception) {
                        if (isSecureDesktopTopologyError(e.message)) {
                            pendingPostUnlockSetupHosts.add(syncedKey)
                        }
                    } finally {
                        if (appsIsolationRecheckInFlightHostKey == syncedKey) {
                            appsIsolationRecheckInFlightHostKey = ""
                        }
                        isBusyTopology = false
                    }
                }
            }
            HostStore.upsertHost(prefs, activeHost, activeTok, setAsLast = true)
            upsertOnlineHost(activeHost)
            lastMonitors = syncedRes.monitors
            recordHostMonitors(activeHost.hostId.ifEmpty { activeHost.ip }, syncedRes.monitors)
            lastSources = syncedRes
            lastConnectedIp = activeHost.ip
            lastSourcesSyncMs = System.currentTimeMillis()
            maybeAutoRestorePcKbForHost(activeHost, activeTok)
            showOnboardingCard(false)
            if (prevIp != activeHost.ip) {
                StreamWindowRegistry.notifyTransportChanged(currentHostKey(), activeHost.ip, activeTok, activeHost.isUsbWired)
            }
            StreamWindowRegistry.reconcileWithSources(this@syncSourcesQuietly, currentHostKey(), syncedRes)
            StreamWindowRegistry.notifyHostMonitorLayoutUpdated(currentHostKey(), syncedRes.monitors)
            if (syncedSt != null) {
                lastDisplayState = syncedSt
                updateDisplayControlUi(syncedSt)
            }
            syncSettingsCoordinatorSnapshot()
            if (!isHostUpdatePolling && activeHost !== initialHost && activeHost.version.isNotEmpty()) {
                applyLiveHostUpdateStatus(activeHost.updateStatus, activeHost.hostId.ifEmpty { activeHost.ip })
                updateHostUpdateBannerUi()
            }
            renderSources(activeHost.ip, syncedRes)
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

internal fun LauncherActivity.startHeartbeatLoop() {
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
                    unicastSavedOnly = hasActiveStream || isCurrentHostConnected,
                    isBackgroundHeartbeat = true
                )
            }
            val bgKeys = (StreamWindowRegistry.activeHostKeys() + activatedSessionHostKeys.toList())
                .filter { it.isNotEmpty() && it != curKey }
                .distinct()
            if (bgKeys.isNotEmpty()) {
                val allSaved = HostStore.loadAll(prefs)
                val lostBgKeys = ArrayList<String>()
                val switchedBg = ArrayList<Pair<String, Triple<DiscoveredHost, String, Boolean>>>()
                withContext(Dispatchers.IO) {
                    for (bgKey in bgKeys) {
                        val sh = allSaved.firstOrNull { it.hostId == bgKey }
                        if (sh != null && !sh.token.isNullOrEmpty()) {
                            val tok = sh.token
                            var aliveAddr: String? = null
                            for (addr in sh.addresses) {
                                try {
                                    Desk2XRProtocol.pingHost(addr, sh.port, tok)
                                    aliveAddr = addr
                                    break
                                } catch (_: Exception) {
                                }
                            }
                            if (aliveAddr == null) {
                                val probed = HostDiscovery.probeSavedHostFast(sh, 800)
                                if (probed != null) {
                                    switchedBg.add(bgKey to Triple(probed, tok, probed.isUsbWired))
                                } else {
                                    lostBgKeys.add(bgKey)
                                }
                            }
                        } else {
                            val snap = StreamWindowRegistry.findDiscoveredHostForActiveStream(bgKey)
                            val info = if (snap != null && snap.ip.isNotEmpty()) {
                                Desk2XRProtocol.fetchHostInfo(snap.ip, snap.port, 700)
                            } else {
                                null
                            }
                            if (info == null) {
                                lostBgKeys.add(bgKey)
                            }
                        }
                    }
                }
                for ((bgKey, infoTuple) in switchedBg) {
                    val (probed, tok, isUsb) = infoTuple
                    StreamWindowRegistry.notifyTransportChanged(bgKey, probed.ip, tok, isUsb)
                }
                for (lostBgKey in lostBgKeys) {
                    handleUnexpectedHostDisconnect(lostBgKey)
                }
            }
            val h = currentHost
            val ip = h?.ip ?: lastConnectedIp
            val token = currentToken()
            if (ip.isEmpty() || token.isNullOrEmpty()) {
                if (!isManuallyDisconnectedStandby && connectingHostKey.isEmpty()) {
                    val saved = HostStore.getLastHost(prefs)
                    if (saved != null && !saved.token.isNullOrEmpty()) {
                        val probed = withContext(Dispatchers.IO) {
                            HostDiscovery.probeSavedHostFast(saved, 900)
                        }
                        if (probed != null && currentHost == null && !isManuallyDisconnectedStandby && connectingHostKey.isEmpty()) {
                            connectToHost(probed)
                        }
                    }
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
                        AudioBridge.notifyTransportSwitched(wired.ip, token, this@startHeartbeatLoop, wired.hostId)
                    }
                    PcKeyboardBridge.notifyTransportSwitched(wired.ip, token, this@startHeartbeatLoop, wired.hostId)
                    maybeAutoRestorePcKbForHost(wired, token)
                    updateHostSelectorUi(connected = true)
                    val uiS = AppI18n.s(this@startHeartbeatLoop)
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
            if (pingUpd != null && pingKey.isNotEmpty() && currentHostKey() == pingKey) {
                val pingSec = pingUpd.secureDesktopActive
                val pingAr = pingUpd.arOnlyMode
                val pingBlk = pingUpd.physicalBlackout
                val curStBefore = lastDisplayState
                if (pingAr != null && curStBefore != null && curStBefore.arOnlyMode != pingAr) {
                    val syncedSt = curStBefore.copy(
                        arOnlyMode = pingAr,
                        physicalBlackout = pingBlk ?: curStBefore.physicalBlackout,
                    )
                    lastDisplayState = syncedSt
                    updateDisplayControlUi(syncedSt)
                }
                if (pingBlk != null) {
                    val curSt = lastDisplayState
                    if (curSt != null && !curSt.arOnlyMode && curSt.physicalActiveCount > 0 &&
                        curSt.physicalBlackout != pingBlk
                    ) {
                        if (!pingBlk) {
                            val inAppsWithVdd = resolveStageModeForHost(pingKey) == "apps" && curSt.vddAvailable
                            if (pingSec != true && curStBefore != null && !curStBefore.arOnlyMode &&
                                pingAr != true && curStBefore.physicalBlackout && !inAppsWithVdd
                            ) {
                                explicitPhysicalLitHosts.add(pingKey)
                            }
                        } else {
                            explicitPhysicalLitHosts.remove(pingKey)
                        }
                        val syncedSt = curSt.copy(physicalBlackout = pingBlk)
                        lastDisplayState = syncedSt
                        updateDisplayControlUi(syncedSt)
                    }
                }
                if (pingSec != null) {
                    notifyLauncherHostSecureDesktopState(pingSec, lastMonitors, fromLivePush = false)
                }
                val pingWinEpoch = pingUpd.windowsEpoch
                if (pingWinEpoch != null) {
                    StreamWindowRegistry.notifyRemoteWindowsEpoch(pingKey, pingWinEpoch)
                }
                if (!isHostUpdatePolling &&
                    (pingUpd.version.isNotEmpty() || pingUpd.updateAvailable || hostUpdateStatus.state != "idle")
                ) {
                    if (pingUpd.copy(arOnlyMode = null, physicalBlackout = null, secureDesktopActive = null, windowsEpoch = null) !=
                        hostUpdateStatus.copy(arOnlyMode = null, physicalBlackout = null, secureDesktopActive = null, windowsEpoch = null)
                    ) {
                        applyLiveHostUpdateStatus(pingUpd, pingKey)
                        updateHostUpdateBannerUi()
                    }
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
                        AudioBridge.notifyTransportSwitched(fallback.ip, token, this@startHeartbeatLoop, fallback.hostId)
                    }
                    PcKeyboardBridge.notifyTransportSwitched(fallback.ip, token, this@startHeartbeatLoop, fallback.hostId)
                    updateHostSelectorUi(connected = true)
                    val uiS = AppI18n.s(this@startHeartbeatLoop)
                    statusText.text = AppI18n.fmt(uiS.switchedRouteFmt, fallback.name, AppI18n.localizeVia(uiS, fallback.via))
                    syncSourcesQuietly()
                } else if (fallback == null && !isManuallyDisconnectedStandby) {
                    val lostKey = h.hostId.ifEmpty { ip }
                    handleUnexpectedHostDisconnect(lostKey)
                }
            }
        }
    }
}

internal fun LauncherActivity.refreshThumbnailsNow() {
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
                    ip, currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT, token, m.id, 256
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

internal fun LauncherActivity.startThumbnailLoop() {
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
                        ip, currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT, token, m.id, 256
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

