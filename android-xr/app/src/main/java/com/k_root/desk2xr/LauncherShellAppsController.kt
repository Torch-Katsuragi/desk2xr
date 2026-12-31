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

internal fun LauncherActivity.hasExplicitStageModeForHost(hostKey: String): Boolean {
    return hostKey.isNotEmpty() && prefs.contains("stage_mode_$hostKey")
}

internal fun LauncherActivity.resolveStageModeForHost(hostKey: String): String {
    if (hostKey.isEmpty()) return "monitors"
    stageModeByHost[hostKey]?.let { cached ->
        return if (cached == "apps") "apps" else "monitors"
    }
    val saved = prefs.getString("stage_mode_$hostKey", "monitors")
    val norm = if (saved == "apps") "apps" else "monitors"
    stageModeByHost[hostKey] = norm
    return norm
}

internal fun LauncherActivity.saveStageModeForHost(hostKey: String, mode: String) {
    if (hostKey.isEmpty()) return
    val norm = if (mode == "apps") "apps" else "monitors"
    stageModeByHost[hostKey] = norm
    prefs.edit().putString("stage_mode_$hostKey", norm).apply()
}

internal fun LauncherActivity.loadPreAppsDisplaySnapshot(hostKey: String): LauncherActivity.PreAppsDisplaySnapshot? {
    if (hostKey.isEmpty()) return null
    preAppsSnapshotByHost[hostKey]?.let { return it }
    if (!prefs.getBoolean("pre_apps_has_$hostKey", false)) return null
    val snap = LauncherActivity.PreAppsDisplaySnapshot(
        wasArOnly = prefs.getBoolean("pre_apps_ar_$hostKey", false),
        virtualCount = prefs.getInt("pre_apps_virt_$hostKey", 0),
        wasBlackout = prefs.getBoolean("pre_apps_blk_$hostKey", hostKey !in explicitPhysicalLitHosts),
    )
    preAppsSnapshotByHost[hostKey] = snap
    return snap
}

internal fun LauncherActivity.savePreAppsDisplaySnapshot(hostKey: String, snap: LauncherActivity.PreAppsDisplaySnapshot) {
    if (hostKey.isEmpty()) return
    preAppsSnapshotByHost[hostKey] = snap
    prefs.edit()
        .putBoolean("pre_apps_has_$hostKey", true)
        .putBoolean("pre_apps_ar_$hostKey", snap.wasArOnly)
        .putInt("pre_apps_virt_$hostKey", snap.virtualCount)
        .putBoolean("pre_apps_blk_$hostKey", snap.wasBlackout)
        .apply()
}

internal fun LauncherActivity.clearPreAppsDisplaySnapshot(hostKey: String) {
    if (hostKey.isEmpty()) return
    preAppsSnapshotByHost.remove(hostKey)
    prefs.edit()
        .remove("pre_apps_has_$hostKey")
        .remove("pre_apps_ar_$hostKey")
        .remove("pre_apps_virt_$hostKey")
        .remove("pre_apps_blk_$hostKey")
        .apply()
}

internal suspend fun LauncherActivity.ensureAppsModeDisplayIsolationSuspend(
    host: DiscoveredHost,
    hostKey: String,
    token: String,
    initialState: DisplayState?,
): Pair<DisplayState?, SourcesResult?> {
    val ip = host.ip.ifEmpty { lastConnectedIp }
    val port = host.port
    if (ip.isEmpty() || token.isEmpty() || hostKey.isEmpty()) return (null to null)
    val st = initialState ?: runCatching {
        withContext(Dispatchers.IO) { Desk2XRProtocol.fetchDisplayState(ip, port, token) }
    }.getOrNull() ?: return (null to null)

    if (loadPreAppsDisplaySnapshot(hostKey) == null) {
        savePreAppsDisplaySnapshot(
            hostKey,
            LauncherActivity.PreAppsDisplaySnapshot(
                wasArOnly = st.arOnlyMode,
                virtualCount = st.virtualCount,
                wasBlackout = st.physicalBlackout,
            )
        )
    }

    if (st.vddAvailable) {
        if (!st.arOnlyMode) {
            val defPreset = MonitorControlPrefs.getDefaultVirtualPreset(this)
            val prevVirtualIds = lastMonitors.filter { it.isVirtual }.map { it.id }.toSet()
            val hadVirtualBefore = prevVirtualIds.isNotEmpty() || st.virtualCount > 0
            val newSt = try {
                withContext(Dispatchers.IO) {
                    Desk2XRProtocol.setDisplayMode(
                        ip, port, token,
                        arOnly = true,
                        virtualCount = maxOf(1, st.virtualCount),
                        width = defPreset.width,
                        height = defPreset.height,
                        hz = defPreset.hz,
                        dpi = defPreset.dpi,
                    )
                }
            } catch (e: Exception) {
                val lowMsg = e.message?.lowercase().orEmpty()
                if (lowMsg.contains("secure_desktop") || lowMsg.contains("_failed_5")) {
                    throw e
                }
                if (!st.physicalBlackout && st.physicalActiveCount > 0 && hostKey !in explicitPhysicalLitHosts) {
                    val blkSt = runCatching {
                        withContext(Dispatchers.IO) { Desk2XRProtocol.setPhysicalBlackout(ip, port, token, true) }
                    }.getOrNull()
                    return ((blkSt ?: st) to null)
                }
                return (st to null)
            }
            if (!AudioBridge.isSpeakerOn(hostKey)) {
                prefs.edit()
                    .putBoolean("speaker_on_$hostKey", true)
                    .putBoolean("speaker_on", true)
                    .apply()
                AudioBridge.updateConfig(
                    ip, port, token, true, AudioBridge.isMicOn(hostKey), AudioBridge.mutePcOn,
                    context = this, hostId = hostKey, hostName = host.name
                )
            }
            val res = withContext(Dispatchers.IO) {
                Desk2XRProtocol.fetchSources(ip, port, token)
            }
            for (m in res.monitors) {
                if (m.isVirtual && (m.id !in prevVirtualIds || !hadVirtualBefore)) {
                    MonitorControlPrefs.applyDefaultPresetToNewVirtualMonitor(
                        this, m.id, m.width, m.height, hostKey
                    )
                }
            }
            return (newSt to res)
        }
        return (st to null)
    } else {
        if (!st.physicalBlackout && st.physicalActiveCount > 0 && hostKey !in explicitPhysicalLitHosts) {
            val blkSt = runCatching {
                withContext(Dispatchers.IO) { Desk2XRProtocol.setPhysicalBlackout(ip, port, token, true) }
            }.getOrNull()
            return ((blkSt ?: st) to null)
        }
        return (st to null)
    }
}

