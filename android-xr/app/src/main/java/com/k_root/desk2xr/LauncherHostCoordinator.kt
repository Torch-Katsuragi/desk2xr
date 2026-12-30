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
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.cancel
import kotlinx.coroutines.coroutineScope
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
    refreshControlCenterUi()
}

internal fun LauncherActivity.notifyAnyHostSecureDesktopState(
    hostKey: String,
    hostName: String,
    ip: String,
    port: Int,
    token: String,
    isUsbWired: Boolean,
    secureActive: Boolean,
    fromLivePush: Boolean = true,
    forceReopen: Boolean = false,
) {
    if (hostKey == currentHostKey() || ip == currentHost?.ip) {
        notifyLauncherHostSecureDesktopState(
            secureActive = secureActive,
            monitors = lastMonitors,
            fromLivePush = fromLivePush,
            forceReopen = forceReopen,
        )
    } else {
        StreamWindowRegistry.notifyHostSecureDesktopState(
            context = applicationContext,
            hostKey = hostKey,
            hostId = hostKey,
            hostName = hostName,
            hostIp = ip,
            hostPort = port,
            token = token,
            isUsbWired = isUsbWired || ip == "127.0.0.1",
            codec = selectedCodec,
            bitrateMbps = selectedBitrateMbps,
            secureActive = secureActive,
            fromLivePush = fromLivePush,
            forceReopen = forceReopen,
        )
    }
    refreshControlCenterUi()
}

internal fun LauncherActivity.bringOrOpenLockScreenForHost(host: ControlCenterHostItem) {
    if (host.hostKey.isEmpty()) return
    if (FullSpaceSessionController.isHostHidden(host.hostKey)) {
        FullSpaceSessionController.setHostHidden(
            hostKey = host.hostKey,
            hidden = false,
            context = this,
            zeroedBySlider = false,
            restoreOpacityIfZeroed = true,
        )
    }
    val secureUri = StreamWindowRegistry.buildUri(host.hostKey, "secure", "desktop")
    if (StreamWindowRegistry.isOpen(this, secureUri)) {
        StreamWindowRegistry.bringWindowToFront(this, secureUri.toString())
        return
    }
    val monUri = (if (FullSpaceSessionController.isFullSpaceActive) {
        FullSpaceSessionController.findPrimaryOpenMonitorUriForHost(host.hostKey)
    } else {
        null
    }) ?: StreamWindowRegistry.findPrimaryOpenMonitorUriForHost(host.hostKey)
    if (!monUri.isNullOrEmpty()) {
        StreamWindowRegistry.bringWindowToFront(this, monUri)
        return
    }
    StreamWindowRegistry.clearSecureDesktopUserDismissal(host.hostKey)
    notifyAnyHostSecureDesktopState(
        hostKey = host.hostKey,
        hostName = host.hostName,
        ip = host.ip,
        port = host.port,
        token = host.token,
        isUsbWired = host.isUsbWired,
        secureActive = true,
        fromLivePush = true,
        forceReopen = true,
    )
    if (FullSpaceSessionController.isFullSpaceActive) {
        window?.decorView?.post {
            FullSpaceSessionController.bringPanelInFrontOfUser(secureUri.toString())
        }
    }
}

