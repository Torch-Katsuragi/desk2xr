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
import android.widget.HorizontalScrollView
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
    private val onBuildFullSpaceSpecs: (String, DiscoveredHost, String, String, List<MonitorItem>, List<MonitorItem>) -> List<FullSpaceStreamSpec>,
    private val onRefreshToggleStates: () -> Unit,
    private val formatModeSwitchError: (String) -> String,
) {
    fun show(host: DiscoveredHost, hostKey: String, ip: String, token: String) {
        val s = AppI18n.s(activity)
        val inFullSpace = FullSpaceSessionController.isFullSpaceActive
        var dialogRef: AlertDialog? = null
        var selectedConfig: HostMonitorConfigPreset? = null
        var armedDeleteId: String? = null
        val deleteOverlaysById = HashMap<String, View>()
        val accentColor = HostColorStore.colorIntForHost(activity, hostKey)
        val dashEffect = android.graphics.DashPathEffect(
            floatArrayOf(activity.dpPx(7).toFloat(), activity.dpPx(4).toFloat()),
            0f
        )

        fun spPx(v: Float): Float = TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_SP, v, activity.resources.displayMetrics
        )

        fun setArmedDeleteId(nextId: String?) {
            armedDeleteId = nextId
            for ((id, ov) in deleteOverlaysById) {
                ov.visibility = if (id == nextId) View.VISIBLE else View.GONE
            }
        }

        val root = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor(MonochromeTokens.BG_PANE_OPAQUE))
            setPadding(activity.dpPx(18), activity.dpPx(10), activity.dpPx(18), activity.dpPx(10))
        }

        val headerHint = TextView(activity).apply {
            textSize = 12f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            setPadding(0, 0, 0, activity.dpPx(10))
        }

        val actionBar = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = activity.dpPx(10) }
        }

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

        root.addView(headerHint)
        root.addView(actionBar)
        root.addView(listScroll)

        fun applyConfigToHostAndThen(
            preset: HostMonitorConfigPreset,
            targetSpatialLayout: SpatialLayoutPreset? = null,
            enterFullSpaceGroupMove: Boolean = false,
        ) {
            val stNow = getLastDisplayState()
            val monsNow = getLastMonitors()
            if (isBusyTopology()) return
            val needHostSwitch = stNow != null && stNow.vddAvailable &&
                (stNow.arOnlyMode != preset.arOnlyMode ||
                    preset.virtualMonitors.isNotEmpty() ||
                    monsNow.any { it.isVirtual })
            if (preset.arOnlyMode && stNow != null && !stNow.vddAvailable) {
                onShowVddRequiredToast()
                return
            }
            if (!needHostSwitch) {
                val wantIds = preset.openMonitorIds.toSet()
                val targets = if (wantIds.isNotEmpty()) {
                    monsNow.filter { it.id in wantIds }.ifEmpty { monsNow }
                } else {
                    monsNow
                }
                if (enterFullSpaceGroupMove && FullSpaceSessionController.isFullSpaceActive) {
                    val specs = onBuildFullSpaceSpecs(ip, host, hostKey, token, targets, monsNow)
                    FullSpaceSessionController.applySpatialLayoutPresetAndStartGroupMove(
                        hostKey = hostKey,
                        configId = preset.configId,
                        layout = targetSpatialLayout,
                        specsToOpen = specs,
                        hostTopology = monsNow,
                    )
                } else {
                    onOpenMonitorBatch(ip, hostKey, targets, monsNow)
                    onRefreshToggleStates()
                    Toast.makeText(activity, AppI18n.s(activity).presetsAppliedConfigToast, Toast.LENGTH_SHORT).show()
                }
                return
            }

            setBusyTopology(true)
            addRestoringHostKey(hostKey)
            setStatusText(AppI18n.fmt(AppI18n.s(activity).restoringSavedProfileFmt, host.name))
            scope.launch {
                try {
                    val (rRes, rSt) = withContext(Dispatchers.IO) {
                        HostDisplayProfileStore.applyProfileToHost(
                            activity, ip, host.port, token,
                            preset.toHostProfile(), stNow, monsNow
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
                        val wantIds = preset.openMonitorIds.toSet()
                        val targets = if (rSt.arOnlyMode) {
                            rRes.monitors.filter { it.isVirtual }
                        } else if (wantIds.isNotEmpty()) {
                            rRes.monitors.filter { it.id in wantIds }.ifEmpty { rRes.monitors }
                        } else {
                            rRes.monitors
                        }
                        if (enterFullSpaceGroupMove && FullSpaceSessionController.isFullSpaceActive) {
                            val specs = onBuildFullSpaceSpecs(ip, host, hostKey, token, targets, rRes.monitors)
                            FullSpaceSessionController.applySpatialLayoutPresetAndStartGroupMove(
                                hostKey = hostKey,
                                configId = preset.configId,
                                layout = targetSpatialLayout,
                                specsToOpen = specs,
                                hostTopology = rRes.monitors,
                            )
                        } else {
                            onOpenMonitorBatch(ip, hostKey, targets, rRes.monitors)
                            onRefreshToggleStates()
                            Toast.makeText(
                                activity,
                                AppI18n.s(activity).presetsAppliedConfigToast,
                                Toast.LENGTH_SHORT
                            ).show()
                        }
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

        lateinit var renderCurrentLevel: () -> Unit

        fun buildDeleteOverlay(id: String, onDeleteConfirmed: () -> Unit): View {
            val uiS = AppI18n.s(activity)
            return FrameLayout(activity).apply {
                visibility = if (armedDeleteId == id) View.VISIBLE else View.GONE
                isClickable = true
                isFocusable = true
                background = GradientDrawable().apply {
                    setColor(Color.parseColor("#D90D0F14"))
                    cornerRadius = activity.dpPx(14).toFloat()
                    setStroke(activity.dpPx(1), Color.parseColor("#EF4444"))
                }
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT
                )
                setOnClickListener { setArmedDeleteId(null) }
                addView(
                    activity.buildPillButton(uiS.presetsDeleteCenterBtn, "#DC2626", Color.WHITE, cornerDp = 10) {
                        onDeleteConfirmed()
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
                )
            }
        }

        fun createConfigCard(preset: HostMonitorConfigPreset): View {
            val uiS = AppI18n.s(activity)
            val isActiveMatch = HostDisplayProfileStore.matchesLiveConfig(preset, getLastDisplayState(), getLastMonitors())
            val cardCornerPx = activity.dpPx(14).toFloat()
            val boxes = if (preset.allMonitors.isNotEmpty()) {
                preset.allMonitors
            } else {
                val pm = preset.layoutPositions.associate { it.id to (it.x to it.y) }
                preset.virtualMonitors.mapIndexed { idx, vm ->
                    val (px, py) = pm[vm.id] ?: (0 to 0)
                    MonitorBoxSnapshot(vm.id, vm.id, px, py, vm.width, vm.height, vm.hz, vm.dpiPercent, idx == 0, true)
                }
            }
            val spatialCount = preset.spatialLayouts.size

            val cardWrapper = FrameLayout(activity).apply {
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    activity.dpPx(142)
                ).apply { bottomMargin = activity.dpPx(10) }
            }

            val canvasView = object : View(activity) {
                private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor(if (preset.isAutosave) "#171D26" else if (isActiveMatch) "#1B2029" else "#14161C")
                    style = Paint.Style.FILL
                }
                private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = when {
                        preset.isAutosave -> accentColor
                        isActiveMatch -> accentColor
                        else -> Color.parseColor("#2E323C")
                    }
                    style = Paint.Style.STROKE
                    strokeWidth = activity.dpPx(if (preset.isAutosave || isActiveMatch) 2 else 1).toFloat()
                }
                private val monFill = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#20242E")
                    style = Paint.Style.FILL
                }
                private val physStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = accentColor
                    style = Paint.Style.STROKE
                    strokeWidth = activity.dpPx(2).toFloat()
                }
                private val virtStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.argb(215, Color.red(accentColor), Color.green(accentColor), Color.blue(accentColor))
                    style = Paint.Style.STROKE
                    strokeWidth = activity.dpPx(2).toFloat()
                    pathEffect = dashEffect
                }
                private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#F8FAFC")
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
                    val inset = borderPaint.strokeWidth * 0.5f
                    cardRect.set(inset, inset, w - inset, hPx - inset)
                    canvas.drawRoundRect(cardRect, cardCornerPx, cardCornerPx, bgPaint)
                    canvas.drawRoundRect(cardRect, cardCornerPx, cardCornerPx, borderPaint)

                    if (boxes.isEmpty()) return
                    var minX = Int.MAX_VALUE; var minY = Int.MAX_VALUE
                    var maxX = Int.MIN_VALUE; var maxY = Int.MIN_VALUE
                    for (b in boxes) {
                        minX = minOf(minX, b.x); minY = minOf(minY, b.y)
                        maxX = maxOf(maxX, b.x + b.width); maxY = maxOf(maxY, b.y + b.height)
                    }
                    val totalW = (maxX - minX).coerceAtLeast(1).toFloat()
                    val totalH = (maxY - minY).coerceAtLeast(1).toFloat()
                    val padH = activity.dpPx(16).toFloat()
                    val padTop = activity.dpPx(34).toFloat()
                    val padBot = activity.dpPx(12).toFloat()
                    val availW = (w - padH * 2f).coerceAtLeast(24f)
                    val availH = (hPx - padTop - padBot).coerceAtLeast(24f)
                    val scale = minOf(availW / totalW, availH / totalH)
                    val drawW = totalW * scale
                    val drawH = totalH * scale
                    val offX = (w - drawW) * 0.5f - minX * scale
                    val offY = padTop + (availH - drawH) * 0.5f - minY * scale
                    val gapPx = if (boxes.size > 1) activity.dpPx(2).toFloat() else 0f
                    val boxRad = activity.dpPx(7).toFloat()
                    for (b in boxes) {
                        val l = offX + b.x * scale + gapPx
                        val t = offY + b.y * scale + gapPx
                        val r = offX + (b.x + b.width) * scale - gapPx
                        val bt = offY + (b.y + b.height) * scale - gapPx
                        if (r - l < 10f || bt - t < 10f) continue
                        boxRect.set(l, t, r, bt)
                        canvas.drawRoundRect(boxRect, boxRad, boxRad, monFill)
                        canvas.drawRoundRect(boxRect, boxRad, boxRad, if (b.isVirtual) virtStroke else physStroke)
                        val lbl = "${b.width}×${b.height}"
                        var ts = spPx(if (boxes.size <= 2) 14f else 11.5f)
                        labelPaint.textSize = ts
                        val maxTW = (boxRect.width() - activity.dpPx(8)).coerceAtLeast(12f)
                        val mw = labelPaint.measureText(lbl)
                        if (mw > maxTW && mw > 0f) {
                            ts = (ts * maxTW / mw).coerceAtLeast(spPx(8f))
                            labelPaint.textSize = ts
                        }
                        val fm = labelPaint.fontMetrics
                        val base = boxRect.centerY() - (fm.ascent + fm.descent) * 0.5f
                        canvas.drawText(lbl, boxRect.centerX(), base, labelPaint)
                    }
                }
            }.apply {
                isClickable = true
                isFocusable = true
                isLongClickable = !preset.isAutosave
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT
                )
                if (!preset.isAutosave) {
                    setOnLongClickListener {
                        setArmedDeleteId(preset.configId)
                        true
                    }
                }
                setOnClickListener {
                    if (armedDeleteId != null) {
                        setArmedDeleteId(null)
                    } else if (inFullSpace) {
                        selectedConfig = preset
                        renderCurrentLevel()
                    } else {
                        dialogRef?.dismiss()
                        applyConfigToHostAndThen(preset, enterFullSpaceGroupMove = false)
                    }
                }
            }
            cardWrapper.addView(canvasView)

            val topRow = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                isClickable = false
                setPadding(activity.dpPx(12), activity.dpPx(8), activity.dpPx(12), 0)
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.WRAP_CONTENT,
                    Gravity.TOP
                )
            }
            if (preset.isAutosave) {
                topRow.addView(TextView(activity).apply {
                    text = uiS.presetsAutosaveBadge
                    textSize = 10f
                    setTypeface(null, Typeface.BOLD)
                    setTextColor(Color.parseColor("#0B0D12"))
                    setPadding(activity.dpPx(7), activity.dpPx(2), activity.dpPx(7), activity.dpPx(2))
                    background = GradientDrawable().apply {
                        setColor(accentColor)
                        cornerRadius = activity.dpPx(6).toFloat()
                    }
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    ).apply { rightMargin = activity.dpPx(8) }
                })
            }
            topRow.addView(TextView(activity).apply {
                text = if (preset.isAutosave) uiS.presetsAutosaveConfigLabel else preset.name
                textSize = 13f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#F8FAFC"))
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            })
            if (inFullSpace) {
                topRow.addView(TextView(activity).apply {
                    text = AppI18n.fmt(uiS.presetsSpatialCountFmt, spatialCount) + "  ›"
                    textSize = 11.5f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                })
            }
            cardWrapper.addView(topRow)

            if (!preset.isAutosave) {
                val delOv = buildDeleteOverlay(preset.configId) {
                    HostDisplayProfileStore.deleteManualConfigPreset(activity, hostKey, preset.configId)
                    armedDeleteId = null
                    Toast.makeText(activity, uiS.presetsDeletedCardToast, Toast.LENGTH_SHORT).show()
                    renderCurrentLevel()
                }
                deleteOverlaysById[preset.configId] = delOv
                cardWrapper.addView(delOv)
            }
            return cardWrapper
        }

        fun createSpatialLayoutCard(parentConfig: HostMonitorConfigPreset, layout: SpatialLayoutPreset): View {
            val uiS = AppI18n.s(activity)
            val cardCornerPx = activity.dpPx(14).toFloat()
            val cardWrapper = FrameLayout(activity).apply {
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    activity.dpPx(132)
                ).apply { bottomMargin = activity.dpPx(10) }
            }
            val canvasView = object : View(activity) {
                private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor(if (layout.isAutosave) "#171D26" else "#14161C")
                    style = Paint.Style.FILL
                }
                private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = if (layout.isAutosave) accentColor else Color.parseColor("#2E323C")
                    style = Paint.Style.STROKE
                    strokeWidth = activity.dpPx(if (layout.isAutosave) 2 else 1).toFloat()
                }
                private val monFill = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.argb(120, Color.red(accentColor), Color.green(accentColor), Color.blue(accentColor))
                    style = Paint.Style.FILL
                }
                private val monStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = accentColor
                    style = Paint.Style.STROKE
                    strokeWidth = activity.dpPx(2).toFloat()
                }
                private val subPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#94A3B8")
                    textAlign = Paint.Align.CENTER
                    textSize = spPx(11.5f)
                }
                private val idPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#F8FAFC")
                    typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
                    textAlign = Paint.Align.CENTER
                    textSize = spPx(10f)
                }
                private val cardRect = RectF()
                private val boxRect = RectF()

                override fun onDraw(canvas: Canvas) {
                    super.onDraw(canvas)
                    val w = width.toFloat(); val hPx = height.toFloat()
                    if (w <= 0f || hPx <= 0f) return
                    val inset = borderPaint.strokeWidth * 0.5f
                    cardRect.set(inset, inset, w - inset, hPx - inset)
                    canvas.drawRoundRect(cardRect, cardCornerPx, cardCornerPx, bgPaint)
                    canvas.drawRoundRect(cardRect, cardCornerPx, cardCornerPx, borderPaint)

                    val ps = layout.panels
                    if (ps.isEmpty()) {
                        canvas.drawText(uiS.presetsAutosaveSpatialDefaultSub, w * 0.5f, hPx * 0.62f, subPaint)
                        return
                    }
                    val isViewerRelPreview = layout.viewerRelative || FullSpaceGeometry.isLikelyMisflaggedViewerRelativeV1(layout)
                    val centerMargin = if (layout.poseVersion >= HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2) 0.35f else 0.18f
                    var minX = if (isViewerRelPreview) -centerMargin else Float.MAX_VALUE
                    var minY = Float.MAX_VALUE
                    var maxX = if (isViewerRelPreview) centerMargin else -Float.MAX_VALUE
                    var maxY = -Float.MAX_VALUE
                    for (p in ps) {
                        val hw = p.widthMeters * 0.5f * p.scaleRatio
                        val hh = p.heightMeters * 0.5f * p.scaleRatio
                        minX = minOf(minX, p.relX - hw); maxX = maxOf(maxX, p.relX + hw)
                        minY = minOf(minY, p.relY - hh); maxY = maxOf(maxY, p.relY + hh)
                    }
                    val totalW = (maxX - minX).coerceAtLeast(0.2f)
                    val totalH = (maxY - minY).coerceAtLeast(0.2f)
                    val padH = activity.dpPx(18).toFloat()
                    val padTop = activity.dpPx(34).toFloat()
                    val padBot = activity.dpPx(12).toFloat()
                    val availW = (w - padH * 2f).coerceAtLeast(24f)
                    val availH = (hPx - padTop - padBot).coerceAtLeast(24f)
                    val scale = minOf(availW / totalW, availH / totalH)
                    val drawW = totalW * scale
                    val drawH = totalH * scale
                    val offX = (w - drawW) * 0.5f - minX * scale
                    val offY = padTop + (availH - drawH) * 0.5f + maxY * scale
                    if (isViewerRelPreview) {
                        val gx = offX
                        val gazePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                            color = Color.argb(110, 148, 163, 184)
                            style = Paint.Style.STROKE
                            strokeWidth = activity.dpPx(1).toFloat().coerceAtLeast(1f)
                        }
                        canvas.drawLine(gx, padTop, gx, hPx - padBot, gazePaint)
                        canvas.drawCircle(gx, hPx - padBot + activity.dpPx(4).toFloat(), activity.dpPx(2).toFloat().coerceAtLeast(2f), gazePaint)
                    }
                    val rad = activity.dpPx(6).toFloat()
                    for (p in ps) {
                        val hw = p.widthMeters * 0.5f * p.scaleRatio
                        val hh = p.heightMeters * 0.5f * p.scaleRatio
                        val l = offX + (p.relX - hw) * scale + 2f
                        val r = offX + (p.relX + hw) * scale - 2f
                        val t = offY - (p.relY + hh) * scale + 2f
                        val bt = offY - (p.relY - hh) * scale - 2f
                        if (r - l < 8f || bt - t < 8f) continue
                        boxRect.set(l, t, r, bt)
                        canvas.drawRoundRect(boxRect, rad, rad, monFill)
                        canvas.drawRoundRect(boxRect, rad, rad, monStroke)
                        val shortId = p.monitorId.replace("PHYSICAL", "P").replace("VIRTUAL", "V")
                        val fm = idPaint.fontMetrics
                        canvas.drawText(shortId, boxRect.centerX(), boxRect.centerY() - (fm.ascent + fm.descent) * 0.5f, idPaint)
                    }
                }
            }.apply {
                isClickable = true
                isFocusable = true
                isLongClickable = !layout.isAutosave
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT
                )
                if (!layout.isAutosave) {
                    setOnLongClickListener {
                        setArmedDeleteId(layout.layoutId)
                        true
                    }
                }
                setOnClickListener {
                    if (armedDeleteId != null) {
                        setArmedDeleteId(null)
                    } else {
                        dialogRef?.dismiss()
                        applyConfigToHostAndThen(
                            preset = parentConfig,
                            targetSpatialLayout = if (layout.panels.isNotEmpty()) layout else null,
                            enterFullSpaceGroupMove = true,
                        )
                    }
                }
            }
            cardWrapper.addView(canvasView)

            val topRow = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(activity.dpPx(12), activity.dpPx(8), activity.dpPx(12), 0)
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.WRAP_CONTENT,
                    Gravity.TOP
                )
            }
            if (layout.isAutosave) {
                topRow.addView(TextView(activity).apply {
                    text = uiS.presetsAutosaveBadge
                    textSize = 10f
                    setTypeface(null, Typeface.BOLD)
                    setTextColor(Color.parseColor("#0B0D12"))
                    setPadding(activity.dpPx(7), activity.dpPx(2), activity.dpPx(7), activity.dpPx(2))
                    background = GradientDrawable().apply {
                        setColor(accentColor)
                        cornerRadius = activity.dpPx(6).toFloat()
                    }
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    ).apply { rightMargin = activity.dpPx(8) }
                })
            }
            topRow.addView(TextView(activity).apply {
                text = if (layout.isAutosave) uiS.presetsAutosaveSpatialLabel else layout.name
                textSize = 13f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#F8FAFC"))
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            })
            if (!layout.isAutosave) {
                topRow.addView(
                    activity.buildPillButton(
                        uiS.presetsOverwriteBtn,
                        MonochromeTokens.SURFACE_CONTAINER_HIGH,
                        Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                        cornerDp = 8,
                        strokeHex = MonochromeTokens.BORDER_SUBTLE
                    ) {
                        val updated = FullSpaceSessionController.saveManualSpatialPresetForHost(
                            hostKey = hostKey,
                            configId = parentConfig.configId,
                            customName = layout.name,
                            overwriteLayoutId = layout.layoutId,
                        )
                        if (updated != null) {
                            Toast.makeText(activity, uiS.presetsOverwrittenToast, Toast.LENGTH_SHORT).show()
                            selectedConfig = HostDisplayProfileStore.listHostConfigPresets(
                                activity, hostKey, getLastDisplayState()?.arOnlyMode, getLastMonitors()
                            ).firstOrNull { it.configId == parentConfig.configId } ?: parentConfig
                            renderCurrentLevel()
                        } else {
                            Toast.makeText(activity, uiS.presetsNoOpenMonitorsToast, Toast.LENGTH_SHORT).show()
                        }
                    }.apply {
                        textSize = 11f
                        minimumHeight = activity.dpPx(28)
                        minHeight = activity.dpPx(28)
                        setPadding(activity.dpPx(10), activity.dpPx(4), activity.dpPx(10), activity.dpPx(4))
                    }
                )
            }
            cardWrapper.addView(topRow)

            if (!layout.isAutosave) {
                val delOv = buildDeleteOverlay(layout.layoutId) {
                    HostDisplayProfileStore.deleteSpatialLayoutPreset(activity, hostKey, parentConfig.configId, layout.layoutId)
                    armedDeleteId = null
                    Toast.makeText(activity, uiS.presetsDeletedCardToast, Toast.LENGTH_SHORT).show()
                    selectedConfig = HostDisplayProfileStore.listHostConfigPresets(
                        activity, hostKey, getLastDisplayState()?.arOnlyMode, getLastMonitors()
                    ).firstOrNull { it.configId == parentConfig.configId } ?: parentConfig
                    renderCurrentLevel()
                }
                deleteOverlaysById[layout.layoutId] = delOv
                cardWrapper.addView(delOv)
            }
            return cardWrapper
        }

        renderCurrentLevel = {
            val uiS = AppI18n.s(activity)
            listCol.removeAllViews()
            actionBar.removeAllViews()
            deleteOverlaysById.clear()
            armedDeleteId = null

            val curCfg = selectedConfig
            if (curCfg == null) {
                dialogRef?.setTitle(AppI18n.fmt(uiS.presetsPerHostTitleFmt, host.name))
                headerHint.text = if (inFullSpace) uiS.presetsConfigHintFull else uiS.presetsConfigHintHome
                val saveBtn = activity.buildPillButton(
                    uiS.presetsSaveCurrentConfigBtn,
                    MonochromeTokens.SURFACE_CONTAINER_HIGH,
                    Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                    cornerDp = 10,
                    strokeHex = MonochromeTokens.ACCENT_LIGHT
                ) {
                    val monsNow = getLastMonitors()
                    if (monsNow.isEmpty()) return@buildPillButton
                    val seedSpatial = if (FullSpaceSessionController.isFullSpaceActive) {
                        FullSpaceSessionController.captureHostSpatialLayoutPreset(
                            hostKey = hostKey,
                            isAutosave = true,
                            centerOnGroup = true,
                        )
                    } else null
                    val saved = HostDisplayProfileStore.saveManualConfigPreset(
                        context = activity,
                        hostKey = hostKey,
                        arOnlyMode = getLastDisplayState()?.arOnlyMode ?: false,
                        monitors = monsNow,
                        openMonitorIds = StreamWindowRegistry.openMonitorIdsForHost(hostKey),
                        seedAutosaveSpatial = seedSpatial,
                    )
                    if (saved != null) {
                        Toast.makeText(activity, uiS.presetsSavedConfigToast, Toast.LENGTH_SHORT).show()
                        renderCurrentLevel()
                        listScroll.post { listScroll.fullScroll(View.FOCUS_UP) }
                    }
                }.apply {
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    )
                }
                actionBar.addView(saveBtn)

                val configs = HostDisplayProfileStore.listHostConfigPresets(
                    activity, hostKey, getLastDisplayState()?.arOnlyMode, getLastMonitors()
                )
                for (cfg in configs) {
                    listCol.addView(createConfigCard(cfg))
                }
            } else {
                val cfgLabel = if (curCfg.isAutosave) uiS.presetsAutosaveConfigLabel else curCfg.name
                dialogRef?.setTitle(AppI18n.fmt(uiS.presetsSpatialTitleFmt, cfgLabel))
                headerHint.text = uiS.presetsSpatialHint
                val backBtn = activity.buildPillButton(
                    uiS.presetsBackToConfigsBtn,
                    MonochromeTokens.SURFACE_CONTAINER_HIGH,
                    Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                    cornerDp = 10,
                    strokeHex = MonochromeTokens.BORDER_SUBTLE
                ) {
                    selectedConfig = null
                    renderCurrentLevel()
                }.apply {
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    ).apply { rightMargin = activity.dpPx(8) }
                }
                val saveSpatialBtn = activity.buildPillButton(
                    uiS.presetsSaveCurrentSpatialBtn,
                    MonochromeTokens.SURFACE_CONTAINER_HIGH,
                    Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                    cornerDp = 10,
                    strokeHex = MonochromeTokens.ACCENT_LIGHT
                ) {
                    val saved = FullSpaceSessionController.saveManualSpatialPresetForHost(
                        hostKey = hostKey,
                        configId = curCfg.configId,
                    )
                    if (saved != null) {
                        Toast.makeText(activity, uiS.presetsSavedSpatialToast, Toast.LENGTH_SHORT).show()
                        selectedConfig = HostDisplayProfileStore.listHostConfigPresets(
                            activity, hostKey, getLastDisplayState()?.arOnlyMode, getLastMonitors()
                        ).firstOrNull { it.configId == curCfg.configId } ?: curCfg
                        renderCurrentLevel()
                    } else {
                        Toast.makeText(activity, uiS.presetsNoOpenMonitorsToast, Toast.LENGTH_SHORT).show()
                    }
                }.apply {
                    layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
                }
                actionBar.addView(backBtn)
                actionBar.addView(saveSpatialBtn)

                val refreshed = HostDisplayProfileStore.listHostConfigPresets(
                    activity, hostKey, getLastDisplayState()?.arOnlyMode, getLastMonitors()
                ).firstOrNull { it.configId == curCfg.configId } ?: curCfg
                val existingAuto = refreshed.spatialLayouts.firstOrNull {
                    it.isAutosave || it.layoutId == HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID
                } ?: SpatialLayoutPreset(
                    layoutId = HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID,
                    name = "",
                    isAutosave = true,
                    panels = emptyList(),
                    updatedAtMs = refreshed.updatedAtMs,
                )
                listCol.addView(createSpatialLayoutCard(refreshed, existingAuto))
                for (sl in refreshed.spatialLayouts.filterNot {
                    it.isAutosave || it.layoutId == HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID
                }) {
                    listCol.addView(createSpatialLayoutCard(refreshed, sl))
                }
            }
        }

        val dlg = MaterialAlertDialogBuilder(activity)
            .setTitle(AppI18n.fmt(s.presetsPerHostTitleFmt, host.name))
            .setView(root)
            .setPositiveButton(s.closeBtn, null)
            .create()
        dialogRef = dlg
        renderCurrentLevel()
        dlg.show()
    }
}