internal suspend fun LauncherActivity.restoreMonitorsModeFromAppsSuspend(
    host: DiscoveredHost,
    hostKey: String,
    token: String,
    currentState: DisplayState?,
) {
    val ip = host.ip.ifEmpty { lastConnectedIp }
    val port = host.port
    if (ip.isEmpty() || token.isEmpty() || hostKey.isEmpty()) return

    val snap = loadPreAppsDisplaySnapshot(hostKey)
        ?: HostDisplayProfileStore.load(this, hostKey)?.let {
            LauncherActivity.PreAppsDisplaySnapshot(it.arOnlyMode, it.virtualMonitors.size, hostKey !in explicitPhysicalLitHosts)
        }
        ?: LauncherActivity.PreAppsDisplaySnapshot(false, 0, hostKey !in explicitPhysicalLitHosts)
    clearPreAppsDisplaySnapshot(hostKey)

    var st = currentState ?: runCatching {
        withContext(Dispatchers.IO) { Desk2XRProtocol.fetchDisplayState(ip, port, token) }
    }.getOrNull() ?: return
    val defPreset = MonitorControlPrefs.getDefaultVirtualPreset(this)

    if (!snap.wasArOnly) {
        var topologyChanged = false
        if (st.arOnlyMode && st.vddAvailable) {
            st = withContext(Dispatchers.IO) {
                Desk2XRProtocol.setDisplayMode(
                    ip, port, token,
                    arOnly = false,
                    virtualCount = snap.virtualCount.coerceIn(0, 4),
                    width = defPreset.width,
                    height = defPreset.height,
                    hz = defPreset.hz,
                    dpi = defPreset.dpi,
                )
            }
            topologyChanged = true
        }
        if (st.physicalBlackout && !snap.wasBlackout) {
            st = runCatching {
                withContext(Dispatchers.IO) { Desk2XRProtocol.setPhysicalBlackout(ip, port, token, false) }
            }.getOrDefault(st)
        } else if (!st.physicalBlackout && snap.wasBlackout && !st.arOnlyMode && st.physicalActiveCount > 0) {
            st = runCatching {
                withContext(Dispatchers.IO) { Desk2XRProtocol.setPhysicalBlackout(ip, port, token, true) }
            }.getOrDefault(st)
        }
        withContext(Dispatchers.IO) {
            Desk2XRProtocol.restoreHostWorkspace(
                ip, port, token,
                workspace = "monitors",
                minimizeUnseen = true,
                fallbackFrom = "apps",
            )
        }
        delay(90L)
        if (currentHostKey() == hostKey) {
            lastDisplayState = st
            updateDisplayControlUi(st)
            val res = runCatching {
                withContext(Dispatchers.IO) { Desk2XRProtocol.fetchSources(ip, port, token) }
            }.getOrNull() ?: lastSources
            if (res != null) {
                lastMonitors = res.monitors
                recordHostMonitors(hostKey, res.monitors)
                lastSources = res
                StreamWindowRegistry.reconcileWithSources(this, hostKey, res)
                if (FullSpaceSessionController.isFullSpaceActive &&
                    FullSpaceSessionController.hasSavedTabWorkspace(hostKey, "monitors")
                ) {
                    FullSpaceSessionController.restoreFullSpaceTabWorkspace(
                        hostKey = hostKey,
                        mode = "monitors",
                        host = host,
                        ip = ip,
                        token = token,
                        sources = res,
                        fps = selectedFps,
                        bitrateMbps = selectedBitrateMbps,
                        codec = selectedCodec,
                    )
                }
                renderSources(ip, res)
                updateBulkMonitorButton()
                refreshToggleStates()
                if (isActivityVisible) {
                    refreshThumbnailsNow()
                }
                val uiS = AppI18n.s(this)
                val modeStr = if (st.arOnlyMode) uiS.modeShortArOnly else uiS.modeShortNormal
                statusText.text = AppI18n.fmt(
                    uiS.connectedSummaryFmt, host.name, AppI18n.localizeVia(uiS, host.via),
                    modeStr, res.monitors.size, res.windows.size
                )
            }
        }
    } else {
        var res = lastSources
        if (!st.arOnlyMode && st.vddAvailable) {
            st = withContext(Dispatchers.IO) {
                Desk2XRProtocol.setDisplayMode(
                    ip, port, token,
                    arOnly = true,
                    virtualCount = maxOf(1, snap.virtualCount),
                    width = defPreset.width,
                    height = defPreset.height,
                    hz = defPreset.hz,
                    dpi = defPreset.dpi,
                )
            }
        }
        withContext(Dispatchers.IO) {
            Desk2XRProtocol.restoreHostWorkspace(
                ip, port, token,
                workspace = "monitors",
                minimizeUnseen = true,
                fallbackFrom = "apps",
            )
        }
        delay(90L)
        res = runCatching {
            withContext(Dispatchers.IO) { Desk2XRProtocol.fetchSources(ip, port, token) }
        }.getOrNull() ?: res
        if (currentHostKey() == hostKey && res != null) {
            lastDisplayState = st
            updateDisplayControlUi(st)
            lastMonitors = res.monitors
            recordHostMonitors(hostKey, res.monitors)
            lastSources = res
            StreamWindowRegistry.reconcileWithSources(this, hostKey, res)
            if (FullSpaceSessionController.isFullSpaceActive) {
                if (FullSpaceSessionController.hasSavedTabWorkspace(hostKey, "monitors")) {
                    FullSpaceSessionController.restoreFullSpaceTabWorkspace(
                        hostKey = hostKey,
                        mode = "monitors",
                        host = host,
                        ip = ip,
                        token = token,
                        sources = res,
                        fps = selectedFps,
                        bitrateMbps = selectedBitrateMbps,
                        codec = selectedCodec,
                    )
                } else if (StreamWindowRegistry.openMonitorCountForHost(hostKey) == 0) {
                    val targets = res.monitors.filter { it.isVirtual }.ifEmpty { res.monitors }
                    openMonitorBatch(ip, hostKey, targets, res.monitors)
                }
            }
            renderSources(ip, res)
            updateBulkMonitorButton()
            refreshToggleStates()
            if (isActivityVisible) {
                refreshThumbnailsNow()
            }
            val uiS = AppI18n.s(this)
            statusText.text = AppI18n.fmt(uiS.arOnlyRunningFmt, ip, st.virtualCount)
        }
    }
}