internal fun LauncherActivity.lockHostPc(
    hostKey: String,
    hostName: String,
    ip: String,
    port: Int,
    token: String,
    isUsbWired: Boolean = false,
) {
    val s = AppI18n.s(this)
    if (ip.isEmpty() || token.isEmpty() || !isHostSessionConnected(hostKey, ip)) {
        Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
        return
    }
    val targetName = hostName.ifBlank { ip }
    scope.launch {
        val res = withContext(Dispatchers.IO) {
            Desk2XRProtocol.lockHostWorkstation(ip, port, token)
        }
        if (res == Desk2XRProtocol.LockPcResult.OK) {
            val hasVisibleMonitor = StreamWindowRegistry.openMonitorCountForHost(hostKey) > 0 &&
                !FullSpaceSessionController.isHostHidden(hostKey)
            notifyAnyHostSecureDesktopState(
                hostKey = hostKey,
                hostName = targetName,
                ip = ip,
                port = port,
                token = token,
                isUsbWired = isUsbWired,
                secureActive = true,
                fromLivePush = true,
                forceReopen = !hasVisibleMonitor,
            )
            if (hasVisibleMonitor && FullSpaceSessionController.isFullSpaceActive) {
                FullSpaceSessionController.findPrimaryOpenMonitorUriForHost(hostKey)?.let { monUri ->
                    FullSpaceSessionController.bringPanelInFrontOfUser(monUri)
                }
            }
        }
        val uiS = AppI18n.s(this@lockHostPc)
        val msg = when (res) {
            Desk2XRProtocol.LockPcResult.OK -> AppI18n.fmt(uiS.pcLockedToastFmt, targetName)
            Desk2XRProtocol.LockPcResult.UNSUPPORTED_HOST -> uiS.pcLockNeedHostUpdateToast
            Desk2XRProtocol.LockPcResult.FAILED -> AppI18n.fmt(uiS.pcLockFailedToastFmt, targetName)
        }
        Toast.makeText(this@lockHostPc, msg, Toast.LENGTH_SHORT).show()
    }
}

internal fun LauncherActivity.lockAllConnectedHosts(hosts: List<ControlCenterHostItem>) {
    val s = AppI18n.s(this)
    val connectedTargets = hosts.filter { it.ip.isNotEmpty() && it.token.isNotEmpty() && isHostSessionConnected(it.hostKey, it.ip) }
    if (connectedTargets.isEmpty()) {
        Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
        return
    }
    val unlockedTargets = connectedTargets.filter { !StreamWindowRegistry.isHostSecureDesktopActive(it.hostKey) }
    if (unlockedTargets.isEmpty()) {
        val focusedKey = (StreamWindowRegistry.currentFocusedHostPair()
            ?: FullSpaceSessionController.resolveFocused2dTargetForControlCenter())?.first.orEmpty()
        val pick = connectedTargets.firstOrNull { it.hostKey == focusedKey } ?: connectedTargets.first()
        bringOrOpenLockScreenForHost(pick)
        return
    }
    if (unlockedTargets.size == 1) {
        val only = unlockedTargets[0]
        lockHostPc(only.hostKey, only.hostName, only.ip, only.port, only.token, only.isUsbWired)
        return
    }
    scope.launch {
        val results = unlockedTargets.map { h ->
            async(Dispatchers.IO) {
                h to Desk2XRProtocol.lockHostWorkstation(h.ip, h.port, h.token)
            }
        }.awaitAll()
        val okItems = results.filter { it.second == Desk2XRProtocol.LockPcResult.OK }
        val okCount = okItems.size
        val anyUnsupported = results.any { it.second == Desk2XRProtocol.LockPcResult.UNSUPPORTED_HOST }
        for ((h, _) in okItems) {
            val hasVisibleMonitor = StreamWindowRegistry.openMonitorCountForHost(h.hostKey) > 0 &&
                !FullSpaceSessionController.isHostHidden(h.hostKey)
            notifyAnyHostSecureDesktopState(
                hostKey = h.hostKey,
                hostName = h.hostName,
                ip = h.ip,
                port = h.port,
                token = h.token,
                isUsbWired = h.isUsbWired,
                secureActive = true,
                fromLivePush = true,
                forceReopen = !hasVisibleMonitor,
            )
            if (hasVisibleMonitor && FullSpaceSessionController.isFullSpaceActive) {
                FullSpaceSessionController.findPrimaryOpenMonitorUriForHost(h.hostKey)?.let { monUri ->
                    FullSpaceSessionController.bringPanelInFrontOfUser(monUri)
                }
            }
        }
        val uiS = AppI18n.s(this@lockAllConnectedHosts)
        val isJa = AppI18n.resolvedCode(this@lockAllConnectedHosts).startsWith("ja")
        val msg = when {
            okCount == unlockedTargets.size -> {
                if (isJa) "全 ${okCount} 台の PC をロックしました" else "Locked all ${okCount} PCs"
            }
            okCount > 0 -> {
                if (isJa) "${okCount}/${unlockedTargets.size} 台の PC をロックしました" else "Locked ${okCount}/${unlockedTargets.size} PCs"
            }
            anyUnsupported -> uiS.pcLockNeedHostUpdateToast
            else -> if (isJa) "PC のロックに失敗しました" else "Failed to lock PCs"
        }
        Toast.makeText(this@lockAllConnectedHosts, msg, Toast.LENGTH_SHORT).show()
    }
}

