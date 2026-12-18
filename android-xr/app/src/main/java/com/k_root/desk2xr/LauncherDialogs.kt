package com.k_root.desk2xr

import android.content.SharedPreferences
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.text.InputFilter
import android.text.InputType
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

internal class HostPickerDialog(
    private val activity: AppCompatActivity,
    private val prefs: SharedPreferences,
    private val scope: CoroutineScope,
    private val getDiscoveredHosts: () -> List<DiscoveredHost>,
    private val setDiscoveredHosts: (List<DiscoveredHost>) -> Unit,
    private val markInitialSearchDone: () -> Unit,
    private val getCurrentHost: () -> DiscoveredHost?,
    private val getLastConnectedIp: () -> String,
    private val isCurrentHostConnected: () -> Boolean,
    private val onUpdateHostTabsUi: () -> Unit,
    private val onConnectToHost: (DiscoveredHost) -> Unit,
    private val onRetrySavedHost: (SavedHost) -> Unit,
    private val onLaunchQrScanner: () -> Unit,
    private val onPromptManualIp: () -> Unit,
) {
    private data class PickerEntry(
        val key: String,
        val name: String,
        val disc: DiscoveredHost,
        val paired: Boolean,
        val isCur: Boolean,
        val openCnt: Int,
    )

    private data class CandidateRowSpec(
        val recencyScore: Long,
        val title: String,
        val subtitle: String,
        val dotColorHex: String,
        val onForget: (() -> Unit)?,
        val onSelect: () -> Unit,
    )

    fun show() {
        HostStore.migrateLegacyPrefs(prefs)
        val s = AppI18n.s(activity)
        var dialogRef: AlertDialog? = null
        var scanJob: Job? = null

        val root = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor(MonochromeTokens.BG_PANE_OPAQUE))
            setPadding(activity.dpPx(18), activity.dpPx(14), activity.dpPx(18), activity.dpPx(10))
        }

        val scanStatusView = TextView(activity).apply {
            text = s.pcPickerScanningStatus
            textSize = 12.5f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            setPadding(0, 0, 0, activity.dpPx(10))
        }
        root.addView(scanStatusView)

        val listScroll = ScrollView(activity).apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                activity.dpPx(340)
            )
        }
        val listContainer = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
        }
        listScroll.addView(listContainer)
        root.addView(listScroll)

        lateinit var renderPickerLists: () -> Unit

        fun confirmForgetSavedHost(hostId: String, hostName: String, addresses: List<String>) {
            val uiS = AppI18n.s(activity)
            MaterialAlertDialogBuilder(activity)
                .setTitle(AppI18n.fmt(uiS.pcForgetConfirmTitleFmt, hostName))
                .setMessage(uiS.pcForgetConfirmMsg)
                .setPositiveButton(uiS.pcForgetBtn) { _, _ ->
                    HostStore.removeHost(prefs, hostId, addresses)
                    Toast.makeText(
                        activity,
                        AppI18n.fmt(uiS.pcRemovedToastFmt, hostName),
                        Toast.LENGTH_SHORT
                    ).show()
                    if (!activity.isFinishing && !activity.isDestroyed) {
                        onUpdateHostTabsUi()
                        if (dialogRef?.isShowing == true) {
                            renderPickerLists()
                        }
                    }
                }
                .setNegativeButton(uiS.cancelBtn, null)
                .show()
        }

        fun addSectionHeader(label: String) {
            listContainer.addView(TextView(activity).apply {
                text = label
                textSize = 11.5f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                setPadding(activity.dpPx(2), activity.dpPx(8), activity.dpPx(2), activity.dpPx(6))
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
            val row = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                background = GradientDrawable().apply {
                    setColor(
                        Color.parseColor(
                            if (isActiveHighlight) MonochromeTokens.SURFACE_CONTAINER_HIGH
                            else MonochromeTokens.SURFACE_CARD_OPAQUE
                        )
                    )
                    cornerRadius = activity.dpPx(12).toFloat()
                    setStroke(
                        activity.dpPx(1),
                        Color.parseColor(
                            if (isActiveHighlight) MonochromeTokens.ACCENT_LIGHT
                            else MonochromeTokens.BORDER_SUBTLE
                        )
                    )
                }
                setPadding(activity.dpPx(12), activity.dpPx(10), activity.dpPx(10), activity.dpPx(10))
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply { bottomMargin = activity.dpPx(6) }
                setOnClickListener {
                    dialogRef?.dismiss()
                    onSelect()
                }
            }

            val dot = View(activity).apply {
                background = GradientDrawable().apply {
                    shape = GradientDrawable.OVAL
                    setColor(Color.parseColor(dotColorHex))
                }
                layoutParams = LinearLayout.LayoutParams(activity.dpPx(9), activity.dpPx(9)).apply {
                    rightMargin = activity.dpPx(10)
                }
            }
            row.addView(dot)

            val textCol = LinearLayout(activity).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
            textCol.addView(TextView(activity).apply {
                text = title
                textSize = 14.5f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
            })
            textCol.addView(TextView(activity).apply {
                text = subtitle
                textSize = 12f
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                maxLines = 2
                ellipsize = TextUtils.TruncateAt.END
            })
            row.addView(textCol)

            if (onForget != null) {
                row.addView(activity.buildHorizontalSpacer(6))
                row.addView(
                    activity.buildPillButton(
                        "✕",
                        MonochromeTokens.BG_PANE_OPAQUE,
                        Color.parseColor(MonochromeTokens.TEXT_SECONDARY),
                        cornerDp = 8,
                        strokeHex = MonochromeTokens.BORDER_SUBTLE
                    ) {
                        onForget()
                    }.apply {
                        minWidth = activity.dpPx(34)
                        minimumWidth = activity.dpPx(34)
                        setPadding(activity.dpPx(8), activity.dpPx(4), activity.dpPx(8), activity.dpPx(4))
                    }
                )
            }
            listContainer.addView(row)
        }

        renderPickerLists = {
            val uiS = AppI18n.s(activity)
            listContainer.removeAllViews()

            val savedList = HostStore.loadAll(prefs)
            val recencyRank = HashMap<String, Long>(savedList.size)
            savedList.forEachIndexed { idx, sh ->
                val score = if (sh.lastConnectedAtMs > 0L) sh.lastConnectedAtMs else (1_000_000L - idx)
                recencyRank[sh.hostId] = score
            }

            val curHost = getCurrentHost()
            val lastIp = getLastConnectedIp()
            val curConnected = isCurrentHostConnected()
            val hostsNow = getDiscoveredHosts()

            val merged = LinkedHashMap<String, PickerEntry>()
            for (d in hostsNow) {
                val paired = !HostStore.findToken(prefs, d).isNullOrEmpty()
                val isCur = curHost?.hostId == d.hostId && (lastIp == d.ip || lastIp.isEmpty()) && curConnected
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
                            dotColorHex = HostColorStore.colorHexForHost(activity, d.hostId.ifEmpty { d.ip }),
                            onForget = { confirmForgetSavedHost(d.hostId, d.name, d.addresses) },
                            onSelect = { onConnectToHost(d) },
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
                            onSelect = { onRetrySavedHost(sh) },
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
                        onConnectToHost(d)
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
                        dotColorHex = HostColorStore.colorHexForHost(activity, d.hostId.ifEmpty { d.ip }),
                        onForget = null
                    ) {
                        onConnectToHost(d)
                    }
                }
            }

            if (activeEntries.isEmpty() && pairedCandidates.isEmpty() && unpairedEntries.isEmpty()) {
                listContainer.addView(TextView(activity).apply {
                    text = uiS.noHostFoundMsg
                    textSize = 13f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    setPadding(activity.dpPx(4), activity.dpPx(14), activity.dpPx(4), activity.dpPx(14))
                })
            }
        }

        fun runLiveScan() {
            val uiS = AppI18n.s(activity)
            scanStatusView.text = uiS.pcPickerScanningStatus
            scanJob?.cancel()
            scanJob = scope.launch {
                val saved = HostStore.loadAll(prefs)
                val found = HostDiscovery.discoverAll(
                    activity,
                    saved,
                    includeSubnetSweepFallback = true
                )
                if (!isActive || activity.isFinishing || activity.isDestroyed) return@launch
                setDiscoveredHosts(found)
                markInitialSearchDone()
                onUpdateHostTabsUi()
                if (dialogRef?.isShowing != true) return@launch
                scanStatusView.text = AppI18n.fmt(
                    AppI18n.s(activity).pcPickerOnlineOnlyFmt,
                    found.size
                )
                renderPickerLists()
            }
        }

        val actionStrip = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, activity.dpPx(10), 0, 0)
        }
        actionStrip.addView(
            activity.buildPillButton(
                s.qrScanPopupBtn,
                MonochromeTokens.ACCENT_LIGHT,
                Color.parseColor(MonochromeTokens.ON_ACCENT_DARK),
                cornerDp = 10
            ) {
                dialogRef?.dismiss()
                onLaunchQrScanner()
            }.apply {
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
        )
        actionStrip.addView(activity.buildHorizontalSpacer(6))
        actionStrip.addView(
            activity.buildPillButton(
                s.rescanBtn,
                MonochromeTokens.SURFACE_CONTAINER_HIGH,
                Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                cornerDp = 10,
                strokeHex = MonochromeTokens.BORDER_SUBTLE
            ) {
                runLiveScan()
            }
        )
        actionStrip.addView(activity.buildHorizontalSpacer(6))
        actionStrip.addView(
            activity.buildPillButton(
                s.manualIpBtn,
                MonochromeTokens.SURFACE_CONTAINER_HIGH,
                Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                cornerDp = 10,
                strokeHex = MonochromeTokens.BORDER_SUBTLE
            ) {
                dialogRef?.dismiss()
                onPromptManualIp()
            }
        )
        root.addView(actionStrip)

        renderPickerLists()

        val dlg = MaterialAlertDialogBuilder(activity)
            .setTitle(s.selectPcTitle)
            .setView(root)
            .setPositiveButton(s.closeBtn, null)
            .create()
        dialogRef = dlg
        dlg.setOnDismissListener { scanJob?.cancel() }
        dlg.show()

        if (getDiscoveredHosts().isNotEmpty()) {
            scanStatusView.text = AppI18n.fmt(s.pcPickerOnlineOnlyFmt, getDiscoveredHosts().size)
        }
        runLiveScan()
    }
}