internal fun LauncherActivity.setStageMode(mode: String) {
    if (mode != "monitors" && mode != "apps") return
    val h = currentHost
    val hKey = currentHostKey()
    val prevMode = if (hKey.isNotEmpty()) resolveStageModeForHost(hKey) else stageMode
    stageMode = mode
    syncLauncherDefaultFocus()
    if (hKey.isNotEmpty()) {
        saveStageModeForHost(hKey, mode)
    }

    if (mode == "apps") {
        closeAllMonitorSettings()
        if (hKey.isNotEmpty()) {
            if (prevMode != "apps") {
                FullSpaceSessionController.captureFullSpaceTabWorkspace(hKey, "monitors")
            }
            StreamWindowRegistry.closeMonitorsForHost(this, hKey)
            StreamWindowRegistry.clearSecureDesktopUserDismissal(hKey)
            if (prevMode != "apps") {
                lastSources?.let { seedKnownAppWindowsBaseline(hKey, it.windows, it.foregroundWindowId) }
            }
        }
        updateStageModeUi()
        updateBulkMonitorButton()
        lastSources?.let { renderSources(h?.ip ?: lastConnectedIp, it, isFreshSnapshot = false) }
        if (lastSources?.secureDesktopActive == true) {
            notifyLauncherHostSecureDesktopState(true, lastMonitors, fromLivePush = true, forceReopen = true)
        }
        val tok = currentToken()
        if (isCurrentHostConnected && h != null && !tok.isNullOrEmpty() && hKey.isNotEmpty() && !isBusyTopology) {
            val initSt = if (prevMode != "apps") lastDisplayState else null
            isBusyTopology = true
            suppressAppsAutoPopDepth++
            scope.launch {
                try {
                    val ip = h.ip.ifEmpty { lastConnectedIp }
                    val preFresh = runCatching {
                        withContext(Dispatchers.IO) { Desk2XRProtocol.fetchSources(ip, h.port, tok) }
                    }.getOrNull()
                    if (preFresh?.secureDesktopActive == true || (preFresh == null && lastSources?.secureDesktopActive == true)) {
                        pendingPostUnlockSetupHosts.add(hKey)
                        if (currentHostKey() == hKey) {
                            val useRes = preFresh ?: lastSources
                            if (useRes != null) {
                                lastMonitors = useRes.monitors
                                recordHostMonitors(hKey, useRes.monitors)
                                lastSources = useRes
                                StreamWindowRegistry.reconcileWithSources(this@setStageMode, hKey, useRes)
                                renderSources(ip, useRes, isFreshSnapshot = false)
                            }
                            notifyLauncherHostSecureDesktopState(
                                true,
                                useRes?.monitors ?: lastMonitors,
                                fromLivePush = true,
                                forceReopen = true,
                            )
                            updateBulkMonitorButton()
                        }
                        return@launch
                    }
                    if (prevMode != "apps") {
                        withContext(Dispatchers.IO) {
                            Desk2XRProtocol.saveHostWorkspace(ip, h.port, tok, "monitors")
                        }
                    }
                    val (newSt, newRes) = ensureAppsModeDisplayIsolationSuspend(h, hKey, tok, initSt)
                    if (currentHostKey() == hKey) {
                        if (newSt != null) {
                            lastDisplayState = newSt
                            updateDisplayControlUi(newSt)
                        }
                        if (prevMode != "apps") {
                            withContext(Dispatchers.IO) {
                                Desk2XRProtocol.restoreHostWorkspace(
                                    ip, h.port, tok,
                                    workspace = "apps",
                                    minimizeUnseen = true,
                                    fallbackFrom = "monitors",
                                )
                            }
                            delay(90L)
                        }
                        val freshRes = runCatching {
                            withContext(Dispatchers.IO) { Desk2XRProtocol.fetchSources(ip, h.port, tok) }
                        }.getOrNull() ?: newRes
                        if (currentHostKey() == hKey) {
                            if (freshRes != null) {
                                lastMonitors = freshRes.monitors
                                recordHostMonitors(hKey, freshRes.monitors)
                                lastSources = freshRes
                                StreamWindowRegistry.reconcileWithSources(this@setStageMode, hKey, freshRes)
                                seedKnownAppWindowsBaseline(hKey, freshRes.windows, freshRes.foregroundWindowId)
                                if (FullSpaceSessionController.isFullSpaceActive && prevMode != "apps") {
                                    FullSpaceSessionController.restoreFullSpaceTabWorkspace(
                                        hostKey = hKey,
                                        mode = "apps",
                                        host = h,
                                        ip = ip,
                                        token = tok,
                                        sources = freshRes,
                                        fps = selectedFps,
                                        bitrateMbps = selectedBitrateMbps,
                                        codec = selectedCodec,
                                    )
                                    refreshToggleStates()
                                }
                                renderSources(ip, freshRes)
                            } else {
                                refreshAppWindowsNow()
                            }
                            updateBulkMonitorButton()
                            if (newSt != null) {
                                val uiS = AppI18n.s(this@setStageMode)
                                statusText.text = when {
                                    newSt.arOnlyMode -> AppI18n.fmt(uiS.arOnlyRunningFmt, ip, newSt.virtualCount)
                                    newSt.physicalBlackout -> AppI18n.fmt(uiS.blackoutActiveStatusFmt, h.name)
                                    else -> statusText.text
                                }
                            }
                        }
                    }
                } catch (e: Exception) {
                    val lowMsg = e.message?.lowercase().orEmpty()
                    if (lowMsg.contains("secure_desktop") || lowMsg.contains("_failed_5")) {
                        pendingPostUnlockSetupHosts.add(hKey)
                        if (currentHostKey() == hKey) {
                            val ip = h.ip.ifEmpty { lastConnectedIp }
                            val fresh = runCatching {
                                withContext(Dispatchers.IO) { Desk2XRProtocol.fetchSources(ip, h.port, tok) }
                            }.getOrNull()
                            if (fresh != null) {
                                lastSources = fresh
                                lastMonitors = fresh.monitors
                                renderSources(ip, fresh, isFreshSnapshot = false)
                            }
                            notifyLauncherHostSecureDesktopState(
                                true,
                                fresh?.monitors ?: lastMonitors,
                                fromLivePush = true,
                                forceReopen = true,
                            )
                        }
                    } else if (currentHostKey() == hKey) {
                        statusText.text = formatModeSwitchError(e.message ?: "")
                    }
                } finally {
                    suppressAppsAutoPopDepth = (suppressAppsAutoPopDepth - 1).coerceAtLeast(0)
                    isBusyTopology = false
                }
            }
        } else {
            refreshAppWindowsNow()
        }
    } else {
        if (shellAutoOpenHostKey == hKey) {
            shellAutoOpenJob?.cancel()
            shellAutoOpenJob = null
        }
        flyoutRemoteCloseJob?.cancel()
        flyoutRemoteCloseJob = null
        lastRenderedFlyoutOpenState = false
        if (hKey.isNotEmpty()) {
            if (prevMode == "apps") {
                FullSpaceSessionController.captureFullSpaceTabWorkspace(hKey, "apps")
            }
            StreamWindowRegistry.closeAppAndShellWindowsForHost(this, hKey)
        }
        updateStageModeUi()
        updateBulkMonitorButton()
        lastSources?.let { renderSources(h?.ip ?: lastConnectedIp, it, isFreshSnapshot = false) }
        val tok = currentToken()
        if (prevMode == "apps" && isCurrentHostConnected && h != null && !tok.isNullOrEmpty() && hKey.isNotEmpty() && !isBusyTopology) {
            isBusyTopology = true
            scope.launch {
                try {
                    val ip = h.ip.ifEmpty { lastConnectedIp }
                    withContext(Dispatchers.IO) {
                        Desk2XRProtocol.saveHostWorkspace(ip, h.port, tok, "apps")
                    }
                    restoreMonitorsModeFromAppsSuspend(h, hKey, tok, lastDisplayState)
                } catch (e: Exception) {
                    if (currentHostKey() == hKey) {
                        statusText.text = formatModeSwitchError(e.message ?: "")
                    }
                } finally {
                    isBusyTopology = false
                }
            }
        }
    }
}

internal fun LauncherActivity.syncStageHeaderResponsiveUi() {
    if (!isStageTabMonitorsBtnInitialized() || !isAppIconGridInitialized()) return
    val inApps = !isOnboardingShown && stageMode == "apps"
    val barW = if (isStageHeaderBarInitialized()) stageHeaderBar.width else 0
    val showHint = inApps && (barW == 0 || barW >= dp(340))
    appGridHoverInfoView.visibility = if (showHint) View.VISIBLE else View.GONE
    if (isStageHeaderFlexSpacerInitialized()) {
        stageHeaderFlexSpacer.visibility = if (inApps && !showHint) View.VISIBLE else View.GONE
    }
}