internal class AppLayoutPresetsDialog(
    private val activity: AppCompatActivity,
    private val getLastSources: () -> SourcesResult?,
    private val onApplyPreset: (HostAppConfigPreset, SpatialLayoutPreset?, Boolean) -> Unit,
) {
    fun show(host: DiscoveredHost, hostKey: String) {
        val s = AppI18n.s(activity)
        val inFullSpace = FullSpaceSessionController.isFullSpaceActive
        var dialogRef: AlertDialog? = null
        var selectedPreset: HostAppConfigPreset? = null
        var armedDeleteId: String? = null
        val deleteOverlaysById = HashMap<String, View>()
        val accentColor = HostColorStore.colorIntForHost(activity, hostKey)

        fun spPx(v: Float): Float = TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_SP, v, activity.resources.displayMetrics
        )

        fun setArmedDeleteId(nextId: String?) {
            armedDeleteId = nextId
            for ((id, ov) in deleteOverlaysById) {
                ov.visibility = if (id == nextId) View.VISIBLE else View.GONE
            }
        }

        val root = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor(MonochromeTokens.BG_PANE_OPAQUE))
            setPadding(activity.dpPx(18), activity.dpPx(10), activity.dpPx(18), activity.dpPx(10))
        }
        val headerHint = TextView(activity).apply {
            textSize = 12f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            setPadding(0, 0, 0, activity.dpPx(10))
        }
        val actionBar = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = activity.dpPx(10) }
        }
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
        root.addView(headerHint)
        root.addView(actionBar)
        root.addView(listScroll)

        fun buildDeleteOverlay(id: String, onDeleteConfirmed: () -> Unit): View {
            val uiS = AppI18n.s(activity)
            return FrameLayout(activity).apply {
                visibility = if (armedDeleteId == id) View.VISIBLE else View.GONE
                isClickable = true
                isFocusable = true
                background = GradientDrawable().apply {
                    setColor(Color.parseColor("#D90D0F14"))
                    cornerRadius = activity.dpPx(14).toFloat()
                    setStroke(activity.dpPx(1), Color.parseColor("#EF4444"))
                }
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT
                )
                setOnClickListener { setArmedDeleteId(null) }
                addView(
                    activity.buildPillButton(uiS.presetsDeleteCenterBtn, "#DC2626", Color.WHITE, cornerDp = 10) {
                        onDeleteConfirmed()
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
                )
            }
        }

        lateinit var renderCurrentLevel: () -> Unit

        fun createPresetCard(preset: HostAppConfigPreset): View {
            val uiS = AppI18n.s(activity)
            val openIds = StreamWindowRegistry.openWindowIdsForHost(hostKey).toSet()
            val matchedLive = HostAppPresetStore.matchWindowsToPresetSlots(preset.apps, getLastSources(), openIds)
            val allOpen = preset.apps.isNotEmpty() && preset.apps.all { matchedLive[it.slotKey]?.id in openIds }

            val cardWrapper = FrameLayout(activity).apply {
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply { bottomMargin = activity.dpPx(10) }
            }
            val body = LinearLayout(activity).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(activity.dpPx(14), activity.dpPx(11), activity.dpPx(14), activity.dpPx(12))
                background = GradientDrawable().apply {
                    setColor(Color.parseColor(if (allOpen) "#1B2029" else "#14161C"))
                    cornerRadius = activity.dpPx(14).toFloat()
                    setStroke(activity.dpPx(if (allOpen) 2 else 1), if (allOpen) accentColor else Color.parseColor("#2E323C"))
                }
                isClickable = true
                isFocusable = true
                isLongClickable = true
                setOnLongClickListener {
                    setArmedDeleteId(preset.presetId)
                    true
                }
                setOnClickListener {
                    if (armedDeleteId != null) {
                        setArmedDeleteId(null)
                    } else if (inFullSpace) {
                        selectedPreset = preset
                        renderCurrentLevel()
                    } else {
                        dialogRef?.dismiss()
                        onApplyPreset(preset, null, false)
                    }
                }
            }

            val topRow = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply { bottomMargin = activity.dpPx(8) }
            }
            topRow.addView(TextView(activity).apply {
                text = preset.name
                textSize = 13.5f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#F8FAFC"))
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            })
            if (inFullSpace) {
                topRow.addView(TextView(activity).apply {
                    text = AppI18n.fmt(uiS.presetsSpatialCountFmt, preset.spatialLayouts.size) + "  ›"
                    textSize = 11.5f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                })
            }
            body.addView(topRow)

            val chipsScroll = HorizontalScrollView(activity).apply {
                isHorizontalScrollBarEnabled = false
                isClickable = false
            }
            val chipsRow = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }
            for ((idx, spec) in preset.apps.withIndex()) {
                val chip = LinearLayout(activity).apply {
                    orientation = LinearLayout.VERTICAL
                    setPadding(activity.dpPx(10), activity.dpPx(6), activity.dpPx(10), activity.dpPx(6))
                    background = GradientDrawable().apply {
                        setColor(Color.parseColor("#20242E"))
                        cornerRadius = activity.dpPx(9).toFloat()
                        setStroke(activity.dpPx(1), Color.parseColor("#394150"))
                    }
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    ).apply {
                        if (idx > 0) leftMargin = activity.dpPx(6)
                    }
                }
                val disp = if (spec.instanceIndex > 0) "${spec.appName} #${spec.instanceIndex + 1}" else spec.appName
                chip.addView(TextView(activity).apply {
                    text = disp
                    textSize = 12f
                    setTypeface(null, Typeface.BOLD)
                    setTextColor(Color.parseColor("#F8FAFC"))
                    maxLines = 1
                })
                chip.addView(TextView(activity).apply {
                    text = "${spec.width}×${spec.height}"
                    textSize = 10.5f
                    setTextColor(Color.parseColor("#94A3B8"))
                    maxLines = 1
                })
                chipsRow.addView(chip)
            }
            chipsScroll.addView(chipsRow)
            body.addView(chipsScroll)
            cardWrapper.addView(body)

            val delOv = buildDeleteOverlay(preset.presetId) {
                HostAppPresetStore.deletePreset(activity, hostKey, preset.presetId)
                armedDeleteId = null
                Toast.makeText(activity, uiS.presetsDeletedCardToast, Toast.LENGTH_SHORT).show()
                renderCurrentLevel()
            }
            deleteOverlaysById[preset.presetId] = delOv
            cardWrapper.addView(delOv)
            return cardWrapper
        }

        fun createAppSpatialLayoutCard(parentPreset: HostAppConfigPreset, layout: SpatialLayoutPreset): View {
            val uiS = AppI18n.s(activity)
            val cardCornerPx = activity.dpPx(14).toFloat()
            val nameBySlot = parentPreset.apps.associate { it.slotKey to it.appName }
            val cardWrapper = FrameLayout(activity).apply {
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    activity.dpPx(132)
                ).apply { bottomMargin = activity.dpPx(10) }
            }
            val canvasView = object : View(activity) {
                private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor(if (layout.isAutosave) "#171D26" else "#14161C")
                    style = Paint.Style.FILL
                }
                private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = if (layout.isAutosave) accentColor else Color.parseColor("#2E323C")
                    style = Paint.Style.STROKE
                    strokeWidth = activity.dpPx(if (layout.isAutosave) 2 else 1).toFloat()
                }
                private val boxFill = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.argb(120, Color.red(accentColor), Color.green(accentColor), Color.blue(accentColor))
                    style = Paint.Style.FILL
                }
                private val boxStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = accentColor
                    style = Paint.Style.STROKE
                    strokeWidth = activity.dpPx(2).toFloat()
                }
                private val subPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#94A3B8")
                    textAlign = Paint.Align.CENTER
                    textSize = spPx(11.5f)
                }
                private val idPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#F8FAFC")
                    typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
                    textAlign = Paint.Align.CENTER
                    textSize = spPx(9.5f)
                }
                private val cardRect = RectF()
                private val boxRect = RectF()

                override fun onDraw(canvas: Canvas) {
                    super.onDraw(canvas)
                    val w = width.toFloat(); val hPx = height.toFloat()
                    if (w <= 0f || hPx <= 0f) return
                    val inset = borderPaint.strokeWidth * 0.5f
                    cardRect.set(inset, inset, w - inset, hPx - inset)
                    canvas.drawRoundRect(cardRect, cardCornerPx, cardCornerPx, bgPaint)
                    canvas.drawRoundRect(cardRect, cardCornerPx, cardCornerPx, borderPaint)

                    val ps = layout.panels
                    if (ps.isEmpty()) {
                        canvas.drawText(uiS.presetsAutosaveSpatialDefaultSub, w * 0.5f, hPx * 0.62f, subPaint)
                        return
                    }
                    val isViewerRelPreview = layout.viewerRelative || FullSpaceGeometry.isLikelyMisflaggedViewerRelativeV1(layout)
                    val centerMargin = if (layout.poseVersion >= HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2) 0.35f else 0.18f
                    var minX = if (isViewerRelPreview) -centerMargin else Float.MAX_VALUE
                    var minY = Float.MAX_VALUE
                    var maxX = if (isViewerRelPreview) centerMargin else -Float.MAX_VALUE
                    var maxY = -Float.MAX_VALUE
                    for (p in ps) {
                        val hw = p.widthMeters * 0.5f * p.scaleRatio
                        val hh = p.heightMeters * 0.5f * p.scaleRatio
                        minX = minOf(minX, p.relX - hw); maxX = maxOf(maxX, p.relX + hw)
                        minY = minOf(minY, p.relY - hh); maxY = maxOf(maxY, p.relY + hh)
                    }
                    val totalW = (maxX - minX).coerceAtLeast(0.2f)
                    val totalH = (maxY - minY).coerceAtLeast(0.2f)
                    val padH = activity.dpPx(18).toFloat()
                    val padTop = activity.dpPx(34).toFloat()
                    val padBot = activity.dpPx(12).toFloat()
                    val availW = (w - padH * 2f).coerceAtLeast(24f)
                    val availH = (hPx - padTop - padBot).coerceAtLeast(24f)
                    val scale = minOf(availW / totalW, availH / totalH)
                    val drawW = totalW * scale
                    val drawH = totalH * scale
                    val offX = (w - drawW) * 0.5f - minX * scale
                    val offY = padTop + (availH - drawH) * 0.5f + maxY * scale
                    val rad = activity.dpPx(6).toFloat()
                    for (p in ps) {
                        val hw = p.widthMeters * 0.5f * p.scaleRatio
                        val hh = p.heightMeters * 0.5f * p.scaleRatio
                        val l = offX + (p.relX - hw) * scale + 2f
                        val r = offX + (p.relX + hw) * scale - 2f
                        val t = offY - (p.relY + hh) * scale + 2f
                        val bt = offY - (p.relY - hh) * scale - 2f
                        if (r - l < 8f || bt - t < 8f) continue
                        boxRect.set(l, t, r, bt)
                        canvas.drawRoundRect(boxRect, rad, rad, boxFill)
                        canvas.drawRoundRect(boxRect, rad, rad, boxStroke)
                        val lbl = (nameBySlot[p.monitorId] ?: p.monitorId).take(8)
                        val fm = idPaint.fontMetrics
                        canvas.drawText(lbl, boxRect.centerX(), boxRect.centerY() - (fm.ascent + fm.descent) * 0.5f, idPaint)
                    }
                }
            }.apply {
                isClickable = true
                isFocusable = true
                isLongClickable = !layout.isAutosave
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT
                )
                if (!layout.isAutosave) {
                    setOnLongClickListener {
                        setArmedDeleteId(layout.layoutId)
                        true
                    }
                }
                setOnClickListener {
                    if (armedDeleteId != null) {
                        setArmedDeleteId(null)
                    } else {
                        dialogRef?.dismiss()
                        onApplyPreset(parentPreset, if (layout.panels.isNotEmpty()) layout else null, true)
                    }
                }
            }
            cardWrapper.addView(canvasView)

            val topRow = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(activity.dpPx(12), activity.dpPx(8), activity.dpPx(12), 0)
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.WRAP_CONTENT,
                    Gravity.TOP
                )
            }
            if (layout.isAutosave) {
                topRow.addView(TextView(activity).apply {
                    text = uiS.presetsAutosaveBadge
                    textSize = 10f
                    setTypeface(null, Typeface.BOLD)
                    setTextColor(Color.parseColor("#0B0D12"))
                    setPadding(activity.dpPx(7), activity.dpPx(2), activity.dpPx(7), activity.dpPx(2))
                    background = GradientDrawable().apply {
                        setColor(accentColor)
                        cornerRadius = activity.dpPx(6).toFloat()
                    }
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    ).apply { rightMargin = activity.dpPx(8) }
                })
            }
            topRow.addView(TextView(activity).apply {
                text = if (layout.isAutosave) uiS.presetsAutosaveSpatialLabel else layout.name
                textSize = 13f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#F8FAFC"))
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            })
            if (!layout.isAutosave) {
                topRow.addView(
                    activity.buildPillButton(
                        uiS.presetsOverwriteBtn,
                        MonochromeTokens.SURFACE_CONTAINER_HIGH,
                        Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                        cornerDp = 8,
                        strokeHex = MonochromeTokens.BORDER_SUBTLE
                    ) {
                        val updated = FullSpaceSessionController.saveManualAppSpatialPresetForHost(
                            hostKey = hostKey,
                            preset = parentPreset,
                            sources = getLastSources(),
                            customName = layout.name,
                            overwriteLayoutId = layout.layoutId,
                        )
                        if (updated != null) {
                            Toast.makeText(activity, uiS.presetsOverwrittenToast, Toast.LENGTH_SHORT).show()
                            selectedPreset = HostAppPresetStore.listPresets(activity, hostKey)
                                .firstOrNull { it.presetId == parentPreset.presetId } ?: parentPreset
                            renderCurrentLevel()
                        } else {
                            Toast.makeText(activity, uiS.appPresetsNoPinnedOpenToast, Toast.LENGTH_SHORT).show()
                        }
                    }.apply {
                        textSize = 11f
                        minimumHeight = activity.dpPx(28)
                        minHeight = activity.dpPx(28)
                        setPadding(activity.dpPx(10), activity.dpPx(4), activity.dpPx(10), activity.dpPx(4))
                    }
                )
            }
            cardWrapper.addView(topRow)

            if (!layout.isAutosave) {
                val delOv = buildDeleteOverlay(layout.layoutId) {
                    HostAppPresetStore.deleteSpatialLayout(activity, hostKey, parentPreset.presetId, layout.layoutId)
                    armedDeleteId = null
                    Toast.makeText(activity, uiS.presetsDeletedCardToast, Toast.LENGTH_SHORT).show()
                    selectedPreset = HostAppPresetStore.listPresets(activity, hostKey)
                        .firstOrNull { it.presetId == parentPreset.presetId } ?: parentPreset
                    renderCurrentLevel()
                }
                deleteOverlaysById[layout.layoutId] = delOv
                cardWrapper.addView(delOv)
            }
            return cardWrapper
        }

        renderCurrentLevel = {
            val uiS = AppI18n.s(activity)
            listCol.removeAllViews()
            actionBar.removeAllViews()
            deleteOverlaysById.clear()
            armedDeleteId = null

            val curPreset = selectedPreset
            if (curPreset == null) {
                dialogRef?.setTitle(AppI18n.fmt(uiS.appPresetsTitleFmt, host.name))
                headerHint.text = if (inFullSpace) uiS.appPresetsHintFull else uiS.appPresetsHintHome
                val saveBtn = activity.buildPillButton(
                    uiS.appPresetsSaveCurrentBtn,
                    MonochromeTokens.SURFACE_CONTAINER_HIGH,
                    Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                    cornerDp = 10,
                    strokeHex = MonochromeTokens.ACCENT_LIGHT
                ) {
                    val src = getLastSources()
                    val openWinIds = StreamWindowRegistry.openWindowIdsForHost(hostKey)
                    val (specs, slotMap, skipped) = HostAppPresetStore.resolvePinnedSpecsFromOpenWindows(
                        openWindowIds = openWinIds,
                        windows = src?.windows.orEmpty(),
                        taskbarItems = src?.shellTaskbar?.items.orEmpty(),
                    )
                    if (specs.isEmpty()) {
                        Toast.makeText(activity, uiS.appPresetsNoPinnedOpenToast, Toast.LENGTH_SHORT).show()
                        return@buildPillButton
                    }
                    val seedSpatial = if (FullSpaceSessionController.isFullSpaceActive) {
                        FullSpaceSessionController.captureHostAppSpatialPoses(hostKey, slotMap, centerOnGroup = true)?.let { poses ->
                            SpatialLayoutPreset(
                                layoutId = HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID,
                                name = "",
                                isAutosave = true,
                                panels = poses,
                                updatedAtMs = System.currentTimeMillis(),
                                viewerRelative = true,
                                poseVersion = HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2,
                            )
                        }
                    } else null
                    val saved = HostAppPresetStore.savePreset(
                        context = activity,
                        hostKey = hostKey,
                        specs = specs,
                        seedAutosaveSpatial = seedSpatial,
                    )
                    if (saved != null) {
                        val msg = if (skipped > 0) {
                            AppI18n.fmt(uiS.appPresetsSavedSkippedUnpinnedFmt, specs.size, skipped)
                        } else {
                            AppI18n.fmt(uiS.appPresetsSavedToastFmt, specs.size)
                        }
                        Toast.makeText(activity, msg, Toast.LENGTH_SHORT).show()
                        renderCurrentLevel()
                        listScroll.post { listScroll.fullScroll(View.FOCUS_UP) }
                    }
                }.apply {
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    )
                }
                actionBar.addView(saveBtn)

                val presets = HostAppPresetStore.listPresets(activity, hostKey)
                if (presets.isEmpty()) {
                    listCol.addView(TextView(activity).apply {
                        text = uiS.appPresetsEmptyMsg
                        textSize = 13f
                        setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                        setPadding(activity.dpPx(8), activity.dpPx(28), activity.dpPx(8), activity.dpPx(28))
                    })
                } else {
                    for (p in presets) {
                        listCol.addView(createPresetCard(p))
                    }
                }
            } else {
                dialogRef?.setTitle(AppI18n.fmt(uiS.presetsSpatialTitleFmt, curPreset.name))
                headerHint.text = uiS.presetsSpatialHint
                val backBtn = activity.buildPillButton(
                    uiS.appPresetsBackToSetsBtn,
                    MonochromeTokens.SURFACE_CONTAINER_HIGH,
                    Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                    cornerDp = 10,
                    strokeHex = MonochromeTokens.BORDER_SUBTLE
                ) {
                    selectedPreset = null
                    renderCurrentLevel()
                }.apply {
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    ).apply { rightMargin = activity.dpPx(8) }
                }
                val saveSpatialBtn = activity.buildPillButton(
                    uiS.presetsSaveCurrentSpatialBtn,
                    MonochromeTokens.SURFACE_CONTAINER_HIGH,
                    Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
                    cornerDp = 10,
                    strokeHex = MonochromeTokens.ACCENT_LIGHT
                ) {
                    val saved = FullSpaceSessionController.saveManualAppSpatialPresetForHost(
                        hostKey = hostKey,
                        preset = curPreset,
                        sources = getLastSources(),
                    )
                    if (saved != null) {
                        Toast.makeText(activity, uiS.presetsSavedSpatialToast, Toast.LENGTH_SHORT).show()
                        selectedPreset = HostAppPresetStore.listPresets(activity, hostKey)
                            .firstOrNull { it.presetId == curPreset.presetId } ?: curPreset
                        renderCurrentLevel()
                    } else {
                        Toast.makeText(activity, uiS.appPresetsNoPinnedOpenToast, Toast.LENGTH_SHORT).show()
                    }
                }.apply {
                    layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
                }
                actionBar.addView(backBtn)
                actionBar.addView(saveSpatialBtn)

                val refreshed = HostAppPresetStore.listPresets(activity, hostKey)
                    .firstOrNull { it.presetId == curPreset.presetId } ?: curPreset
                val existingAuto = refreshed.spatialLayouts.firstOrNull {
                    it.isAutosave || it.layoutId == HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID
                } ?: SpatialLayoutPreset(
                    layoutId = HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID,
                    name = "",
                    isAutosave = true,
                    panels = emptyList(),
                    updatedAtMs = refreshed.updatedAtMs,
                )
                listCol.addView(createAppSpatialLayoutCard(refreshed, existingAuto))
                for (sl in refreshed.spatialLayouts.filterNot {
                    it.isAutosave || it.layoutId == HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID
                }) {
                    listCol.addView(createAppSpatialLayoutCard(refreshed, sl))
                }
            }
        }

        val dlg = MaterialAlertDialogBuilder(activity)
            .setTitle(AppI18n.fmt(s.appPresetsTitleFmt, host.name))
            .setView(root)
            .setPositiveButton(s.closeBtn, null)
            .create()
        dialogRef = dlg
        renderCurrentLevel()
        dlg.show()
    }
}