internal class WirelessAdbPairingDialog(
    private val activity: AppCompatActivity,
    private val scope: CoroutineScope,
    private val onRegisterWatcherCleanup: (() -> Unit) -> Unit,
    private val onUnregisterWatcherCleanup: (() -> Unit) -> Unit,
    private val onPairedAndActivated: () -> Unit,
) {
    fun show(hostIp: String, hostPort: Int, token: String) {
        val s = AppI18n.s(activity)
        val container = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(activity.dpPx(20), activity.dpPx(10), activity.dpPx(20), activity.dpPx(4))
        }

        val stepsTv = TextView(activity).apply {
            text = s.wirelessAdbPairSteps
            textSize = 13f
            setTextColor(Color.parseColor("#CBD5E1"))
            setLineSpacing(activity.dpPx(4).toFloat(), 1.0f)
        }
        container.addView(stepsTv)

        val openDevBtn = activity.buildPillButton(
            s.wirelessAdbOpenDevBtn,
            MonochromeTokens.SURFACE_CONTAINER_HIGH,
            Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
            cornerDp = 10,
            strokeHex = MonochromeTokens.BORDER_SUBTLE
        ) {
            XrDeveloperModeHelper.openDeveloperOptionsSettings(activity)
        }.apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = activity.dpPx(10)
            }
        }
        container.addView(openDevBtn)

        val portStatusTv = TextView(activity).apply {
            text = s.wirelessAdbPortWait
            textSize = 12f
            setTextColor(Color.parseColor("#94A3B8"))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = activity.dpPx(12)
            }
        }
        container.addView(portStatusTv)

        val inputsRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = activity.dpPx(8)
            }
        }
        val portInput = EditText(activity).apply {
            hint = s.wirelessAdbPortHint
            inputType = InputType.TYPE_CLASS_NUMBER
            filters = arrayOf(InputFilter.LengthFilter(5))
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val codeInput = EditText(activity).apply {
            hint = s.wirelessAdbCodeHint
            inputType = InputType.TYPE_CLASS_NUMBER
            filters = arrayOf(InputFilter.LengthFilter(6))
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.3f).apply {
                leftMargin = activity.dpPx(10)
            }
        }
        inputsRow.addView(portInput)
        inputsRow.addView(codeInput)
        container.addView(inputsRow)

        val errTv = TextView(activity).apply {
            textSize = 12.5f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_DESTRUCTIVE))
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = activity.dpPx(8)
            }
        }
        container.addView(errTv)

        val dlg = MaterialAlertDialogBuilder(activity)
            .setTitle(s.wirelessAdbPairTitle)
            .setView(container)
            .setPositiveButton(s.wirelessAdbPairBtn, null)
            .setNegativeButton(s.cancelBtn, null)
            .create()

        var pairJob: Job? = null
        val cleanupWatcher = XrDeveloperModeHelper.watchLocalPairingPort(activity) { detectedPort ->
            if (!dlg.isShowing || activity.isFinishing || activity.isDestroyed) return@watchLocalPairingPort
            portStatusTv.text = AppI18n.fmt(s.wirelessAdbPortFoundFmt, detectedPort)
            portStatusTv.setTextColor(Color.parseColor("#A7F3D0"))
            portInput.setText(detectedPort.toString())
        }
        onRegisterWatcherCleanup(cleanupWatcher)
        dlg.setOnDismissListener {
            pairJob?.cancel()
            cleanupWatcher.invoke()
            onUnregisterWatcherCleanup(cleanupWatcher)
        }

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
                pairJob?.cancel()
                pairJob = scope.launch {
                    val res = withContext(Dispatchers.IO) {
                        val connectPort = XrDeveloperModeHelper.discoverLocalAdbPort(
                            activity,
                            "_adb-tls-connect._tcp.",
                            500L
                        )
                        try {
                            Desk2XRProtocol.pairHostWirelessAdb(hostIp, hostPort, token, pVal, codeStr, connectPort)
                        } catch (e: Exception) {
                            AdbPairResult(ok = false, connected = false, error = e.message ?: "error")
                        }
                    }
                    if (!isActive || !dlg.isShowing || activity.isFinishing || activity.isDestroyed) return@launch
                    if (res.ok) {
                        Toast.makeText(activity, s.wirelessAdbPairSuccessToast, Toast.LENGTH_SHORT).show()
                        dlg.dismiss()
                        onPairedAndActivated()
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
}

internal class ArLayoutPresetsDialog(
    private val activity: AppCompatActivity,
    private val scope: CoroutineScope,
    private val getLastDisplayState: () -> DisplayState?,
    private val getLastMonitors: () -> List<MonitorItem>,
    private val isBusyTopology: () -> Boolean,
    private val setBusyTopology: (Boolean) -> Unit,
    private val addRestoringHostKey: (String) -> Unit,
    private val removeRestoringHostKey: (String) -> Unit,
    private val setStatusText: (String) -> Unit,
    private val onShowVddRequiredToast: () -> Unit,
    private val onApplyTopologyRefreshResult: (String, DisplayState, SourcesResult) -> Unit,
    private val onOpenMonitorBatch: (String, String, List<MonitorItem>, List<MonitorItem>) -> Unit,
    private val onRefreshToggleStates: () -> Unit,
    private val formatModeSwitchError: (String) -> String,
) {
    fun show(host: DiscoveredHost, hostKey: String, ip: String, token: String) {
        val s = AppI18n.s(activity)
        val stCur = getLastDisplayState()
        var dialogRef: AlertDialog? = null
        var armedDeletePresetId: String? = null
        val deleteOverlaysById = HashMap<String, View>()

        fun spPx(v: Float): Float = TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_SP, v, activity.resources.displayMetrics
        )

        fun setArmedDeleteId(nextId: String?) {
            armedDeletePresetId = nextId
            for ((pid, ov) in deleteOverlaysById) {
                ov.visibility = if (pid == nextId) View.VISIBLE else View.GONE
            }
        }

        val root = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor(MonochromeTokens.BG_PANE_OPAQUE))
            setPadding(activity.dpPx(18), activity.dpPx(10), activity.dpPx(18), activity.dpPx(10))
        }

        root.addView(TextView(activity).apply {
            text = s.presetsDialogHint
            textSize = 12f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            setPadding(0, 0, 0, activity.dpPx(10))
        })

        val listScroll = ScrollView(activity).apply {
            isVerticalScrollBarEnabled = true
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                activity.dpPx(340)
            )
        }
        val listCol = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
        }
        listScroll.addView(listCol)

        fun applyArLayoutPreset(preset: ArLayoutPreset) {
            val stNow = getLastDisplayState() ?: return
            if (isBusyTopology()) return
            if (!stNow.vddAvailable) {
                onShowVddRequiredToast()
                return
            }
            setBusyTopology(true)
            addRestoringHostKey(hostKey)
            setStatusText(AppI18n.fmt(AppI18n.s(activity).restoringSavedProfileFmt, host.name))
            scope.launch {
                try {
                    val monsNow = getLastMonitors()
                    val (rRes, rSt) = withContext(Dispatchers.IO) {
                        HostDisplayProfileStore.applyProfileToHost(
                            activity, ip, host.port, token,
                            preset.toHostProfile(hostKey), stNow, monsNow
                        )
                    }
                    if (rSt.arOnlyMode) {
                        for (m in monsNow.filter { !it.isVirtual }) {
                            StreamWindowRegistry.close(activity, StreamWindowRegistry.buildUri(hostKey, "monitor", m.id))
                        }
                    }
                    HostDisplayProfileStore.saveFromLiveState(activity, hostKey, rSt.arOnlyMode, rRes.monitors)
                    if (!activity.isFinishing && !activity.isDestroyed) {
                        onApplyTopologyRefreshResult(ip, rSt, rRes)
                        if (rSt.arOnlyMode) {
                            onOpenMonitorBatch(ip, hostKey, rRes.monitors.filter { it.isVirtual }, rRes.monitors)
                            onRefreshToggleStates()
                        }
                        Toast.makeText(
                            activity,
                            AppI18n.s(activity).presetsAppliedCardToast,
                            Toast.LENGTH_SHORT
                        ).show()
                    }
                } catch (e: Exception) {
                    if (!activity.isFinishing && !activity.isDestroyed) {
                        setStatusText(formatModeSwitchError(e.message ?: ""))
                    }
                } finally {
                    setBusyTopology(false)
                    removeRestoringHostKey(hostKey)
                }
            }
        }

        val accentColor = HostColorStore.colorIntForHost(activity, hostKey)
        val dashEffect = android.graphics.DashPathEffect(
            floatArrayOf(activity.dpPx(7).toFloat(), activity.dpPx(4).toFloat()),
            0f
        )

        lateinit var renderPresets: () -> Unit

        fun createPresetTopologyCard(preset: ArLayoutPreset): View {
            val uiS = AppI18n.s(activity)
            val isActiveMatch = HostDisplayProfileStore.matchesLiveArState(
                preset,
                getLastDisplayState(),
                getLastMonitors()
            )
            val cardCornerPx = activity.dpPx(14).toFloat()

            val cardWrapper = FrameLayout(activity).apply {
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    activity.dpPx(152)
                ).apply { bottomMargin = activity.dpPx(10) }
            }

            val canvasView = object : View(activity) {
                private val cardBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor(if (isActiveMatch) "#1B2029" else "#14161C")
                    style = Paint.Style.FILL
                }
                private val cardBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = if (isActiveMatch) accentColor else Color.parseColor("#2E323C")
                    style = Paint.Style.STROKE
                    strokeWidth = activity.dpPx(if (isActiveMatch) 2 else 1).toFloat()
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
                    strokeWidth = activity.dpPx(2).toFloat()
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

                    val padH = activity.dpPx(16).toFloat()
                    val padV = activity.dpPx(12).toFloat()
                    val availW = (w - padH * 2f).coerceAtLeast(24f)
                    val availH = (hPx - padV * 2f).coerceAtLeast(24f)
                    val scale = minOf(availW / totalW, availH / totalH)
                    val drawW = totalW * scale
                    val drawH = totalH * scale
                    val offX = (w - drawW) * 0.5f - minX * scale
                    val offY = (hPx - drawH) * 0.5f - minY * scale
                    val gapPx = if (vms.size > 1) activity.dpPx(2).toFloat() else 0f
                    val boxRad = activity.dpPx(8).toFloat()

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
                        val showExtra = hasExtraDetail && boxH >= activity.dpPx(52).toFloat() && boxW >= activity.dpPx(64).toFloat()

                        var ts = spPx(if (vms.size <= 2) 18f else 15.5f)
                        val maxTextW = (boxW - activity.dpPx(10).toFloat()).coerceAtLeast(16f)
                        val maxTextH = if (showExtra) (boxH * 0.48f) else (boxH - activity.dpPx(8).toFloat())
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
                            val resCenterY = boxRect.centerY() - activity.dpPx(7).toFloat()
                            val resBase = resCenterY - (fmFinal.ascent + fmFinal.descent) * 0.5f
                            canvas.drawText(resLabel, boxRect.centerX(), resBase, resPaint)

                            val sfm = subPaint.fontMetrics
                            val subCenterY = boxRect.centerY() + activity.dpPx(10).toFloat()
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

            val deleteOverlay = FrameLayout(activity).apply {
                visibility = if (armedDeletePresetId == preset.presetId) View.VISIBLE else View.GONE
                isClickable = true
                isFocusable = true
                background = GradientDrawable().apply {
                    setColor(Color.parseColor("#D90D0F14"))
                    cornerRadius = cardCornerPx
                    setStroke(activity.dpPx(1), Color.parseColor("#EF4444"))
                }
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT
                )
                setOnClickListener {
                    setArmedDeleteId(null)
                }
            }
            val deleteCenterBtn = activity.buildPillButton(
                uiS.presetsDeleteCenterBtn,
                "#DC2626",
                Color.WHITE,
                cornerDp = 10
            ) {
                HostDisplayProfileStore.deleteGlobalArPreset(activity, preset.presetId)
                armedDeletePresetId = null
                Toast.makeText(activity, uiS.presetsDeletedCardToast, Toast.LENGTH_SHORT).show()
                renderPresets()
            }.apply {
                textSize = 14f
                setTypeface(null, Typeface.BOLD)
                setPadding(activity.dpPx(26), activity.dpPx(10), activity.dpPx(26), activity.dpPx(10))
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
            val uiS = AppI18n.s(activity)
            listCol.removeAllViews()
            deleteOverlaysById.clear()
            val items = HostDisplayProfileStore.listGlobalArPresets(activity)
            if (items.isEmpty()) {
                listCol.addView(TextView(activity).apply {
                    text = uiS.presetsEmptyArMsg
                    textSize = 13f
                    setLineSpacing(activity.dpPx(4).toFloat(), 1.0f)
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    setPadding(activity.dpPx(4), activity.dpPx(20), activity.dpPx(4), activity.dpPx(20))
                })
            } else {
                for (item in items) {
                    listCol.addView(createPresetTopologyCard(item))
                }
            }
        }

        val canSaveAr = (stCur?.arOnlyMode == true && getLastMonitors().any { it.isVirtual })
        val saveBtnLabel = if (canSaveAr) s.presetsSaveCurrentArBtn else s.presetsSaveNeedArBtn
        val saveBtnBg = if (canSaveAr) MonochromeTokens.SURFACE_CONTAINER_HIGH else "#16171A"
        val saveBtnFg = Color.parseColor(if (canSaveAr) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_DISABLED)
        val saveBtnStroke = if (canSaveAr) MonochromeTokens.ACCENT_LIGHT else MonochromeTokens.BORDER_SUBTLE
        val saveCurrentBtn = activity.buildPillButton(
            saveBtnLabel,
            saveBtnBg,
            saveBtnFg,
            cornerDp = 10,
            strokeHex = saveBtnStroke
        ) {
            val uiS = AppI18n.s(activity)
            val monsNow = getLastMonitors()
            val nowCanSave = (getLastDisplayState()?.arOnlyMode == true && monsNow.any { it.isVirtual })
            if (!nowCanSave) {
                Toast.makeText(activity, uiS.presetsSaveNeedArToast, Toast.LENGTH_LONG).show()
                return@buildPillButton
            }
            val saved = HostDisplayProfileStore.saveGlobalArPreset(activity, hostKey, monsNow)
            if (saved != null) {
                armedDeletePresetId = null
                Toast.makeText(activity, uiS.presetsSavedCardToast, Toast.LENGTH_SHORT).show()
                renderPresets()
                listScroll.post { listScroll.fullScroll(View.FOCUS_UP) }
            }
        }.apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = activity.dpPx(10) }
        }

        root.addView(saveCurrentBtn)
        root.addView(listScroll)
        renderPresets()

        val dlg = MaterialAlertDialogBuilder(activity)
            .setTitle(s.presetsDialogTitle)
            .setView(root)
            .setPositiveButton(s.closeBtn, null)
            .create()
        dialogRef = dlg
        dlg.show()
    }
}