internal fun LauncherActivity.syncSidebarAppsModeVisibility() {
    val hideMonOnly = (stageMode == "apps" && !isOnboardingShown)
    if (isModeBtnInitialized()) {
        modeBtn.visibility = if (hideMonOnly) View.GONE else View.VISIBLE
    }
    if (isModeBtnSpacerInitialized()) {
        modeBtnSpacer.visibility = if (hideMonOnly) View.GONE else View.VISIBLE
    }
    if (isAddVirtMonBtnInitialized()) {
        addVirtMonBtn.visibility = if (hideMonOnly) View.GONE else View.VISIBLE
    }
    if (isAddVirtMonBtnSpacerInitialized()) {
        addVirtMonBtnSpacer.visibility = if (hideMonOnly) View.GONE else View.VISIBLE
    }
    val hideBlackoutInApps = hideMonOnly && (lastDisplayState == null || lastDisplayState?.vddAvailable == true)
    if (isBlackoutBtnInitialized()) {
        blackoutBtn.visibility = if (hideBlackoutInApps) View.GONE else View.VISIBLE
    }
    if (isBlackoutBtnSpacerInitialized()) {
        blackoutBtnSpacer.visibility = if (hideBlackoutInApps) View.GONE else View.VISIBLE
    }
    if (isSpatialAudioBtnInitialized()) {
        spatialAudioBtn.visibility = if (hideMonOnly) View.GONE else View.VISIBLE
    }
    if (isSpatialAudioBtnSpacerInitialized()) {
        spatialAudioBtnSpacer.visibility = if (hideMonOnly) View.GONE else View.VISIBLE
    }
    if (isPresetsBtnInitialized()) {
        val s = AppI18n.s(this)
        val canPresets = (currentHost != null && isCurrentHostConnected &&
            (stageMode == "apps" || lastDisplayState?.vddAvailable == true))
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

internal fun LauncherActivity.updateStageModeUi() {
    if (!isStageTabMonitorsBtnInitialized() || !isDisplayCanvasInitialized() || !isAppIconGridInitialized()) return
    val s = AppI18n.s(this)
    val inApps = (stageMode == "apps")
    if (inApps) {
        stylePillButton(stageTabMonitorsBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 16, strokeHex = MonochromeTokens.BORDER_SUBTLE)
        stylePillButton(stageTabAppsBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 16)
    } else {
        stylePillButton(stageTabMonitorsBtn, MonochromeTokens.ACCENT_LIGHT, Color.parseColor(MonochromeTokens.ON_ACCENT_DARK), cornerDp = 16)
        stylePillButton(stageTabAppsBtn, MonochromeTokens.SURFACE_CONTAINER_HIGH, Color.parseColor(MonochromeTokens.TEXT_PRIMARY), cornerDp = 16, strokeHex = MonochromeTokens.BORDER_SUBTLE)
    }
    syncSidebarAppsModeVisibility()
    if (isOnboardingShown) {
        displayCanvas.visibility = View.VISIBLE
        appIconGrid.visibility = View.GONE
        appGridHoverInfoView.visibility = View.GONE
        appGridRefreshBtn.visibility = View.GONE
        if (isStageHeaderFlexSpacerInitialized()) {
            stageHeaderFlexSpacer.visibility = View.GONE
        }
    } else {
        displayCanvas.visibility = if (inApps) View.GONE else View.VISIBLE
        appIconGrid.visibility = if (inApps) View.VISIBLE else View.GONE
        appGridRefreshBtn.visibility = if (inApps) View.VISIBLE else View.GONE
        if (inApps) {
            appGridHoverInfoView.text = s.appGridHint
        }
        syncStageHeaderResponsiveUi()
    }
    syncEmbeddedTaskbarDockState()
}

internal fun LauncherActivity.syncEmbeddedTaskbarDockState() {
    if (!isEmbeddedTaskbarDockInitialized() || !isAppIconGridInitialized()) return
    val h = currentHost
    val hKey = currentHostKey()
    val ip = h?.ip?.takeIf { it.isNotEmpty() } ?: lastConnectedIp
    val tok = currentToken().orEmpty()
    val tb = lastSources?.shellTaskbar
    val shouldShow = isActivityVisible &&
        !isOnboardingShown &&
        !isAppSettingsOpen &&
        stageMode == "apps" &&
        isCurrentHostConnected &&
        h != null &&
        ip.isNotEmpty() &&
        tok.isNotEmpty() &&
        tb?.dockStreamAvailable == true
    val isPoppedOut = shouldShow && hKey.isNotEmpty() &&
        StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(hKey, "shell", "taskbar"))

    val openWinIds = if (hKey.isNotEmpty()) {
        lastSources?.windows
            ?.filter { StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(hKey, "window", it.id)) }
            ?.map { it.id }
            ?.toSet()
            .orEmpty()
    } else emptySet()
    val accentColor = HostColorStore.colorIntForHost(this, hKey)

    embeddedTaskbarDock.bindState(
        shouldShow = shouldShow,
        isPoppedOut = isPoppedOut,
        hostKey = hKey,
        hostId = h?.hostId ?: "",
        hostName = h?.name ?: "",
        ip = ip,
        port = h?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT,
        token = tok,
        isUsbWired = h?.isUsbWired == true || ip == "127.0.0.1",
        codec = selectedCodec,
        bitrateMbps = selectedBitrateMbps,
        info = tb,
        openWindowIds = openWinIds,
        accentColor = accentColor,
    )
    appIconGrid.setBottomDockInsetPx(embeddedTaskbarDock.collapsedDockInsetPx())
    syncLauncherDefaultFocus()
}

internal fun LauncherActivity.openOrSyncShellFlyoutWindow(open: Boolean, flyoutW: Int, flyoutH: Int) {
    val h = currentHost ?: return
    val hKey = currentHostKey()
    val ip = h.ip.ifEmpty { lastConnectedIp }
    if (hKey.isEmpty() || ip.isEmpty()) return
    val flyoutUri = StreamWindowRegistry.buildUri(hKey, "shell", "flyout")
    lastSources?.let { cur ->
        val curTb = cur.shellTaskbar
        if (curTb != null && curTb.flyoutOpen != open) {
            lastSources = cur.copy(shellTaskbar = curTb.copy(flyoutOpen = open))
        }
    }
    lastRenderedFlyoutOpenHostKey = hKey
    lastRenderedFlyoutOpenState = open
    if (!open) {
        lastRenderedFlyoutOpenState = false
        flyoutRemoteCloseJob?.cancel()
        flyoutRemoteCloseJob = null
        if (StreamWindowRegistry.isOpen(this, flyoutUri)) {
            StreamWindowRegistry.close(this, flyoutUri, closedRemotely = true)
        }
        return
    }
    flyoutRemoteCloseJob?.cancel()
    flyoutRemoteCloseJob = null
    if (lastSources?.secureDesktopActive == true) return
    if (StreamWindowRegistry.isFlyoutAutoOpenSuppressed()) return
    if (StreamWindowRegistry.isOpen(this, flyoutUri)) return
    openStreamWindow(
        ip = ip,
        type = "shell",
        id = "flyout",
        label = AppI18n.s(this).shellFlyoutWindowTitle,
        srcW = flyoutW.coerceIn(144, 1600),
        srcH = flyoutH.coerceIn(96, 1400),
        isResizable = false,
        codecOverride = "h264",
    )
}

internal fun LauncherActivity.notifyLauncherHostSecureDesktopState(
    secureActive: Boolean,
    monitors: List<MonitorItem>,
    fromLivePush: Boolean = true,
    forceReopen: Boolean = false,
) {
    val h = currentHost ?: return
    val hKey = currentHostKey()
    val ip = h.ip.ifEmpty { lastConnectedIp }
    val tok = currentToken().orEmpty()
    if (hKey.isEmpty() || ip.isEmpty() || tok.isEmpty()) return
    var secureChanged = false
    lastSources?.let { cur ->
        if (cur.secureDesktopActive != secureActive) {
            val updated = cur.copy(secureDesktopActive = secureActive)
            lastSources = updated
            secureChanged = true
            if (stageMode == "apps") {
                renderSources(ip, updated, isFreshSnapshot = false)
            }
        }
    }
    val prim = monitors.firstOrNull { it.isPrimary } ?: monitors.firstOrNull()
    StreamWindowRegistry.notifyHostSecureDesktopState(
        context = applicationContext,
        hostKey = hKey,
        hostId = h.hostId,
        hostName = h.name,
        hostIp = ip,
        hostPort = h.port,
        token = tok,
        isUsbWired = h.isUsbWired || ip == "127.0.0.1",
        codec = selectedCodec,
        bitrateMbps = selectedBitrateMbps,
        secureActive = secureActive,
        primaryW = prim?.width ?: 1920,
        primaryH = prim?.height ?: 1080,
        fromLivePush = fromLivePush,
        forceReopen = forceReopen,
    )
    if (secureActive) {
        if (resolveStageModeForHost(hKey) == "apps" ||
            lastDisplayState?.arOnlyMode == true ||
            lastDisplayState?.physicalBlackout == true
        ) {
            pendingPostUnlockSetupHosts.add(hKey)
        }
    }
    if (secureChanged || stageMode == "apps" || forceReopen) {
        refreshToggleStates()
    }
    if (!secureActive) {
        maybeRunDeferredPostUnlockSetup(hKey)
    }
}

internal fun LauncherActivity.toggleSecureDesktopWindowFromAppsTab() {
    val h = currentHost ?: return
    val hKey = currentHostKey()
    if (hKey.isEmpty()) return
    val secureUri = StreamWindowRegistry.buildUri(hKey, "secure", "desktop")
    if (StreamWindowRegistry.isOpen(this, secureUri)) {
        StreamWindowRegistry.close(this, secureUri, closedRemotely = false)
        refreshToggleStates()
    } else {
        notifyLauncherHostSecureDesktopState(
            secureActive = true,
            monitors = lastMonitors,
            fromLivePush = true,
            forceReopen = true,
        )
    }
}