internal fun LauncherActivity.lockCurrentHostPc() {
    val h = currentHost
    val ip = h?.ip?.takeIf { it.isNotEmpty() } ?: lastConnectedIp
    val port = h?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
    val token = currentToken().orEmpty()
    val s = AppI18n.s(this)
    if (ip.isEmpty() || token.isEmpty() || !isCurrentHostConnected) {
        Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
        return
    }
    lockHostPc(currentHostKey(), h?.name ?: ip, ip, port, token, h?.isUsbWired == true)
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
            if (!isManuallyDisconnectedStandby && !isControlCenterMode && !isCurrentHostConnected && connectingHostKey.isEmpty()) {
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

internal fun LauncherActivity.isHostSessionConnected(hostKey: String, hostIp: String = ""): Boolean {
    if (hostKey.isEmpty()) return false
    if (currentHostKey() == hostKey && isCurrentHostConnected) return true
    if (hostKey in activatedSessionHostKeys) return true
    if (StreamWindowRegistry.openCountForHost(hostKey) > 0) return true
    if (AudioBridge.isActiveForHost(hostKey)) return true
    if (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForHost(hostKey)) return true
    if (XrViewShareController.isActiveForHost(hostKey)) return true
    if (FullSpaceSessionController.isPcvrSessionActiveForHost(hostKey, hostIp)) return true
    return false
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
    if (curH != null && curKey.isNotEmpty() && (isCurrentHostConnected || connectingHostKey == curKey)) {
        onlineMap[curKey] = curH
    }
    for (k in onlineMap.keys) {
        if (k !in tabOrderKeys) tabOrderKeys.add(k)
    }
    val orderedHosts = tabOrderKeys.mapNotNull { onlineMap[it] }

    val tabModels = orderedHosts.map { disc ->
        val key = disc.hostId
        val paired = !HostStore.findToken(prefs, disc).isNullOrEmpty()
        val isCur = (curKey == key && (isCurrentHostConnected || connectingHostKey == key))
        val openCnt = StreamWindowRegistry.openCountForHost(key)
        val hasMediaOrInput = AudioBridge.isActiveForHost(key) ||
            (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForHost(key)) ||
            XrViewShareController.isActiveForHost(key)
        val isConnected = isHostSessionConnected(key, disc.ip)
        val labelText = buildString {
            append(disc.name)
            if (!paired) append(" [${s.tabUnpairedSuffix}]")
            if (openCnt > 0) append(" ($openCnt)")
            if (hasMediaOrInput) append(" •")
        }
        val iconColorHex = if (isConnected) {
            HostColorStore.colorHexForHost(this, key)
        } else {
            LauncherTabColors.HOST_READY_ICON_HEX
        }
        val transportKind = if (disc.isUsbWired) TabTransportKind.USB else TabTransportKind.WIFI
        Triple(disc, labelText, Triple(iconColorHex, transportKind, Pair(isCur, isConnected)))
    }

    val tabsSig = buildString {
        append(isInitialHostSearching).append('|').append(curKey).append('|').append(isCurrentHostConnected)
            .append('|').append(connectingHostKey)
            .append('|').append(isControlCenterMode)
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

    val ccIconColor = Color.parseColor(
        if (isControlCenterMode) "#F8FAFC" else MonochromeTokens.TEXT_SECONDARY
    )
    hostTabsRow.addView(
        createBrowserTabView(
            context = this,
            labelText = s.sidebarControlCenterBtn,
            transportKind = TabTransportKind.NONE,
            iconColorHex = "#F8FAFC",
            isActive = isControlCenterMode,
            isClickableTab = !isControlCenterMode,
            isConnected = true,
            leadingIconView = createControlCenterTabIconView(this, ccIconColor),
        ) {
            setControlCenterMode(true)
        }
    )

    if (tabModels.isEmpty()) {
        val emptyLabel = if (isInitialHostSearching) s.pcSearchingBtn else s.noOnlinePcTab
        hostTabsRow.addView(
            createBrowserTabView(
                context = this,
                labelText = emptyLabel,
                transportKind = TabTransportKind.NONE,
                iconColorHex = LauncherTabColors.HOST_READY_ICON_HEX,
                isActive = false,
                isClickableTab = false,
                isConnected = false,
            ) {}
        )
    } else {
        for ((disc, labelText, meta) in tabModels) {
            val (iconColorHex, transportKind, flags) = meta
            val (isCur, isConnected) = flags
            val isSelectedTab = !isControlCenterMode && isCur
            val openCnt = StreamWindowRegistry.openCountForHost(disc.hostId)
            val showGroupMove = FullSpaceSessionController.isFullSpaceActive && openCnt > 0
            val isGroupMoving = FullSpaceSessionController.isGroupPlacementActive(disc.hostId)
            hostTabsRow.addView(
                createBrowserTabView(
                    context = this,
                    labelText = labelText,
                    transportKind = transportKind,
                    iconColorHex = iconColorHex,
                    isActive = isSelectedTab,
                    isClickableTab = !isSelectedTab,
                    isConnected = isConnected,
                    onDisconnect = if (isConnected) ({ disconnectHostTab(disc) }) else null,
                    onGroupMove = if (showGroupMove) ({ FullSpaceSessionController.toggleGroupPlacementMode(disc.hostId) }) else null,
                    isGroupMoveActive = isGroupMoving,
                    groupMoveDesc = s.groupMoveTabDesc,
                ) {
                    if (isCur && isControlCenterMode) {
                        setControlCenterMode(false)
                    } else {
                        connectToHost(disc)
                    }
                }
            )
        }
    }

    if (isDisplayCanvasInitialized() && curKey.isNotEmpty()) {
        displayCanvas.setHostAccentColor(
            if (isCurrentHostConnected) HostColorStore.colorIntForHost(this, curKey)
            else Color.parseColor(LauncherTabColors.HOST_READY_ICON_HEX)
        )
    }

    hostTabsRow.addView(
        createPlusTabButton(
            context = this,
            desc = s.qrPairBtn,
            onTap = { launchQrScanner() },
            onLongPress = { showHostPickerDialog() }
        )
    )
    refreshControlCenterUi()
}

internal fun LauncherActivity.refreshOrAutoConnect() {
    if (isControlCenterMode || isManuallyDisconnectedStandby) {
        refreshOnlineHostsQuietly(includeSubnetSweep = true)
        return
    }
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
                if (!isManuallyDisconnectedStandby && !isControlCenterMode) {
                    connectToHost(fastHost)
                } else {
                    updateHostTabsUi()
                }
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
            if (!isManuallyDisconnectedStandby && !isControlCenterMode) {
                connectToHost(pairedMatch)
            } else {
                updateHostTabsUi()
            }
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
    cachedSourcesByHost.remove(key)
    cachedDisplayStateByHost.remove(key)
    cachedThumbnailsByHost.remove(key)
    StreamWindowRegistry.clearHostSecureDesktopState(key)
    autoKbAttemptedTransportIsUsb.remove(key)
    refreshControlCenterUi()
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
        AudioBridge.stopHost(key)
    }
    if (PcKeyboardBridge.isRunning && PcKeyboardBridge.isActiveForHost(key)) {
        PcKeyboardBridge.stop(restoreKeyboard = true)
    }
    if (XrViewShareController.isActiveForHost(key)) {
        XrViewShareController.stop(this)
    }

    if (wasCurrent) {
        setStageLoading(false)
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
        setControlCenterMode(true)
    } else if (discoveredHosts.none { isHostSessionConnected(it.hostId, it.ip) }) {
        isManuallyDisconnectedStandby = true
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
    cachedSourcesByHost.remove(lostKey)
    cachedDisplayStateByHost.remove(lostKey)
    cachedThumbnailsByHost.remove(lostKey)
    StreamWindowRegistry.clearHostSecureDesktopState(lostKey)
    autoKbAttemptedTransportIsUsb.remove(lostKey)
    refreshControlCenterUi()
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
        setStageLoading(false)
        currentHost = null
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
        val activeNext = discoveredHosts.firstOrNull {
            it.hostId.isNotEmpty() && it.hostId != lostKey && isHostSessionConnected(it.hostId, it.ip)
        }
        if (activeNext != null) {
            connectToHost(activeNext)
        } else {
            setControlCenterMode(true)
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

private val STAGE_TAB_COUNT_REGEX = Regex("%(?:1\\$)?d")

private fun formatLoadingStageTabLabel(fmt: String): String =
    fmt.replace(STAGE_TAB_COUNT_REGEX, "…")

private suspend fun fetchHostConnectBundle(
    host: DiscoveredHost,
    token: String,
): Triple<SourcesResult, DisplayState?, HostUpdateStatus> = coroutineScope {
    val dDef = async {
        runCatching { Desk2XRProtocol.fetchDisplayState(host.ip, host.port, token) }.getOrNull()
    }
    val uDef = async {
        runCatching { Desk2XRProtocol.pingHost(host.ip, host.port, token) }.getOrDefault(host.updateStatus)
    }
    val s = try {
        Desk2XRProtocol.fetchSources(host.ip, host.port, token)
    } catch (e: Exception) {
        dDef.cancel()
        uDef.cancel()
        throw e
    }
    Triple(s, dDef.await(), uDef.await())
}

internal fun LauncherActivity.connectToHost(host: DiscoveredHost, fromStreamFocus: Boolean = false) {
    isManuallyDisconnectedStandby = false
    val prevConnectedHost = if (isCurrentHostConnected) currentHost else null
    val prevHostKey = currentHostKey()
    val nextKey = host.hostId.ifEmpty { host.ip }
    val switchingHost = (nextKey != prevHostKey)
    val targetAlreadyConnected = isHostSessionConnected(nextKey, host.ip)
    currentHost = host
    val targetStageMode = resolveStageModeForHost(nextKey)
    if (switchingHost) {
        closeAllMonitorSettings()
        isHostUpdatePolling = false
        userInitiatedUpdateHostKey = ""
        lastHostTailscaleStatus = null
        hostUpdateStatus = host.updateStatus
        updateHostUpdateBannerUi()
    }
    if (stageMode != targetStageMode || switchingHost) {
        stageMode = targetStageMode
        updateStageModeUi()
        updateBulkMonitorButton()
    }
    val token = HostStore.findToken(prefs, host)
    if (token.isNullOrEmpty()) {
        if (switchingHost) {
            lastConnectedIp = ""
            lastMonitors = emptyList()
            lastSources = null
            lastDisplayState = null
            displayCanvas.clearThumbnails()
            displayCanvas.setState(emptyList(), emptySet(), HostColorStore.colorIntForHost(this, nextKey))
            appIconGrid.clear()
            lastRenderedWindowsSig = ""
            syncEmbeddedTaskbarDockState()
        }
        connectingHostKey = ""
        setStageLoading(false)
        if (!fromStreamFocus && isControlCenterMode) {
            setControlCenterMode(false)
        }
        updateHostSelectorUi(connected = false)
        if (!fromStreamFocus) {
            promptForPin(host)
        }
        return
    }

    val reqGen = ++connectHostGeneration
    connectingHostKey = nextKey
    val cachedSrc = cachedSourcesByHost[nextKey]
    val cachedSt = cachedDisplayStateByHost[nextKey]
    val cachedThumbs = cachedThumbnailsByHost[nextKey]
    val accentColor = HostColorStore.colorIntForHost(this, nextKey)
    if (cachedSrc != null) {
        isCurrentHostConnected = targetAlreadyConnected || fromStreamFocus
        lastConnectedIp = host.ip
        lastMonitors = cachedSrc.monitors
        lastSources = cachedSrc
        lastDisplayState = cachedSt
        showOnboardingCard(false)
        setStageLoading(false)
        if (!cachedThumbs.isNullOrEmpty()) {
            displayCanvas.replaceThumbnails(cachedThumbs)
        } else if (switchingHost) {
            displayCanvas.clearThumbnails()
        }
        cachedSt?.let { updateDisplayControlUi(it) }
        renderSources(host.ip, cachedSrc, isFreshSnapshot = false)
        updateBulkMonitorButton()
        if (!fromStreamFocus && isControlCenterMode) {
            setControlCenterMode(false)
        }
        updateHostTabsUi()
        updateAudioControlUi()
        updatePcKbControlUi()
        updateXrViewControlUi()
        updateSpatialAudioButtonUi()
    } else {
        if (switchingHost || lastSources == null) {
            isCurrentHostConnected = fromStreamFocus && targetAlreadyConnected
            lastConnectedIp = ""
            lastMonitors = emptyList()
            lastSources = null
            lastDisplayState = null
            displayCanvas.clearThumbnails()
            displayCanvas.setState(emptyList(), emptySet(), accentColor)
            appIconGrid.clear()
            lastRenderedWindowsSig = ""
            syncEmbeddedTaskbarDockState()
            val uiS = AppI18n.s(this)
            stageTabMonitorsBtn.text = formatLoadingStageTabLabel(uiS.stageTabMonitorsFmt)
            stageTabAppsBtn.text = formatLoadingStageTabLabel(uiS.stageTabAppsFmt)
            showOnboardingCard(false)
            setStageLoading(true, AppI18n.fmt(uiS.connectingToFmt, host.name))
        }
        if (!fromStreamFocus && isControlCenterMode) {
            setControlCenterMode(false)
        }
        updateHostTabsUi()
        updateAudioControlUi()
        updatePcKbControlUi()
        updateXrViewControlUi()
        updateSpatialAudioButtonUi()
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
                        resultTriple = fetchHostConnectBundle(activeHost, activeToken)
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
                                resultTriple = fetchHostConnectBundle(activeHost, activeToken)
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
                            val restoreMsg = AppI18n.fmt(AppI18n.s(this@connectToHost).restoringSavedProfileFmt, activeHost.name)
                            statusText.text = restoreMsg
                            if (isStageLoading) {
                                setStageLoading(true, restoreMsg)
                            }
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
            cachedSourcesByHost[activeHostKey] = finalRes
            if (finalSt != null) {
                cachedDisplayStateByHost[activeHostKey] = finalSt
            }
            lastConnectedIp = activeHost.ip
            lastSourcesSyncMs = System.currentTimeMillis()
            AudioBridge.updatePrimaryMonitorForHost(
                activeHostKey,
                finalRes.monitors.firstOrNull { it.isPrimary }?.id
            )
            currentHostVolumePercent(activeHostKey)
            if (!fromStreamFocus) {
                val hasExplicitHostSpkPref = prefs.contains("speaker_on_$activeHostKey")
                val savedHostSpk = if (hasExplicitHostSpkPref) {
                    prefs.getBoolean("speaker_on_$activeHostKey", true)
                } else {
                    true
                }
                val wantSpk = AudioBridge.isSpeakerOn(activeHostKey) || savedHostSpk
                val curMic = AudioBridge.isMicOn(activeHostKey)
                if (wantSpk && currentHostVolumePercent(activeHostKey) == 0 && !hasExplicitHostSpkPref) {
                    AudioBridge.setVolumePercent(100, activeHostKey, notify = false)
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
            if (activeHostKey != nextKey) {
                displayCanvas.clearThumbnails()
            }
            seedKnownAppWindowsBaseline(activeHostKey, finalRes.windows, finalRes.foregroundWindowId)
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
            setStageLoading(false)
            if (!fromStreamFocus) {
                activatedSessionHostKeys.remove(host.hostId.ifEmpty { host.ip })
                HostStore.clearToken(prefs, host)
                updateHostSelectorUi(connected = false)
                promptForPin(host)
            }
        } catch (e: Exception) {
            if (reqGen != connectHostGeneration) return@launch
            setStageLoading(false)
            if (fromStreamFocus) {
                if (prevConnectedHost != null && prevConnectedHost.hostId != host.hostId) {
                    val prevKey = prevConnectedHost.hostId.ifEmpty { prevConnectedHost.ip }
                    currentHost = prevConnectedHost
                    val prevSrc = cachedSourcesByHost[prevKey]
                    val prevSt = cachedDisplayStateByHost[prevKey]
                    val prevThumbs = cachedThumbnailsByHost[prevKey]
                    if (prevSrc != null) {
                        lastConnectedIp = prevConnectedHost.ip
                        lastMonitors = prevSrc.monitors
                        lastSources = prevSrc
                        lastDisplayState = prevSt
                        if (!prevThumbs.isNullOrEmpty()) {
                            displayCanvas.replaceThumbnails(prevThumbs)
                        } else {
                            displayCanvas.clearThumbnails()
                        }
                        prevSt?.let { updateDisplayControlUi(it) }
                        renderSources(prevConnectedHost.ip, prevSrc, isFreshSnapshot = false)
                    }
                    updateHostSelectorUi(connected = true)
                }
                return@launch
            }
            activatedSessionHostKeys.remove(host.hostId.ifEmpty { host.ip })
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
                updateHostTabsUi()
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
            val startGen = connectHostGeneration
            val startKey = initialHost.hostId.ifEmpty { initialHost.ip }
            var activeHost = initialHost
            var activeTok = tok
            val (res, st) = withContext(Dispatchers.IO) {
                try {
                    coroutineScope {
                        val dDef = async {
                            runCatching { Desk2XRProtocol.fetchDisplayState(activeHost.ip, activeHost.port, activeTok) }.getOrNull()
                        }
                        val s = try {
                            Desk2XRProtocol.fetchSources(activeHost.ip, activeHost.port, activeTok)
                        } catch (e: Exception) {
                            dDef.cancel()
                            throw e
                        }
                        s to dDef.await()
                    }
                } catch (_: Exception) {
                    val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == activeHost.hostId }
                        ?: return@withContext (null to null)
                    val alt = HostDiscovery.probeSavedHostFast(saved, 900) ?: return@withContext (null to null)
                    val altTok = HostStore.findTokenByIdOrIp(prefs, alt.hostId, alt.ip, saved.addresses) ?: activeTok
                    activeHost = alt
                    activeTok = altTok
                    coroutineScope {
                        val dDef = async {
                            runCatching { Desk2XRProtocol.fetchDisplayState(activeHost.ip, activeHost.port, activeTok) }.getOrNull()
                        }
                        val s = try {
                            Desk2XRProtocol.fetchSources(activeHost.ip, activeHost.port, activeTok)
                        } catch (e: Exception) {
                            dDef.cancel()
                            throw e
                        }
                        s to dDef.await()
                    }
                }
            }
            if (res == null) return@launch
            val resKey = activeHost.hostId.ifEmpty { activeHost.ip }
            cachedSourcesByHost[resKey] = res
            if (st != null) {
                cachedDisplayStateByHost[resKey] = st
            }
            if (connectHostGeneration != startGen ||
                isManuallyDisconnectedStandby ||
                (currentHostKey().isNotEmpty() && currentHostKey() != startKey && currentHostKey() != resKey)
            ) {
                return@launch
            }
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
                val bgSecureUpdates = ArrayList<Pair<Triple<String, SavedHost, String>, Boolean>>()
                withContext(Dispatchers.IO) {
                    for (bgKey in bgKeys) {
                        val sh = allSaved.firstOrNull { it.hostId == bgKey }
                        if (sh != null && !sh.token.isNullOrEmpty()) {
                            val tok = sh.token
                            var aliveAddr: String? = null
                            for (addr in sh.addresses) {
                                try {
                                    val bgPing = Desk2XRProtocol.pingHost(addr, sh.port, tok)
                                    aliveAddr = addr
                                    bgPing.secureDesktopActive?.let { bgSec ->
                                        bgSecureUpdates.add(Triple(bgKey, sh, addr) to bgSec)
                                    }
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
                for ((triple, bgSec) in bgSecureUpdates) {
                    val (bgKey, sh, aliveAddr) = triple
                    StreamWindowRegistry.notifyHostSecureDesktopState(
                        context = applicationContext,
                        hostKey = bgKey,
                        hostId = sh.hostId,
                        hostName = sh.name,
                        hostIp = aliveAddr,
                        hostPort = sh.port,
                        token = sh.token.orEmpty(),
                        isUsbWired = (aliveAddr == "127.0.0.1"),
                        codec = selectedCodec,
                        bitrateMbps = selectedBitrateMbps,
                        secureActive = bgSec,
                        fromLivePush = false,
                        forceReopen = false,
                    )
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
                if (!isManuallyDisconnectedStandby && !isControlCenterMode && connectingHostKey.isEmpty()) {
                    val saved = HostStore.getLastHost(prefs)
                    if (saved != null && !saved.token.isNullOrEmpty()) {
                        val probed = withContext(Dispatchers.IO) {
                            HostDiscovery.probeSavedHostFast(saved, 900)
                        }
                        if (probed != null && currentHost == null && !isManuallyDisconnectedStandby && !isControlCenterMode && connectingHostKey.isEmpty()) {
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
    val targetHostKey = currentHostKey()
    val targetIp = lastConnectedIp
    val targetPort = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
    val mons = lastMonitors
    val token = currentToken()
    if (targetIp.isEmpty() || token.isNullOrEmpty() || mons.isEmpty()) return
    scope.launch {
        val fetched = withContext(Dispatchers.IO) {
            coroutineScope {
                mons.map { m ->
                    async {
                        val bytes = Desk2XRProtocol.fetchMonitorThumbnail(
                            targetIp, targetPort, token, m.id, 256
                        ) ?: return@async null
                        val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size) ?: return@async null
                        m.id to bmp
                    }
                }.awaitAll().filterNotNull().toMap()
            }
        }
        if (fetched.isNotEmpty() && targetHostKey.isNotEmpty()) {
            cachedThumbnailsByHost.computeIfAbsent(targetHostKey) { HashMap() }.putAll(fetched)
        }
        if (fetched.isNotEmpty() && isActivityVisible &&
            currentHostKey() == targetHostKey && lastConnectedIp == targetIp
        ) {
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
            val targetHostKey = currentHostKey()
            val targetIp = lastConnectedIp
            val targetPort = currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
            val mons = lastMonitors
            val token = currentToken()
            if (targetIp.isEmpty() || token.isNullOrEmpty() || mons.isEmpty()) continue

            val fetched = withContext(Dispatchers.IO) {
                coroutineScope {
                    mons.map { m ->
                        async {
                            val bytes = Desk2XRProtocol.fetchMonitorThumbnail(
                                targetIp, targetPort, token, m.id, 256
                            ) ?: return@async null
                            val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size) ?: return@async null
                            m.id to bmp
                        }
                    }.awaitAll().filterNotNull().toMap()
                }
            }
            if (fetched.isNotEmpty() && targetHostKey.isNotEmpty()) {
                cachedThumbnailsByHost.computeIfAbsent(targetHostKey) { HashMap() }.putAll(fetched)
            }
            if (fetched.isNotEmpty() && isActivityVisible &&
                currentHostKey() == targetHostKey && lastConnectedIp == targetIp
            ) {
                displayCanvas.updateThumbnails(fetched)
                val curStageId = openStageMonitorId
                if (curStageId != null && fetched.containsKey(curStageId)) {
                    monitorPreviewImage.setImageBitmap(fetched[curStageId])
                }
            }
        }
    }
}