internal fun LauncherActivity.toggleVrSpaceFromAppsTab() {
    val h = currentHost ?: return
    val hKey = currentHostKey()
    val ip = lastConnectedIp.ifEmpty { h.ip }
    if (ip.isEmpty()) return
    if (FullSpaceSessionController.isPcvrSessionActiveForHost(hKey, ip)) {
        markVrPromptDismissedForHost(hKey)
        FullSpaceSessionController.stopPcvrSession()
        refreshVrTileInAppGrid()
        return
    }
    val tok = currentToken().orEmpty()
    if (tok.isEmpty()) return
    MonitorControlPrefs.setExperimentalPcvrEnabled(this, true)
    MonitorControlPrefs.setPcvrMicMuted(this, false)
    FullSpaceSessionController.startPcvrSession(
        act = this,
        hostIp = ip,
        hostPort = h.port,
        authToken = tok,
        isUsbWired = h.isUsbWired || ip == "127.0.0.1",
        testPattern = false,
        hostKey = hKey,
    )
    refreshVrTileInAppGrid()
}

internal fun LauncherActivity.armShellAppAutoOpenWatch(
    hostKey: String,
    forceOpenEvenWithMonitor: Boolean = false,
    targetAppId: String = "",
) {
    if (hostKey.isEmpty() || hostKey != currentHostKey()) return
    val allowWithMonitor = forceOpenEvenWithMonitor || stageMode == "apps"
    if (!allowWithMonitor && StreamWindowRegistry.openMonitorCountForHost(hostKey) > 0) return
    val h = currentHost ?: return
    val tok = currentToken() ?: return
    val ip = h.ip.ifEmpty { lastConnectedIp }
    if (ip.isEmpty()) return

    val now = android.os.SystemClock.uptimeMillis()
    val prevActive = shellAutoOpenJob?.isActive == true &&
        shellAutoOpenHostKey == hostKey &&
        now < shellAutoOpenDeadlineMs
    shellAutoOpenDeadlineMs = now + 10_000L
    shellAutoOpenAllowWithMonitor = if (prevActive) (shellAutoOpenAllowWithMonitor || allowWithMonitor) else allowWithMonitor
    if (targetAppId.isNotEmpty()) {
        shellAutoOpenTargetAppId = targetAppId
    }
    if (!prevActive || shellAutoOpenedWinId.isNotEmpty() || targetAppId.isNotEmpty()) {
        shellAutoOpenHostKey = hostKey
        shellBaselineMinById = lastSources?.windows?.associate { it.id to it.minimized } ?: emptyMap()
        shellBaselineFgId = lastSources?.foregroundWindowId.orEmpty()
        shellAutoOpenedWinId = ""
        shellAutoOpenedTriedIds.clear()
    }
    if (shellAutoOpenJob?.isActive == true && shellAutoOpenHostKey == hostKey) {
        return
    }
    shellAutoOpenJob?.cancel()
    shellAutoOpenJob = scope.launch {
        val pollDelays = longArrayOf(180L, 280L, 420L, 650L, 950L, 1400L, 2000L, 2600L)
        var step = 0
        while (isActive && android.os.SystemClock.uptimeMillis() <= shellAutoOpenDeadlineMs) {
            val waitMs = pollDelays.getOrElse(step) { 1500L }
            step++
            delay(waitMs)
            if (hostKey != currentHostKey()) break
            if (!shellAutoOpenAllowWithMonitor && StreamWindowRegistry.openMonitorCountForHost(hostKey) > 0) break
            val fresh = try {
                withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(ip, h.port, tok)
                }
            } catch (_: Exception) {
                continue
            }
            if (hostKey != currentHostKey()) break
            lastSources = fresh
            lastMonitors = fresh.monitors
            renderSources(ip, fresh)

            if (!shellAutoOpenAllowWithMonitor && StreamWindowRegistry.openMonitorCountForHost(hostKey) > 0) break

            val openedId = shellAutoOpenedWinId
            val openedStillAlive = openedId.isNotEmpty() &&
                fresh.windows.any { it.id == openedId && !it.minimized } &&
                StreamWindowRegistry.isOpen(this@armShellAppAutoOpenWatch, StreamWindowRegistry.buildUri(hostKey, "window", openedId))
            if (openedStillAlive) continue

            val wantAppId = shellAutoOpenTargetAppId
            var winner: WindowItem? = null
            if (wantAppId.isNotEmpty()) {
                val matchedTb = fresh.shellTaskbar?.items?.firstOrNull {
                    it.kind == "app" && it.appId.equals(wantAppId, ignoreCase = true)
                }
                if (matchedTb != null && matchedTb.windowIds.isNotEmpty()) {
                    val matchedWins = fresh.windows.filter { w ->
                        w.id in matchedTb.windowIds &&
                            w.id !in shellAutoOpenedTriedIds &&
                            !StreamWindowRegistry.isOpen(this@armShellAppAutoOpenWatch, StreamWindowRegistry.buildUri(hostKey, "window", w.id))
                    }
                    winner = matchedWins.firstOrNull { !it.minimized } ?: matchedWins.firstOrNull()
                }
            }
            if (winner == null) {
                val candidates = fresh.windows.filter { w ->
                    !w.minimized &&
                        w.id !in shellAutoOpenedTriedIds &&
                        !StreamWindowRegistry.isOpen(this@armShellAppAutoOpenWatch, StreamWindowRegistry.buildUri(hostKey, "window", w.id))
                }
                val brandNew = candidates.firstOrNull { !shellBaselineMinById.containsKey(it.id) }
                val restored = candidates.firstOrNull { shellBaselineMinById[it.id] == true && !it.minimized }
                val newlyFg = if (fresh.foregroundWindowId.isNotEmpty()) {
                    candidates.firstOrNull { it.id == fresh.foregroundWindowId && it.id != shellBaselineFgId }
                } else null
                winner = brandNew ?: restored ?: newlyFg
            }
            if (winner != null) {
                shellAutoOpenedWinId = winner.id
                shellAutoOpenedTriedIds.add(winner.id)
                val wasTargeted = wantAppId.isNotEmpty()
                shellAutoOpenTargetAppId = ""
                val (winW, winH) = normalizeAppWindowSrcDims(winner.width, winner.height)
                openStreamWindow(
                    ip = ip,
                    type = "window",
                    id = winner.id,
                    label = winner.title,
                    srcW = winW,
                    srcH = winH,
                    isResizable = winner.resizable,
                )
                refreshToggleStates()
                if (wasTargeted) break
            }
        }
        shellAutoOpenTargetAppId = ""
        shellAutoOpenAllowWithMonitor = false
    }
}

internal fun LauncherActivity.dispatchShellTaskbarActionWithFollowUp(
    ip: String,
    port: Int,
    tok: String,
    hKey: String,
    kind: String,
    appId: String,
    cx: Int,
    cy: Int,
    button: String,
    windowId: String = "",
) {
    StreamWindowRegistry.markShellFlyoutTriggerInteraction()
    scope.launch {
        withContext(Dispatchers.IO) {
            Desk2XRProtocol.triggerShellTaskbarAction(
                ip = ip,
                port = port,
                token = tok,
                kind = kind,
                appId = appId,
                cx = cx,
                cy = cy,
                button = button,
                windowId = windowId,
            )
        }
        if (button == "right") {
            delay(180L)
            if (currentHostKey() == hKey) syncSourcesQuietly()
            delay(270L)
            if (currentHostKey() == hKey) syncSourcesQuietly()
            delay(650L)
            if (currentHostKey() == hKey) syncSourcesQuietly()
        } else if (button == "left") {
            delay(700L)
            if (currentHostKey() == hKey) syncSourcesQuietly()
            delay(1100L)
            if (currentHostKey() == hKey) syncSourcesQuietly()
        }
    }
}

internal fun LauncherActivity.triggerWindowTaskbarContextMenuFromGrid(
    window: WindowItem,
    taskbarItem: ShellTaskbarItem?,
) {
    val h = currentHost ?: return
    val ip = h.ip.ifEmpty { lastConnectedIp }
    val port = h.port
    val tok = currentToken().orEmpty()
    val hKey = currentHostKey()
    if (ip.isEmpty() || tok.isEmpty()) return
    StreamWindowRegistry.markShellFlyoutTriggerInteraction()
    dispatchShellTaskbarActionWithFollowUp(
        ip = ip,
        port = port,
        tok = tok,
        hKey = hKey,
        kind = "app",
        appId = taskbarItem?.appId.orEmpty(),
        cx = taskbarItem?.cx ?: 0,
        cy = taskbarItem?.cy ?: 0,
        button = "right",
        windowId = window.id,
    )
}

internal fun LauncherActivity.triggerPinnedTaskbarAppFromGrid(item: ShellTaskbarItem, button: String) {
    val h = currentHost ?: return
    val ip = h.ip.ifEmpty { lastConnectedIp }
    val port = h.port
    val tok = currentToken().orEmpty()
    val hKey = currentHostKey()
    if (ip.isEmpty() || tok.isEmpty()) return
    if (button == "left") {
        val existingWin = if (item.windowIds.isNotEmpty()) {
            val matches = lastSources?.windows.orEmpty().filter { it.id in item.windowIds }
            matches.firstOrNull { !it.minimized } ?: matches.firstOrNull()
        } else null
        if (existingWin != null) {
            val (winW, winH) = normalizeAppWindowSrcDims(existingWin.width, existingWin.height)
            openStreamWindow(
                ip = ip,
                type = "window",
                id = existingWin.id,
                label = existingWin.title,
                srcW = winW,
                srcH = winH,
                isResizable = existingWin.resizable,
            )
            refreshToggleStates()
            return
        }
        armShellAppAutoOpenWatch(
            hostKey = hKey,
            forceOpenEvenWithMonitor = true,
            targetAppId = item.appId,
        )
    }
    dispatchShellTaskbarActionWithFollowUp(
        ip = ip,
        port = port,
        tok = tok,
        hKey = hKey,
        kind = item.kind,
        appId = item.appId,
        cx = item.cx,
        cy = item.cy,
        button = button,
    )
}

internal fun LauncherActivity.seedKnownAppWindowsBaseline(
    hostKey: String,
    windows: List<WindowItem>,
    foregroundWindowId: String = "",
) {
    if (hostKey.isEmpty()) return
    knownAppWindowStatesByHost[hostKey] = windows.associate { it.id to it.minimized }
    if (foregroundWindowId.isNotEmpty()) {
        knownForegroundWindowIdByHost[hostKey] = foregroundWindowId
    }
}

internal fun LauncherActivity.syncBackgroundHostWindowsForAutoPop(hostKey: String) {
    if (hostKey.isEmpty() || isFinishing || isDestroyed) return
    if (!bgWindowSyncInFlightHosts.add(hostKey)) return
    scope.launch {
        try {
            val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == hostKey }
            val bgHost = discoveredHosts.firstOrNull { it.hostId == hostKey || it.ip == hostKey }
                ?: StreamWindowRegistry.findDiscoveredHostForActiveStream(hostKey)
                ?: saved?.let { sh ->
                    val ip = sh.addresses.firstOrNull().orEmpty()
                    if (ip.isNotEmpty()) {
                        DiscoveredHost(
                            hostId = sh.hostId,
                            ip = ip,
                            name = sh.name,
                            port = sh.port,
                            addresses = sh.addresses,
                            via = if (ip == "127.0.0.1") "USB" else "LAN",
                            isUsbWired = (ip == "127.0.0.1"),
                            recommendedCodec = "hevc10",
                        )
                    } else null
                } ?: return@launch
            val bgTok = HostStore.findToken(prefs, bgHost)
                ?: saved?.token?.takeIf { it.isNotEmpty() }
                ?: return@launch
            val freshRes = runCatching {
                withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(bgHost.ip, bgHost.port, bgTok)
                }
            }.getOrNull() ?: return@launch
            cachedSourcesByHost[hostKey] = freshRes
            recordHostMonitors(hostKey, freshRes.monitors)
            handleAppsModeNewWindowsAutoPop(
                hostKey = hostKey,
                ip = bgHost.ip,
                res = freshRes,
                hostOverride = bgHost,
                tokenOverride = bgTok,
            )
        } finally {
            bgWindowSyncInFlightHosts.remove(hostKey)
        }
    }
}

internal fun LauncherActivity.handleAppsModeNewWindowsAutoPop(
    hostKey: String,
    ip: String,
    res: SourcesResult,
    hostOverride: DiscoveredHost? = null,
    tokenOverride: String? = null,
) {
    if (hostKey.isEmpty() || ip.isEmpty()) return
    val hostInAppsMode = (resolveStageModeForHost(hostKey) == "apps")
    val currentMap = res.windows.associate { it.id to it.minimized }
    val fgWindow = res.foregroundWindowId.takeIf { it.isNotEmpty() }?.let { fid ->
        res.windows.firstOrNull { it.id == fid && !it.minimized }
    }
    if (res.secureDesktopActive) {
        return
    }
    val prevMap = knownAppWindowStatesByHost[hostKey]
    val prevFgId = knownForegroundWindowIdByHost[hostKey].orEmpty()
    // Update baseline before launching so re-entrant renders never double-pop.
    knownAppWindowStatesByHost[hostKey] = currentMap
    knownForegroundWindowIdByHost[hostKey] = fgWindow?.id.orEmpty()

    if (prevMap == null || suppressAppsAutoPopDepth > 0 || isBusyTopology) {
        pendingTransientAutoPopJobsByHost.remove(hostKey)?.cancel()
        pendingTransientNewWindowFirstSeenByHost.remove(hostKey)
        return
    }

    val fgChanged = (fgWindow != null && fgWindow.id != prevFgId)
    val prevFgClosedOrMinimized = prevFgId.isNotEmpty() &&
        (!currentMap.containsKey(prevFgId) || (prevMap[prevFgId] == false && currentMap[prevFgId] == true))
    val intentionalFgActivation = fgChanged && !prevFgClosedOrMinimized

    // If Windows intentionally brought an already-open App Window to the foreground,
    // fire a Full Space shooting-star / meteor trail from the current focused panel to it.
    if (intentionalFgActivation && fgWindow != null) {
        val fgUri = StreamWindowRegistry.buildUri(hostKey, "window", fgWindow.id)
        val fgUriStr = fgUri.toString()
        if (StreamWindowRegistry.isOpen(this, fgUri)) {
            if (FullSpaceSessionController.isFullSpaceActive &&
                !FullSpaceSessionController.isHostHidden(hostKey) &&
                StreamWindowRegistry.currentLastInteractedUri() != fgUriStr
            ) {
                FullSpaceSessionController.focusPanelFromRemoteOs(
                    hostKey = hostKey,
                    targetUriStr = fgUriStr,
                )
            }
        }
    }

    if (!hostInAppsMode) {
        pendingTransientAutoPopJobsByHost.remove(hostKey)?.cancel()
        pendingTransientNewWindowFirstSeenByHost.remove(hostKey)
        return
    }

    val pendingMap = pendingTransientNewWindowFirstSeenByHost.getOrPut(hostKey) { HashMap() }
    val aliveOpenableIds = HashSet<String>(res.windows.size)
    for (w in res.windows) {
        if (!w.minimized && !StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(hostKey, "window", w.id))) {
            aliveOpenableIds.add(w.id)
        }
    }
    pendingMap.keys.retainAll(aliveOpenableIds)

    val nowUptimeMs = android.os.SystemClock.uptimeMillis()
    val readyCandidates = ArrayList<WindowItem>()
    val deferredCandidates = ArrayList<WindowItem>()
    for (w in res.windows) {
        if (w.minimized) continue
        val wUri = StreamWindowRegistry.buildUri(hostKey, "window", w.id)
        if (StreamWindowRegistry.isOpen(this, wUri)) {
            continue
        }
        val isBrandNew = !prevMap.containsKey(w.id) || pendingMap.containsKey(w.id)
        val isRestoredToFg = prevMap[w.id] == true && !w.minimized && w.id == res.foregroundWindowId
        val isActivatedExistingFg = intentionalFgActivation && w.id == fgWindow?.id &&
            !StreamWindowRegistry.wasRecentlyClosedByUser(wUri.toString(), 3500L)
        if (!(isBrandNew || isRestoredToFg || isActivatedExistingFg)) continue

        if (isBrandNew && !isRestoredToFg && !isActivatedExistingFg) {
            val isFg = (w.id == res.foregroundWindowId)
            val firstSeen = pendingMap[w.id] ?: nowUptimeMs
            val elapsed = (nowUptimeMs - firstSeen).coerceAtLeast(0L)
            if (AutoPopFilterPolicy.shouldAutoPopNewWindowNow(w.width, w.height, isFg, elapsed)) {
                pendingMap.remove(w.id)
                readyCandidates.add(w)
            } else {
                pendingMap[w.id] = firstSeen
                deferredCandidates.add(w)
            }
        } else {
            pendingMap.remove(w.id)
            readyCandidates.add(w)
        }
    }
    if (pendingMap.isEmpty()) {
        pendingTransientNewWindowFirstSeenByHost.remove(hostKey)
    }
    if (deferredCandidates.isNotEmpty() && pendingTransientAutoPopJobsByHost[hostKey]?.isActive != true) {
        pendingTransientAutoPopJobsByHost[hostKey] = scope.launch {
            delay(AutoPopFilterPolicy.AUTO_POP_TRANSIENT_DEBOUNCE_MS + 40L)
            pendingTransientAutoPopJobsByHost.remove(hostKey)
            if (!isFinishing && !isDestroyed && !pendingTransientNewWindowFirstSeenByHost[hostKey].isNullOrEmpty()) {
                if (currentHostKey() == hostKey) {
                    syncSourcesQuietly()
                } else {
                    syncBackgroundHostWindowsForAutoPop(hostKey)
                }
            }
        }
    }
    if (readyCandidates.isEmpty()) return

    val ordered = readyCandidates.sortedByDescending { it.id == res.foregroundWindowId }
    val batchCap = if (FullSpaceSessionController.isFullSpaceActive) 4 else 2
    if (hostKey == currentHostKey()) {
        val flyoutUri = StreamWindowRegistry.buildUri(hostKey, "shell", "flyout")
        if (StreamWindowRegistry.isOpen(this, flyoutUri)) {
            openOrSyncShellFlyoutWindow(false, 0, 0)
        }
    }
    for (w in ordered.take(batchCap)) {
        shellAutoOpenedTriedIds.add(w.id)
        if (shellAutoOpenJob?.isActive == true && shellAutoOpenHostKey == hostKey) {
            shellAutoOpenedWinId = w.id
        }
        val (winW, winH) = normalizeAppWindowSrcDims(w.width, w.height)
        openStreamWindow(
            ip = ip,
            type = "window",
            id = w.id,
            label = w.title,
            srcW = winW,
            srcH = winH,
            isResizable = w.resizable,
            targetHostOverride = hostOverride,
            targetTokenOverride = tokenOverride,
            sourcesOverride = res,
        )
        if (w.id == res.foregroundWindowId &&
            FullSpaceSessionController.isFullSpaceActive &&
            !FullSpaceSessionController.isHostHidden(hostKey)
        ) {
            FullSpaceSessionController.focusPanelFromRemoteOs(
                hostKey = hostKey,
                targetUriStr = StreamWindowRegistry.buildUri(hostKey, "window", w.id).toString(),
            )
        }
    }
    if (hostKey == currentHostKey()) {
        refreshToggleStates()
    }
}

internal fun LauncherActivity.closeAppWindowFromGrid(window: WindowItem) {
    val h = currentHost ?: return
    val ip = h.ip.ifEmpty { lastConnectedIp }
    val tok = currentToken().orEmpty()
    val hKey = currentHostKey()
    if (ip.isEmpty() || tok.isEmpty() || hKey.isEmpty()) return
    val uri = StreamWindowRegistry.buildUri(hKey, "window", window.id)
    if (StreamWindowRegistry.isOpen(this, uri)) {
        StreamWindowRegistry.close(this, uri)
    }
    scope.launch {
        withContext(Dispatchers.IO) {
            Desk2XRProtocol.closeAppWindows(ip, h.port, tok, listOf(window.id))
        }
        delay(180L)
        if (currentHostKey() == hKey) syncSourcesQuietly()
        delay(420L)
        if (currentHostKey() == hKey) syncSourcesQuietly()
    }
}

internal fun LauncherActivity.toggleAppSpatialAudioFromGrid(entry: AppWindowIconGridView.AppGroupEntry) {
    val hKey = currentHostKey()
    if (hKey.isEmpty()) return
    val appKey = SpatialAudioPrefs.canonicalAppKeyForEntry(this, hKey, entry)
    if (appKey.isEmpty()) return
    val next = !SpatialAudioPrefs.isAppSpatialAudioEnabled(this, hKey, appKey)
    FullSpaceSessionController.setAppSpatialAudioEnabled(hKey, appKey, next, this)
}

internal fun LauncherActivity.handleAppGridContextMenuAction(req: AppWindowIconGridView.ContextMenuRequest) {
    if (req.action == "toggle_spatial_audio") {
        toggleAppSpatialAudioFromGrid(req.entry)
        return
    }
    val h = currentHost ?: return
    val ip = h.ip.ifEmpty { lastConnectedIp }
    val tok = currentToken().orEmpty()
    val hKey = currentHostKey()
    if (ip.isEmpty() || tok.isEmpty() || hKey.isEmpty()) return
    val entry = req.entry
    val tb = entry.taskbarItem
    when (req.action) {
        "close_window" -> {
            val w = entry.windows.firstOrNull { it.id == req.windowId } ?: entry.primaryWindow
            if (w != null) closeAppWindowFromGrid(w)
        }
        "close_all" -> {
            val ids = entry.windows.map { it.id }
            for (wid in ids) {
                val uri = StreamWindowRegistry.buildUri(hKey, "window", wid)
                if (StreamWindowRegistry.isOpen(this, uri)) {
                    StreamWindowRegistry.close(this, uri)
                }
            }
            scope.launch {
                withContext(Dispatchers.IO) {
                    Desk2XRProtocol.closeAppWindows(ip, h.port, tok, ids)
                }
                delay(200L)
                if (currentHostKey() == hKey) syncSourcesQuietly()
                delay(450L)
                if (currentHostKey() == hKey) syncSourcesQuietly()
            }
        }
        "jumplist_item", "launch_app", "toggle_pin" -> {
            if (req.action == "jumplist_item" || req.action == "launch_app") {
                armShellAppAutoOpenWatch(
                    hostKey = hKey,
                    forceOpenEvenWithMonitor = true,
                    targetAppId = if (req.action == "launch_app") entry.appId else "",
                )
            }
            scope.launch {
                withContext(Dispatchers.IO) {
                    Desk2XRProtocol.invokeShellTaskbarMenuAction(
                        ip = ip,
                        port = h.port,
                        token = tok,
                        action = req.action,
                        appId = entry.appId,
                        windowId = req.windowId.ifEmpty { entry.primaryWindow?.id.orEmpty() },
                        appName = entry.displayLabel,
                        itemToken = req.itemToken,
                        cx = tb?.cx ?: 0,
                        cy = tb?.cy ?: 0,
                    )
                }
                delay(240L)
                if (currentHostKey() == hKey) syncSourcesQuietly()
                delay(650L)
                if (currentHostKey() == hKey) syncSourcesQuietly()
            }
        }
    }
}

internal fun LauncherActivity.refreshAppWindowsNow() {
    val h = currentHost ?: return
    val tok = currentToken() ?: return
    val targetIp = h.ip.ifEmpty { lastConnectedIp }
    if (targetIp.isEmpty()) return
    scope.launch {
        try {
            val fresh = withContext(Dispatchers.IO) {
                Desk2XRProtocol.fetchSources(targetIp, h.port, tok)
            }
            if (currentHost?.hostId == h.hostId || currentHost?.ip == targetIp) {
                lastSources = fresh
                lastMonitors = fresh.monitors
                renderSources(targetIp, fresh)
            }
        } catch (_: Exception) {
        }
    }
}

internal fun LauncherActivity.applyAppWorkspacePreset(
    host: DiscoveredHost,
    hostKey: String,
    ip: String,
    token: String,
    preset: HostAppConfigPreset,
    targetSpatialLayout: SpatialLayoutPreset? = null,
    enterFullSpaceGroupMove: Boolean = false,
) {
    if (isBusyTopology) return
    val s = AppI18n.s(this)
    isBusyTopology = true
    suppressAppsAutoPopDepth++
    scope.launch {
        try {
            var fresh = withContext(Dispatchers.IO) {
                Desk2XRProtocol.fetchSources(ip, host.port, token)
            }
            if (currentHostKey() != hostKey) return@launch

            val openBefore = StreamWindowRegistry.openWindowIdsForHost(hostKey).toSet()
            var matched = HostAppPresetStore.matchWindowsToPresetSlots(preset.apps, fresh, openBefore)
            val missingSpecs = preset.apps.filter { it.slotKey !in matched }

            val launchedAppIds = HashSet<String>()
            var anyLaunched = false
            val appTbItems = fresh.shellTaskbar?.items.orEmpty().filter { it.kind == "app" && it.pinned }
            val launchableTargets = ArrayList<ShellTaskbarItem>()
            for (spec in missingSpecs) {
                val appKey = spec.appId.lowercase(java.util.Locale.ROOT)
                if (spec.instanceIndex >= 1 || appKey in launchedAppIds) continue
                val tb = appTbItems.firstOrNull { it.appId.equals(spec.appId, ignoreCase = true) }
                    ?: appTbItems.firstOrNull { it.name.equals(spec.appName, ignoreCase = true) }
                    ?: continue
                launchedAppIds.add(appKey)
                launchableTargets.add(tb)
            }

            if (launchableTargets.isNotEmpty()) {
                statusText.text = AppI18n.fmt(s.appPresetsLaunchingStatusFmt, launchableTargets.size)
                for ((idx, tb) in launchableTargets.withIndex()) {
                    withContext(Dispatchers.IO) {
                        Desk2XRProtocol.triggerShellTaskbarAction(
                            ip = ip,
                            port = host.port,
                            token = token,
                            kind = "app",
                            appId = tb.appId,
                            cx = tb.cx,
                            cy = tb.cy,
                            button = "left",
                        )
                    }
                    anyLaunched = true
                    if (idx + 1 < launchableTargets.size) {
                        delay(160L)
                    }
                }
                val wantCount = matched.size + launchableTargets.size
                val pollDelays = longArrayOf(260L, 380L, 520L, 700L, 950L, 1250L, 1600L)
                for (waitMs in pollDelays) {
                    delay(waitMs)
                    if (currentHostKey() != hostKey) return@launch
                    val nextSrc = runCatching {
                        withContext(Dispatchers.IO) {
                            Desk2XRProtocol.fetchSources(ip, host.port, token)
                        }
                    }.getOrNull() ?: continue
                    fresh = nextSrc
                    matched = HostAppPresetStore.matchWindowsToPresetSlots(preset.apps, fresh, openBefore)
                    if (matched.size >= wantCount) break
                }
            }

            val resolvedEntries = ArrayList<Triple<SavedPinnedAppSpec, WindowItem, Pair<Int, Int>>>()
            var anyResized = false
            for (spec in preset.apps) {
                val win = matched[spec.slotKey] ?: continue
                val initDims = normalizeAppWindowSrcDims(win.width, win.height)
                var appliedW = initDims.first
                var appliedH = initDims.second
                if (spec.resizable && win.resizable &&
                    (kotlin.math.abs(win.width - spec.width) >= 16 || kotlin.math.abs(win.height - spec.height) >= 16)
                ) {
                    val rz = runCatching {
                        withContext(Dispatchers.IO) {
                            Desk2XRProtocol.resizeAppWindow(
                                ip = ip,
                                port = host.port,
                                token = token,
                                id = win.id,
                                width = spec.width,
                                height = spec.height,
                            )
                        }
                    }.getOrNull()
                    if (rz != null) {
                        val appliedDims = normalizeAppWindowSrcDims(rz.appliedWidth, rz.appliedHeight)
                        appliedW = appliedDims.first
                        appliedH = appliedDims.second
                        anyResized = anyResized || rz.changed
                    }
                }
                resolvedEntries.add(Triple(spec, win, appliedW to appliedH))
            }

            if (anyLaunched || anyResized) {
                runCatching {
                    withContext(Dispatchers.IO) {
                        Desk2XRProtocol.fetchSources(ip, host.port, token)
                    }
                }.getOrNull()?.let { fresh = it }
            }
            if (currentHostKey() != hostKey) return@launch
            lastSources = fresh
            lastMonitors = fresh.monitors
            seedKnownAppWindowsBaseline(hostKey, fresh.windows, fresh.foregroundWindowId)
            renderSources(ip, fresh)

            val wantWinIds = resolvedEntries.map { it.second.id }.toSet()
            for (oldWid in StreamWindowRegistry.openWindowIdsForHost(hostKey)) {
                if (oldWid !in wantWinIds) {
                    StreamWindowRegistry.close(
                        this@applyAppWorkspacePreset,
                        StreamWindowRegistry.buildUri(hostKey, "window", oldWid)
                    )
                }
            }

            if (resolvedEntries.isNotEmpty()) {
                if (FullSpaceSessionController.isFullSpaceActive) {
                    val fullSpecs = resolvedEntries.map { (spec, win, dims) ->
                        val uri = StreamWindowRegistry.buildUri(hostKey, "window", win.id)
                        FullSpaceStreamSpec(
                            uriStr = uri.toString(),
                            hostKey = hostKey,
                            ip = ip,
                            hostId = host.hostId,
                            hostName = host.name,
                            isUsbWired = host.isUsbWired || ip == "127.0.0.1",
                            port = host.port,
                            token = token,
                            type = "window",
                            id = win.id,
                            label = win.title.ifEmpty { spec.appName },
                            fps = selectedFps,
                            bitrate = selectedBitrateMbps * 1_000_000,
                            codec = selectedCodec,
                            srcWidth = dims.first,
                            srcHeight = dims.second,
                            isPrimary = false,
                            showPlacementOverlay = false,
                            overlayMonitorsJson = null,
                            isResizable = win.resizable,
                        )
                    }
                    val slotMap = resolvedEntries.associate { (spec, win, _) -> win.id to spec.slotKey }
                    FullSpaceSessionController.applyAppSpatialLayoutPresetAndStartGroupMove(
                        hostKey = hostKey,
                        presetId = preset.presetId,
                        layout = targetSpatialLayout,
                        specsToOpen = fullSpecs,
                        slotKeyByWindowId = slotMap,
                        hostTopology = fresh.monitors,
                    )
                } else {
                    // Respect Home Space OS ceiling (5 visible tasks total, reserving 1 slot for LauncherActivity).
                    for ((spec, win, dims) in resolvedEntries.take(4)) {
                        openStreamWindow(
                            ip = ip,
                            type = "window",
                            id = win.id,
                            label = win.title.ifEmpty { spec.appName },
                            srcW = dims.first,
                            srcH = dims.second,
                            isResizable = win.resizable,
                        )
                    }
                }
            }

            refreshToggleStates()
            updateBulkMonitorButton()
            val uiS = AppI18n.s(this@applyAppWorkspacePreset)
            val missingCount = (preset.apps.size - resolvedEntries.size).coerceAtLeast(0)
            val msg = if (missingCount > 0) {
                AppI18n.fmt(uiS.appPresetsAppliedToastFmt, resolvedEntries.size) + " / " +
                    AppI18n.fmt(uiS.appPresetsMissingPinToastFmt, missingCount)
            } else {
                AppI18n.fmt(uiS.appPresetsAppliedToastFmt, resolvedEntries.size)
            }
            Toast.makeText(this@applyAppWorkspacePreset, msg, Toast.LENGTH_SHORT).show()
        } catch (e: Exception) {
            if (currentHostKey() == hostKey) {
                statusText.text = formatModeSwitchError(e.message ?: "")
            }
        } finally {
            suppressAppsAutoPopDepth = (suppressAppsAutoPopDepth - 1).coerceAtLeast(0)
            isBusyTopology = false
        }
    }
}

