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
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.inputmethod.InputMethodManager
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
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

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private lateinit var prefs: android.content.SharedPreferences

    private lateinit var hostSelectorBtn: Button
    private lateinit var langBtn: Button
    private lateinit var statusText: TextView
    private lateinit var displayStageFrame: FrameLayout
    private lateinit var displayCanvas: DisplayCanvasView
    private lateinit var onboardingCard: LinearLayout
    private lateinit var gearOverlayCard: LinearLayout
    private lateinit var gearHeaderTitle: TextView
    private lateinit var gearScrollView: ScrollView
    private lateinit var gearListContainer: LinearLayout
    private lateinit var appWindowsToggleBtn: Button
    private lateinit var appWindowsScroll: ScrollView
    private lateinit var sourcesContainer: LinearLayout
    private lateinit var bitrateBtn: Button
    private lateinit var codecBtn: Button
    private lateinit var btnAllMons: Button
    private lateinit var modeBtn: Button
    private lateinit var virtCountBtn: Button
    private lateinit var spkBtn: Button
    private lateinit var boostBtn: Button
    private lateinit var mutePcBtn: Button
    private lateinit var micBtn: Button
    private lateinit var pcKbBtn: Button

    private var selectedBitrateMbps = 50
    private var selectedFps = 60
    private var selectedCodec = "hevc10"
    private var lastMonitors: List<MonitorItem> = emptyList()
    private var lastSources: SourcesResult? = null
    private var currentHost: DiscoveredHost? = null
    private var discoveredHosts: List<DiscoveredHost> = emptyList()
    private var lastConnectedIp: String = ""
    private var lastDisplayState: DisplayState? = null
    private var isBusyTopology = false
    private var isAppWindowsExpanded = false
    private var isActivityVisible = false
    private var pendingVirtCount: Int? = null
    private var pendingVirtCountJob: Job? = null
    private var openGearMonitorId: String? = null
    private var observedStreamAct: StreamWindowActivity? = null
    private var isOnboardingShown = false
    private var pendingImePickerOnResume = false
    private val quietSyncInFlight = java.util.concurrent.atomic.AtomicBoolean(false)
    private var lastSourcesSyncMs = 0L

    private val registryListener: () -> Unit = {
        refreshToggleStates()
    }
    private val audioListener: () -> Unit = {
        updateAudioControlUi()
    }
    private val pcKbListener: () -> Unit = {
        updatePcKbControlUi()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences("desk2xr_prefs", MODE_PRIVATE)
        AppI18n.init(this)
        AudioBridge.setBoostDb(prefs.getInt("audio_boost_db", 6))
        selectedBitrateMbps = prefs.getInt("selected_bitrate_mbps", 50)
        selectedCodec = prefs.getString("selected_codec", "hevc10") ?: "hevc10"
        StreamWindowRegistry.purgeZombieTasks(this)
        handleControlIntent(intent)
        buildUi()
        StreamWindowRegistry.addListener(registryListener)
        StreamWindowRegistry.onSourceInvalidated = { syncSourcesQuietly() }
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
        if (pendingImePickerOnResume) {
            pendingImePickerOnResume = false
            if (PcKeyboardBridge.isImeEnabled(this)) {
                startPcKbCapture(clipOnly = false)
                if (!PcKeyboardBridge.isImeSelected(this)) {
                    Toast.makeText(this, AppI18n.s(this).pcKbSelectPickerToast, Toast.LENGTH_LONG).show()
                    displayStageFrame.postDelayed({
                        val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
                        imm?.showInputMethodPicker()
                    }, 200)
                }
            }
        }
    }

    override fun onPause() {
        super.onPause()
    }

    override fun onStop() {
        super.onStop()
        isActivityVisible = false
    }

    override fun onDestroy() {
        super.onDestroy()
        observedStreamAct?.onStateChanged = null
        observedStreamAct = null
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
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor("#12161F"))
            setPadding(dp(20), dp(16), dp(20), dp(16))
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
            setTextColor(Color.parseColor("#F8FAFC"))
        }
        val subtitle = TextView(this).apply {
            text = s.appSubtitle
            textSize = 13f
            setTextColor(Color.parseColor("#94A3B8"))
        }
        val headerSpacer = View(this).apply {
            layoutParams = LinearLayout.LayoutParams(0, 1, 1f)
        }
        langBtn = makeButton("${s.langBtnLabel}: ${AppI18n.currentAutonym(this)} ▾", "#1E293B") {
            showLanguagePickerDialog()
        }.apply {
            textSize = 12f
            setPadding(dp(10), dp(6), dp(10), dp(6))
        }
        header.addView(title)
        header.addView(subtitle)
        header.addView(headerSpacer)
        header.addView(langBtn)
        root.addView(header)

        // Connection bar (PC Selector - no manual IP entry required)
        val connRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(12), 0, dp(8))
        }
        hostSelectorBtn = makeButton(s.pcSearchingBtn, "#1E293B", Color.parseColor("#F8FAFC")) {
            showHostPickerDialog()
        }.apply {
            gravity = Gravity.START or Gravity.CENTER_VERTICAL
            maxLines = 1
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val btnQr = makeButton(s.qrPairBtn, "#0284C7") { launchQrScanner() }
        val btnScan = makeButton(s.switchPcBtn, "#334155") { showHostPickerDialog(autoRescan = true) }
        val btnConnect = makeButton(s.reloadBtn, "#0284C7") { refreshOrAutoConnect() }
        connRow.addView(hostSelectorBtn)
        connRow.addView(spacer(8))
        connRow.addView(btnQr)
        connRow.addView(spacer(8))
        connRow.addView(btnScan)
        connRow.addView(spacer(8))
        connRow.addView(btnConnect)
        root.addView(connRow)

        // Row 1: Display mode, virtual monitor count, bulk toggle
        val vddRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(2), 0, dp(8))
        }
        modeBtn = makeButton(s.modeNormalBtn, "#334155") {
            toggleDisplayMode()
        }
        val virtLabel = TextView(this).apply {
            text = s.virtScreensLabel
            textSize = 13f
            setTextColor(Color.parseColor("#CBD5E1"))
            setPadding(dp(8), 0, dp(6), 0)
        }
        val btnVirtMinus = makeButton("-", "#1E293B") {
            scheduleVirtualCountDelta(-1)
        }
        virtCountBtn = makeButton(AppI18n.fmt(s.monitorCountUnitFmt, 1), "#1E293B") {
            promptVirtualCount()
        }
        val btnVirtPlus = makeButton("+", "#1E293B") {
            scheduleVirtualCountDelta(+1)
        }
        btnAllMons = makeButton(s.expandAllMonitorsBtn, "#0EA5E9", Color.parseColor("#0B1120")) {
            toggleAllMonitors()
        }
        pcKbBtn = makeButton(s.pcKbOffBtn, "#334155") {
            onPcKbButtonClicked()
        }
        vddRow.addView(modeBtn)
        vddRow.addView(virtLabel)
        vddRow.addView(btnVirtMinus)
        vddRow.addView(spacer(4))
        vddRow.addView(virtCountBtn)
        vddRow.addView(spacer(4))
        vddRow.addView(btnVirtPlus)
        vddRow.addView(spacer(10))
        vddRow.addView(btnAllMons)
        vddRow.addView(spacer(8))
        vddRow.addView(pcKbBtn)
        val vddScroll = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            addView(vddRow)
        }
        root.addView(vddScroll)

        // Row 2: Audio & Stream quality controls
        val audioRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, 0, 0, dp(8))
        }
        spkBtn = makeButton(s.pcAudioOff, "#334155") {
            applyAudioToggle(!AudioBridge.speakerOn, AudioBridge.micOn, AudioBridge.mutePcOn)
        }
        boostBtn = makeButton(formatBoostLabel(AudioBridge.boostDb), "#1E293B") {
            val next = when (AudioBridge.boostDb) {
                0 -> 6
                6 -> 12
                else -> 0
            }
            prefs.edit().putInt("audio_boost_db", next).apply()
            AudioBridge.setBoostDb(next)
        }
        mutePcBtn = makeButton(s.mutePcOn, "#0284C7") {
            applyAudioToggle(AudioBridge.speakerOn, AudioBridge.micOn, !AudioBridge.mutePcOn)
        }
        micBtn = makeButton(s.auraMicOff, "#334155") {
            if (!AudioBridge.micOn && checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
                requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), 1001)
            } else {
                applyAudioToggle(AudioBridge.speakerOn, !AudioBridge.micOn, AudioBridge.mutePcOn)
            }
        }
        bitrateBtn = makeButton(formatBitrateLabel(selectedBitrateMbps), "#1E293B") {
            selectedBitrateMbps = when (selectedBitrateMbps) {
                30 -> 50
                50 -> 80
                80 -> 120
                120 -> 200
                else -> 30
            }
            prefs.edit().putInt("selected_bitrate_mbps", selectedBitrateMbps).apply()
            bitrateBtn.text = formatBitrateLabel(selectedBitrateMbps)
        }
        codecBtn = makeButton(formatCodecLabel(selectedCodec), "#1E293B") {
            selectedCodec = when (selectedCodec) {
                "hevc10" -> "hevc"
                "hevc" -> "h264"
                else -> "hevc10"
            }
            prefs.edit().putString("selected_codec", selectedCodec).apply()
            codecBtn.text = formatCodecLabel(selectedCodec)
        }
        audioRow.addView(spkBtn)
        audioRow.addView(spacer(6))
        audioRow.addView(boostBtn)
        audioRow.addView(spacer(6))
        audioRow.addView(mutePcBtn)
        audioRow.addView(spacer(6))
        audioRow.addView(micBtn)
        audioRow.addView(spacer(10))
        audioRow.addView(bitrateBtn)
        audioRow.addView(spacer(6))
        audioRow.addView(codecBtn)
        val audioScroll = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            addView(audioRow)
        }
        root.addView(audioScroll)

        statusText = TextView(this).apply {
            text = s.searchingHosts
            textSize = 13f
            setTextColor(Color.parseColor("#38BDF8"))
            setPadding(0, 0, 0, dp(8))
        }
        root.addView(statusText)

        // Main Centerpiece: 2D Spatial Display Topology Canvas + Inline Gear Settings Card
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
                if (openGearMonitorId == m.id) {
                    closeGearMenu()
                } else {
                    openGearMenu(m)
                }
            }
            onOutsideGearTap = {
                closeGearMenu()
            }
            onMonitorLayoutChanged = { specs ->
                applyMonitorLayoutFromCanvas(specs)
            }
            onBoxesUpdated = { _ ->
                val gid = openGearMonitorId
                if (gid != null) {
                    displayStageFrame.post { positionGearOverlayCard(gid) }
                }
            }
        }
        displayStageFrame.addView(displayCanvas)

        onboardingCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            visibility = if (isOnboardingShown) View.VISIBLE else View.GONE
            setPadding(dp(20), dp(16), dp(20), dp(16))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#E60F172A"))
                cornerRadius = dp(12).toFloat()
                setStroke(dp(1), Color.parseColor("#334155"))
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
                setTextColor(Color.parseColor("#F8FAFC"))
                setPadding(0, 0, 0, dp(8))
            })

            addView(TextView(this@LauncherActivity).apply {
                text = AppI18n.fmt(s.onboardingStepsFmt, Desk2XRProtocol.PC_HOST_DISPLAY_URL)
                textSize = 13f
                setTextColor(Color.parseColor("#CBD5E1"))
                setLineSpacing(dp(4).toFloat(), 1.0f)
                setPadding(0, 0, 0, dp(12))
            })

            val linkRow = LinearLayout(this@LauncherActivity).apply {
                orientation = LinearLayout.HORIZONTAL
                setPadding(0, 0, 0, dp(10))
            }
            linkRow.addView(makeButton(s.copyUrlBtn, "#334155") {
                val cm = getSystemService(CLIPBOARD_SERVICE) as? ClipboardManager
                cm?.setPrimaryClip(ClipData.newPlainText("Desk2XR Host URL", Desk2XRProtocol.PC_HOST_DOWNLOAD_URL))
                Toast.makeText(this@LauncherActivity, s.urlCopiedToast, Toast.LENGTH_SHORT).show()
            })
            linkRow.addView(spacer(8))
            linkRow.addView(makeButton(s.openPageBtn, "#334155") {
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
            ctaRow.addView(makeButton(s.scanQrCtaBtn, "#0EA5E9", Color.parseColor("#0B1120")) {
                launchQrScanner()
            }.apply {
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            })
            ctaRow.addView(spacer(8))
            ctaRow.addView(makeButton(s.autoDiscoverIpBtn, "#334155") {
                showHostPickerDialog(autoRescan = false)
            })
            addView(ctaRow)
        }
        displayStageFrame.addView(onboardingCard)

        gearOverlayCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            visibility = View.GONE
            isClickable = true
            isFocusable = true
            clipToOutline = true
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#F20F172A"))
                cornerRadius = dp(9).toFloat()
                setStroke(dp(2), Color.parseColor("#38BDF8"))
            }
            layoutParams = FrameLayout.LayoutParams(dp(240), dp(220))
        }

        val gearHeader = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setBackgroundColor(Color.parseColor("#FF162238"))
            setPadding(dp(8), dp(4), dp(6), dp(4))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                dp(32)
            )
        }
        gearHeaderTitle = TextView(this).apply {
            textSize = 11.5f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#F8FAFC"))
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val gearCloseBtn = object : View(this) {
            private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor("#0284C7")
                style = Paint.Style.FILL
            }
            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                val r = RectF(0f, 0f, width.toFloat(), height.toFloat())
                canvas.drawRoundRect(r, dp(6).toFloat(), dp(6).toFloat(), bgPaint)
                val iconR = (minOf(width, height) * 0.30f).coerceAtLeast(dp(4).toFloat())
                GearIconDrawer.draw(canvas, width * 0.5f, height * 0.5f, iconR, Color.WHITE)
            }
        }.apply {
            layoutParams = LinearLayout.LayoutParams(dp(26), dp(24))
            setOnClickListener { closeGearMenu() }
        }
        gearHeader.addView(gearHeaderTitle)
        gearHeader.addView(spacer(4))
        gearHeader.addView(gearCloseBtn)

        gearListContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(6), dp(6), dp(6), dp(8))
        }
        gearScrollView = ScrollView(this).apply {
            isScrollbarFadingEnabled = false
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                0,
                1f
            )
            addView(gearListContainer)
            setOnGenericMotionListener { _, ev ->
                if (ev.actionMasked == MotionEvent.ACTION_SCROLL) {
                    val vScroll = ev.getAxisValue(MotionEvent.AXIS_VSCROLL)
                    if (vScroll != 0f) {
                        smoothScrollBy(0, (-vScroll * dp(48)).roundToInt())
                        return@setOnGenericMotionListener true
                    }
                }
                false
            }
        }
        gearOverlayCard.addView(gearHeader)
        gearOverlayCard.addView(gearScrollView)
        displayStageFrame.addView(gearOverlayCard)
        root.addView(displayStageFrame)

        // Collapsible bottom strip for individual App Windows
        appWindowsToggleBtn = makeButton(AppI18n.fmt(s.appWindowsToggleFmt, 0, "▾"), "#1E293B", Color.parseColor("#CBD5E1")) {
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

        setContentView(root)
    }

    private fun makeButton(
        label: String,
        bgHex: String,
        fgColor: Int = Color.WHITE,
        onClick: () -> Unit
    ): Button = Button(this).apply {
        text = label
        textSize = 13f
        isAllCaps = false
        setTextColor(fgColor)
        setBackgroundColor(Color.parseColor(bgHex))
        setPadding(dp(14), dp(8), dp(14), dp(8))
        setOnClickListener { onClick() }
    }

    private fun spacer(widthDp: Int): View = View(this).apply {
        layoutParams = LinearLayout.LayoutParams(dp(widthDp), 1)
    }

    private fun showLanguagePickerDialog() {
        val s = AppI18n.s(this)
        val sysCode = AppI18n.detectSystemLangCode(this)
        val sysAutoLabel = "${s.langAutoSystem} (${AppI18n.autonymFor(sysCode)})"
        val codes = ArrayList<String>(1 + AppI18n.supportedLanguages.size).apply {
            add("auto")
            for (opt in AppI18n.supportedLanguages) add(opt.code)
        }
        val labels = ArrayList<String>(1 + AppI18n.supportedLanguages.size).apply {
            add(sysAutoLabel)
            for (opt in AppI18n.supportedLanguages) add(opt.autonym)
        }
        val curPref = AppI18n.getSavedLangPref(this)
        val checkedIdx = codes.indexOf(curPref).coerceAtLeast(0)
        AlertDialog.Builder(this)
            .setTitle(s.selectLanguageTitle)
            .setSingleChoiceItems(labels.toTypedArray(), checkedIdx) { dlg, which ->
                val chosen = codes[which]
                AppI18n.setSavedLangPref(this, chosen)
                dlg.dismiss()
                applyLanguageInPlace()
            }
            .setNegativeButton(s.closeBtn, null)
            .show()
    }

    private fun applyLanguageInPlace() {
        closeGearMenu()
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
    }

    private fun updateHostSelectorUi(connected: Boolean) {
        val s = AppI18n.s(this)
        val h = currentHost
        hostSelectorBtn.text = when {
            h != null && connected -> AppI18n.fmt(s.pcConnectedFmt, h.name, AppI18n.localizeVia(s, h.via))
            h != null -> AppI18n.fmt(s.pcDisconnectedFmt, h.name, AppI18n.localizeVia(s, h.via))
            else -> s.pcSelectPromptBtn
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
                val (res, st) = withContext(Dispatchers.IO) {
                    try {
                        val s = Desk2XRProtocol.fetchSources(activeHost.ip, activeHost.port, activeToken)
                        val d = try {
                            Desk2XRProtocol.fetchDisplayState(activeHost.ip, activeHost.port, activeToken)
                        } catch (_: Exception) {
                            null
                        }
                        s to d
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
                            s to d
                        } else {
                            throw firstErr
                        }
                    }
                }
                currentHost = activeHost
                HostStore.upsertHost(prefs, activeHost, activeToken, setAsLast = true)
                lastMonitors = res.monitors
                lastSources = res
                lastConnectedIp = activeHost.ip
                lastSourcesSyncMs = System.currentTimeMillis()
                showOnboardingCard(false)
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, currentHostKey(), res)
                if (st != null) {
                    lastDisplayState = st
                    updateDisplayControlUi(st)
                }
                renderSources(activeHost.ip, res)
                updateBulkMonitorButton()
                updateHostSelectorUi(connected = true)
                val uiStr = AppI18n.s(this@LauncherActivity)
                val modeStr = if (st?.arOnlyMode == true) uiStr.modeShortArOnly else uiStr.modeShortNormal
                statusText.text = AppI18n.fmt(
                    uiStr.connectedSummaryFmt,
                    activeHost.name,
                    AppI18n.localizeVia(uiStr, activeHost.via),
                    modeStr,
                    res.monitors.size,
                    res.windows.size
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

    private fun showHostPickerDialog(autoRescan: Boolean = false) {
        val s = AppI18n.s(this)
        if (autoRescan) {
            statusText.text = s.rescanningPcs
            scope.launch {
                val saved = HostStore.loadAll(prefs)
                discoveredHosts = HostDiscovery.discoverAll(this@LauncherActivity, saved, includeSubnetSweepFallback = true)
                showHostPickerDialog(autoRescan = false)
            }
            return
        }

        val saved = HostStore.loadAll(prefs)
        val onlineIds = discoveredHosts.map { it.hostId }.toSet()
        val offlineSaved = saved.filter { sh ->
            sh.hostId !in onlineIds && discoveredHosts.none { d -> sh.addresses.any { it in d.addresses } }
        }

        val entries = ArrayList<Pair<String, () -> Unit>>()
        for (h in discoveredHosts) {
            val paired = !HostStore.findToken(prefs, h).isNullOrEmpty()
            val isCur = currentHost?.hostId == h.hostId && lastConnectedIp == h.ip
            val locVia = AppI18n.localizeVia(s, h.via)
            val badge = when {
                isCur -> AppI18n.fmt(s.badgeConnectedFmt, locVia)
                paired -> AppI18n.fmt(s.badgePairedFmt, locVia)
                else -> AppI18n.fmt(s.badgeUnpairedFmt, locVia)
            }
            entries.add("${h.name}  [$badge]" to { connectToHost(h) })
        }
        for (sh in offlineSaved) {
            entries.add("${sh.name}  [${s.badgeSavedProbe}]" to {
                scope.launch {
                    val uiS = AppI18n.s(this@LauncherActivity)
                    statusText.text = AppI18n.fmt(uiS.tryingConnectFmt, sh.name)
                    val probed = HostDiscovery.probeSavedHostFast(sh, 1000)
                    if (probed != null) {
                        connectToHost(probed)
                    } else {
                        statusText.text = AppI18n.fmt(uiS.connectFailedFmt, sh.name)
                    }
                }
            })
        }

        val builder = AlertDialog.Builder(this)
            .setTitle(s.selectPcTitle)
            .setNeutralButton(s.rescanBtn) { _, _ -> showHostPickerDialog(autoRescan = true) }
            .setNegativeButton(s.manualIpBtn) { _, _ -> promptManualIpDialog() }
            .setPositiveButton(s.closeBtn, null)

        if (entries.isEmpty()) {
            builder.setMessage(s.noHostFoundMsg)
        } else {
            builder.setItems(entries.map { it.first }.toTypedArray()) { _, idx ->
                entries[idx].second.invoke()
            }
        }
        builder.show()
    }

    private fun promptManualIpDialog() {
        val s = AppI18n.s(this)
        val ipInput = EditText(this).apply {
            hint = s.manualIpHint
            inputType = InputType.TYPE_CLASS_TEXT
        }
        AlertDialog.Builder(this)
            .setTitle(s.manualIpTitle)
            .setMessage(s.manualIpMsg)
            .setView(ipInput)
            .setPositiveButton(s.connectBtn) { _, _ ->
                val ip = ipInput.text.toString().trim()
                if (ip.isEmpty()) return@setPositiveButton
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
        AlertDialog.Builder(this)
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
            if (::codecBtn.isInitialized) {
                codecBtn.text = formatCodecLabel(selectedCodec)
            }
        }

        statusText.text = AppI18n.fmt(AppI18n.s(this).connectingFromQrFmt, payload.name)
        scope.launch {
            try {
                val cands = (listOf("127.0.0.1") + payload.ips).distinct()
                val reached = withContext(Dispatchers.IO) {
                    val found = ArrayList<DiscoveredHost>()
                    for (cand in cands) {
                        val info = Desk2XRProtocol.fetchHostInfo(cand, payload.port, 900)
                        if (info != null && (payload.hostId.isEmpty() || info.hostId == payload.hostId)) {
                            found.add(info)
                        }
                    }
                    found.minByOrNull { HostDiscovery.transportRank(it) }
                }

                val targetHost = reached ?: run {
                    val fallbackIp = payload.ips.firstOrNull()
                    if (fallbackIp.isNullOrEmpty()) {
                        statusText.text = AppI18n.s(this@LauncherActivity).qrIpUnreachableMsg
                        return@launch
                    }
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
                    if (::codecBtn.isInitialized) {
                        codecBtn.text = formatCodecLabel(selectedCodec)
                    }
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
                statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).qrPairFailedFmt, e.message ?: "")
            }
        }
    }

    private fun updateAudioControlUi() {
        if (!::spkBtn.isInitialized) return
        val s = AppI18n.s(this)
        if (AudioBridge.speakerOn) {
            spkBtn.text = s.pcAudioOn
            spkBtn.setBackgroundColor(Color.parseColor("#0EA5E9"))
            spkBtn.setTextColor(Color.parseColor("#0B1120"))
        } else {
            spkBtn.text = s.pcAudioOff
            spkBtn.setBackgroundColor(Color.parseColor("#334155"))
            spkBtn.setTextColor(Color.WHITE)
        }
        if (::boostBtn.isInitialized) {
            val db = AudioBridge.boostDb
            boostBtn.text = formatBoostLabel(db)
            boostBtn.setBackgroundColor(Color.parseColor(if (db > 0) "#0284C7" else "#334155"))
            boostBtn.setTextColor(Color.WHITE)
        }
        if (AudioBridge.mutePcOn) {
            mutePcBtn.text = s.mutePcOn
            mutePcBtn.setBackgroundColor(Color.parseColor("#0284C7"))
            mutePcBtn.setTextColor(Color.WHITE)
        } else {
            mutePcBtn.text = s.mutePcOff
            mutePcBtn.setBackgroundColor(Color.parseColor("#334155"))
            mutePcBtn.setTextColor(Color.parseColor("#CBD5E1"))
        }
        if (AudioBridge.micOn) {
            micBtn.text = s.auraMicOn
            micBtn.setBackgroundColor(Color.parseColor("#10B981"))
            micBtn.setTextColor(Color.parseColor("#0B1120"))
        } else {
            micBtn.text = s.auraMicOff
            micBtn.setBackgroundColor(Color.parseColor("#334155"))
            micBtn.setTextColor(Color.WHITE)
        }
    }

    private fun updatePcKbControlUi() {
        if (!::pcKbBtn.isInitialized) return
        val s = AppI18n.s(this)
        if (PcKeyboardBridge.isRunning) {
            pcKbBtn.text = if (PcKeyboardBridge.mouseActive) s.pcKbMouseOnBtn else s.pcKbOnBtn
            pcKbBtn.setBackgroundColor(Color.parseColor("#10B981"))
            pcKbBtn.setTextColor(Color.parseColor("#0B1120"))
        } else {
            pcKbBtn.text = s.pcKbOffBtn
            pcKbBtn.setBackgroundColor(Color.parseColor("#334155"))
            pcKbBtn.setTextColor(Color.WHITE)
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
        PcKeyboardBridge.start(ip, port, token, this, currentHost?.hostId ?: "", clipOnly = clipOnly)
        Toast.makeText(this, s.pcKbStartedToast, Toast.LENGTH_SHORT).show()
    }

    private fun onPcKbButtonClicked() {
        val s = AppI18n.s(this)
        if (PcKeyboardBridge.isRunning) {
            PcKeyboardBridge.stop(restoreKeyboard = true)
            return
        }
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty()) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        if (!PcKeyboardBridge.isImeEnabled(this)) {
            AlertDialog.Builder(this)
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
            return
        }
        startPcKbCapture(clipOnly = false)
        if (!PcKeyboardBridge.isImeSelected(this)) {
            Toast.makeText(this, s.pcKbSelectPickerToast, Toast.LENGTH_LONG).show()
            val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
            imm?.showInputMethodPicker()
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

    private fun applyAudioToggle(spk: Boolean, mic: Boolean, mutePc: Boolean) {
        val ip = currentHost?.ip ?: lastConnectedIp
        if (ip.isEmpty()) return
        val token = currentToken() ?: ""
        AudioBridge.updateConfig(
            ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, spk, mic, mutePc,
            context = this, hostId = currentHost?.hostId ?: ""
        )
    }

    private fun scheduleVirtualCountDelta(delta: Int) {
        val arOnly = lastDisplayState?.arOnlyMode == true
        val minCount = if (arOnly) 1 else 0
        val base = pendingVirtCount ?: lastDisplayState?.virtualCount ?: 1
        val next = (base + delta).coerceIn(minCount, 4)
        pendingVirtCount = next
        virtCountBtn.text = AppI18n.fmt(AppI18n.s(this).monitorCountUnitFmt, next)
        pendingVirtCountJob?.cancel()
        pendingVirtCountJob = scope.launch {
            delay(600)
            val target = pendingVirtCount ?: return@launch
            pendingVirtCount = null
            changeVirtualCount(target)
        }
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
                renderSources(activeHost.ip, res)
                updateBulkMonitorButton()
                updateHostSelectorUi(connected = true)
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
            while (isActive) {
                delay(4000)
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

                val pingOk = withContext(Dispatchers.IO) {
                    try {
                        Desk2XRProtocol.pingHost(ip, h?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                        true
                    } catch (_: Exception) {
                        false
                    }
                }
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
            modeBtn.text = s.modeArOnlyBtn
            modeBtn.setBackgroundColor(Color.parseColor("#7C3AED"))
            modeBtn.setTextColor(Color.WHITE)
        } else {
            modeBtn.text = s.modeNormalBtn
            modeBtn.setBackgroundColor(Color.parseColor("#334155"))
            modeBtn.setTextColor(Color.WHITE)
        }
        virtCountBtn.text = AppI18n.fmt(s.monitorCountUnitFmt, st.virtualCount)
        modeBtn.isEnabled = st.vddAvailable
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
        scope.launch {
            try {
                val oldPhysicalIds = lastMonitors.filter { !it.isVirtual }.map { it.id }
                val st = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.setDisplayMode(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, targetArOnly, targetVirtCount)
                }
                lastDisplayState = st
                updateDisplayControlUi(st)
                if (targetArOnly) {
                    for (pid in oldPhysicalIds) {
                        StreamWindowRegistry.close(this@LauncherActivity, StreamWindowRegistry.buildUri(ip, "monitor", pid))
                    }
                    if (!AudioBridge.speakerOn) {
                        AudioBridge.updateConfig(
                            ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, true, AudioBridge.micOn, true,
                            context = this@LauncherActivity, hostId = currentHost?.hostId ?: ""
                        )
                    }
                }
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                }
                lastMonitors = res.monitors
                lastSources = res
                lastConnectedIp = ip
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, currentHostKey(), res)
                if (targetArOnly) {
                    for (m in res.monitors.filter { it.isVirtual }) {
                        val uri = StreamWindowRegistry.buildUri(currentHostKey(), "monitor", m.id)
                        if (!StreamWindowRegistry.isOpen(this@LauncherActivity, uri)) {
                            openStreamWindow(ip, "monitor", m.id, "Monitor ${m.id}: ${m.name}", m.width, m.height)
                        }
                    }
                }
                renderSources(ip, res)
                updateBulkMonitorButton()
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

    private fun promptVirtualCount() {
        val s = AppI18n.s(this)
        val options = arrayOf(
            s.virtCountZero,
            AppI18n.fmt(s.monitorCountUnitFmt, 1),
            AppI18n.fmt(s.monitorCountUnitFmt, 2),
            AppI18n.fmt(s.monitorCountUnitFmt, 3),
            AppI18n.fmt(s.monitorCountUnitFmt, 4),
        )
        AlertDialog.Builder(this)
            .setTitle(s.virtCountDialogTitle)
            .setItems(options) { _, which ->
                changeVirtualCount(which)
            }
            .show()
    }

    private fun changeVirtualCount(newCountRaw: Int) {
        if (isBusyTopology) return
        val ip = currentHost?.ip ?: lastConnectedIp
        if (ip.isEmpty()) return
        val token = currentToken() ?: return
        val arOnly = lastDisplayState?.arOnlyMode == true
        val minCount = if (arOnly) 1 else 0
        val count = newCountRaw.coerceIn(minCount, 4)

        isBusyTopology = true
        statusText.text = AppI18n.fmt(AppI18n.s(this).changingVirtCountFmt, count)
        scope.launch {
            try {
                val oldMonitors = lastMonitors
                val st = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.setVirtualCount(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, count)
                }
                lastDisplayState = st
                updateDisplayControlUi(st)
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fetchSources(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                }
                lastMonitors = res.monitors
                lastSources = res
                lastConnectedIp = ip
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, currentHostKey(), res)
                val activeIds = res.monitors.map { it.id }.toSet()
                for (prevM in oldMonitors) {
                    if (prevM.id !in activeIds) {
                        StreamWindowRegistry.close(this@LauncherActivity, StreamWindowRegistry.buildUri(currentHostKey(), "monitor", prevM.id))
                    }
                }
                renderSources(ip, res)
                updateBulkMonitorButton()
                val h = currentHost
                val uiS = AppI18n.s(this@LauncherActivity)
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
                statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).virtCountErrorFmt, e.message ?: "")
            } finally {
                isBusyTopology = false
            }
        }
    }

    private fun promptVirtualResolution(ip: String, monitor: MonitorItem) {
        promptVirtualResolutionForTargets(ip, monitor.id, listOf(monitor))
    }

    private fun promptVirtualResolutionForTargets(ip: String, titleLabel: String, targets: List<MonitorItem>) {
        val token = currentToken() ?: return
        val s = AppI18n.s(this)
        val presets = listOf(
            DisplayModeOption(1600, 1000, 72, s.resPresetOpt16x10, 100),
            DisplayModeOption(1600, 900, 72, s.resPresetOpt16x9, 100),
            DisplayModeOption(1280, 800, 72, s.resPresetMultiLight, 100),
            DisplayModeOption(2560, 1600, 72, s.resPresetHiDpi, 200),
            DisplayModeOption(1920, 1200, 72, s.resPresetNative16x10, 100),
            DisplayModeOption(1920, 1080, 72, "1920 x 1080 @ 72Hz / 100% (FHD 72fps)", 100),
            DisplayModeOption(2560, 1440, 72, s.resPresetWQHDGame, 100),
            DisplayModeOption(2560, 1440, 72, "2560 x 1440 @ 72Hz / 125% (WQHD 72fps)", 125),
            DisplayModeOption(2880, 1920, 60, "2880 x 1920 @ 60Hz / 150% (3K 3:2)", 150),
        )
        AlertDialog.Builder(this)
            .setTitle(AppI18n.fmt(s.resChangeTitleFmt, titleLabel))
            .setItems(presets.map { it.label }.toTypedArray()) { _, idx ->
                val opt = presets[idx]
                statusText.text = AppI18n.fmt(AppI18n.s(this).changingResFmt, titleLabel, opt.width, opt.height, opt.hz)
                scope.launch {
                    try {
                        var lastSt: DisplayState? = null
                        withContext(Dispatchers.IO) {
                            for (m in targets) {
                                MonitorControlPrefs.setPreferredPixelArea(
                                    this@LauncherActivity,
                                    m.id,
                                    opt.width.toLong() * opt.height.toLong()
                                )
                                lastSt = Desk2XRProtocol.setMonitorResolution(
                                    ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token,
                                    m.id, opt.width, opt.height, opt.hz, opt.dpi
                                )
                            }
                        }
                        selectedFps = if (opt.hz == 72) 72 else 60
                        if (lastSt != null) {
                            lastDisplayState = lastSt
                            updateDisplayControlUi(lastSt!!)
                        }
                        refreshOrAutoConnect()
                    } catch (e: Exception) {
                        statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).resChangeErrorFmt, e.message ?: "")
                    }
                }
            }
            .show()
    }

    private fun promptVirtualDpi(ip: String, monitor: MonitorItem) {
        val token = currentToken() ?: return
        val s = AppI18n.s(this)
        val options = listOf(
            100 to s.dpi100Game,
            125 to "125%",
            150 to "150%",
            175 to "175%",
            200 to s.dpi200Crisp,
        )
        AlertDialog.Builder(this)
            .setTitle(AppI18n.fmt(s.dpiDialogTitleFmt, monitor.id))
            .setItems(options.map { it.second }.toTypedArray()) { _, idx ->
                val selectedDpi = options[idx].first
                statusText.text = AppI18n.fmt(AppI18n.s(this).changingDpiFmt, monitor.id, selectedDpi)
                scope.launch {
                    try {
                        val st = withContext(Dispatchers.IO) {
                            Desk2XRProtocol.setMonitorDpi(
                                ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token,
                                monitor.id, selectedDpi
                            )
                        }
                        lastDisplayState = st
                        updateDisplayControlUi(st)
                        refreshOrAutoConnect()
                    } catch (e: Exception) {
                        statusText.text = AppI18n.fmt(AppI18n.s(this@LauncherActivity).dpiChangeErrorFmt, e.message ?: "")
                    }
                }
            }
            .show()
    }

    private fun applyMonitorLayoutFromCanvas(specs: List<MonitorPositionSpec>) {
        if (isBusyTopology) return
        val ip = currentHost?.ip ?: lastConnectedIp
        if (ip.isEmpty()) return
        val token = currentToken() ?: return

        closeGearMenu()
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
                renderSources(ip, res)
                updateBulkMonitorButton()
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
                Toast.makeText(this@LauncherActivity, uiS.layoutUpdatedToast, Toast.LENGTH_SHORT).show()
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

    private fun triggerFitMonitorWindows(ip: String, monitor: MonitorItem) {
        val token = currentToken() ?: return
        scope.launch {
            try {
                val res = withContext(Dispatchers.IO) {
                    Desk2XRProtocol.fitMonitorWindows(
                        ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, monitor.id
                    )
                }
                val uiS = AppI18n.s(this@LauncherActivity)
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
                statusText.text = msg
                Toast.makeText(this@LauncherActivity, msg, Toast.LENGTH_SHORT).show()
            } catch (e: Exception) {
                val err = AppI18n.fmt(AppI18n.s(this@LauncherActivity).fitWindowErrorFmt, e.message ?: "")
                statusText.text = err
                Toast.makeText(this@LauncherActivity, err, Toast.LENGTH_SHORT).show()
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
                }
            }
        }
    }

    private fun openGearMenu(monitor: MonitorItem) {
        observedStreamAct?.onStateChanged = null
        observedStreamAct = null
        openGearMonitorId = monitor.id
        displayCanvas.activeGearMonitorId = monitor.id
        rebuildGearMenuRows(monitor)
        positionGearOverlayCard(monitor.id)
        gearOverlayCard.visibility = View.VISIBLE
        gearScrollView.scrollTo(0, 0)
    }

    private fun closeGearMenu() {
        observedStreamAct?.onStateChanged = null
        observedStreamAct = null
        openGearMonitorId = null
        displayCanvas.activeGearMonitorId = null
        if (::gearOverlayCard.isInitialized) {
            gearOverlayCard.visibility = View.GONE
        }
    }

    private fun positionGearOverlayCard(monitorId: String) {
        if (!::gearOverlayCard.isInitialized || !::displayStageFrame.isInitialized) return
        val r = displayCanvas.getMonitorRect(monitorId) ?: return
        val stageW = displayStageFrame.width
        val stageH = displayStageFrame.height
        if (stageW <= 0 || stageH <= 0) return

        val minW = dp(215)
        val minH = dp(175)
        val targetW: Int
        val targetH: Int
        var left: Int
        var top: Int
        if (r.width() >= dp(185) && r.height() >= dp(140)) {
            targetW = r.width().roundToInt()
            targetH = r.height().roundToInt()
            left = r.left.roundToInt()
            top = r.top.roundToInt()
        } else {
            targetW = maxOf(r.width().roundToInt(), minW).coerceAtMost((stageW - dp(8)).coerceAtLeast(100))
            targetH = maxOf(r.height().roundToInt(), minH).coerceAtMost((stageH - dp(8)).coerceAtLeast(100))
            left = (r.centerX() - targetW * 0.5f).roundToInt()
            top = (r.centerY() - targetH * 0.5f).roundToInt()
        }
        val minTop = dp(26)
        val maxLeft = (stageW - targetW - dp(4)).coerceAtLeast(dp(4))
        val maxTop = (stageH - targetH - dp(4)).coerceAtLeast(minTop)
        left = left.coerceIn(dp(4), maxLeft)
        top = top.coerceIn(minTop, maxTop)

        val lp = gearOverlayCard.layoutParams as FrameLayout.LayoutParams
        if (lp.width != targetW || lp.height != targetH || lp.leftMargin != left || lp.topMargin != top) {
            lp.width = targetW
            lp.height = targetH
            lp.leftMargin = left
            lp.topMargin = top
            gearOverlayCard.layoutParams = lp
        }
    }

    private fun makeGearBtn(label: String, bgHex: String, onClick: () -> Unit): Button = Button(this).apply {
        text = label
        textSize = 11f
        isAllCaps = false
        maxLines = 1
        ellipsize = TextUtils.TruncateAt.END
        setTextColor(Color.WHITE)
        setBackgroundColor(Color.parseColor(bgHex))
        setPadding(dp(8), dp(4), dp(8), dp(4))
        minimumHeight = dp(30)
        minHeight = dp(30)
        setOnClickListener { onClick() }
    }

    private fun addGearFullRow(label: String, bgHex: String, onClick: () -> Unit) {
        val btn = makeGearBtn(label, bgHex, onClick).apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = dp(4) }
        }
        gearListContainer.addView(btn)
    }

    private fun addGearMultiRow(items: List<Triple<String, String, () -> Unit>>) {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = dp(4) }
        }
        for (idx in items.indices) {
            val (label, bgHex, fn) = items[idx]
            val btn = makeGearBtn(label, bgHex, fn).apply {
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                    if (idx < items.lastIndex) rightMargin = dp(4)
                }
            }
            row.addView(btn)
        }
        gearListContainer.addView(row)
    }

    private fun rebuildGearMenuRows(monitor: MonitorItem) {
        if (!::gearListContainer.isInitialized) return
        val ip = currentHost?.ip ?: lastConnectedIp
        val uri = StreamWindowRegistry.buildUri(currentHostKey(), "monitor", monitor.id)
        val liveAct = StreamWindowRegistry.getActivity(uri)
        val isOpen = liveAct != null || StreamWindowRegistry.isOpen(this, uri)

        observedStreamAct?.onStateChanged = null
        observedStreamAct = liveAct
        liveAct?.onStateChanged = {
            if (openGearMonitorId == monitor.id) {
                val curMon = lastMonitors.firstOrNull { it.id == monitor.id } ?: monitor
                rebuildGearMenuRows(curMon)
            }
        }

        val s = AppI18n.s(this)
        val statsSuffix = if (liveAct != null) " • ${liveAct.latestStatsLine}" else if (isOpen) " • ${s.gearStarting}" else ""
        gearHeaderTitle.text = "${monitor.id} (${monitor.width}x${monitor.height})$statsSuffix"
        gearListContainer.removeAllViews()

        val touchOn = liveAct?.isTouchEnabled() ?: MonitorControlPrefs.isTouchEnabled(this, "monitor", monitor.id)
        val preferTouch = liveAct?.isPreferTouchModeNow() ?: MonitorControlPrefs.isPreferTouchMode(this, "monitor", monitor.id)
        val aspectLocked = liveAct?.isAspectLockedNow() ?: MonitorControlPrefs.isAspectLocked(this, "monitor", monitor.id)
        val rightArmed = liveAct?.isRightClickArmedNow() ?: false

        addGearFullRow(
            if (isOpen) s.displayOnClose else s.displayOffOpen,
            if (isOpen) "#0284C7" else "#334155"
        ) {
            if (ip.isNotEmpty()) {
                toggleStreamWindow(ip, "monitor", monitor.id, monitor.name, monitor.width, monitor.height)
            }
        }

        if (monitor.isVirtual && ip.isNotEmpty()) {
            addGearFullRow(AppI18n.fmt(s.resolutionBtnFmt, monitor.width, monitor.height, monitor.refreshHz), "#1E293B") {
                promptVirtualResolution(ip, monitor)
            }
            addGearFullRow(AppI18n.fmt(s.scaleDpiBtnFmt, monitor.dpiPercent), "#1E293B") {
                promptVirtualDpi(ip, monitor)
            }
        }

        if (ip.isNotEmpty()) {
            addGearFullRow(s.fitOverflowWindowsBtn, "#1E293B") {
                triggerFitMonitorWindows(ip, monitor)
            }
        }

        addGearFullRow(
            if (aspectLocked) s.aspectLockOn else s.aspectLockOff,
            if (aspectLocked) "#0D9488" else "#334155"
        ) {
            val next = !aspectLocked
            MonitorControlPrefs.setAspectLocked(this, "monitor", monitor.id, next)
            liveAct?.setAspectLockedFromControl(next) ?: rebuildGearMenuRows(monitor)
        }

        addGearFullRow(
            if (preferTouch) s.inputModeTouch else s.inputModeMouse,
            if (preferTouch) "#0D9488" else "#475569"
        ) {
            val next = !preferTouch
            MonitorControlPrefs.setPreferTouchMode(this, "monitor", monitor.id, next)
            liveAct?.setPreferTouchModeFromControl(next) ?: rebuildGearMenuRows(monitor)
        }

        addGearFullRow(
            if (touchOn) s.screenCtrlOn else s.screenCtrlOff,
            if (touchOn) "#0284C7" else "#334155"
        ) {
            val next = !touchOn
            MonitorControlPrefs.setTouchEnabled(this, "monitor", monitor.id, next)
            liveAct?.setTouchEnabledFromControl(next) ?: rebuildGearMenuRows(monitor)
        }

        addGearMultiRow(
            listOf(
                Triple(
                    if (rightArmed) s.rightClickArmed else s.rightClickArm,
                    if (rightArmed) "#D97706" else "#334155"
                ) {
                    if (liveAct == null) {
                        Toast.makeText(this, s.turnDisplayOnFirstToast, Toast.LENGTH_SHORT).show()
                    } else {
                        liveAct.setRightClickArmedFromControl(!rightArmed)
                    }
                },
                Triple(s.native1To1Size, "#334155") {
                    if (liveAct == null) {
                        Toast.makeText(this, s.turnDisplayOnFirstToast, Toast.LENGTH_SHORT).show()
                    } else {
                        liveAct.applyNative1To1FromControl()
                    }
                }
            )
        )

        addGearMultiRow(
            listOf(
                Triple(s.softKbBtn, "#334155") {
                    if (liveAct == null) {
                        Toast.makeText(this, s.turnDisplayOnFirstToast, Toast.LENGTH_SHORT).show()
                    } else {
                        liveAct.openSoftKeyboardFromControl()
                    }
                },
                Triple(s.clipboardBtn, "#334155") {
                    showClipboardDialog()
                },
                Triple(s.resyncBtn, "#334155") {
                    if (liveAct == null) {
                        Toast.makeText(this, s.turnDisplayOnFirstToast, Toast.LENGTH_SHORT).show()
                    } else {
                        liveAct.requestIdrFromControl()
                    }
                }
            )
        )
    }

    private fun showClipboardDialog() {
        val s = AppI18n.s(this)
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty()) {
            Toast.makeText(this, s.connectPcFirstToast, Toast.LENGTH_SHORT).show()
            return
        }
        val options = arrayOf(s.clipAuraToPc, s.clipPcToAura)
        AlertDialog.Builder(this)
            .setTitle(s.clipboardTitle)
            .setItems(options) { _, which ->
                val cm = getSystemService(CLIPBOARD_SERVICE) as? ClipboardManager
                if (which == 0) {
                    val clipText = cm?.primaryClip?.getItemAt(0)?.coerceToText(this)?.toString()
                    if (clipText.isNullOrEmpty()) {
                        Toast.makeText(this, s.auraClipEmptyToast, Toast.LENGTH_SHORT).show()
                    } else {
                        scope.launch(Dispatchers.IO) {
                            val ok = try {
                                Desk2XRProtocol.pushHostClipboard(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token, clipText, paste = true)
                            } catch (_: Exception) { false }
                            withContext(Dispatchers.Main) {
                                val uiS = AppI18n.s(this@LauncherActivity)
                                Toast.makeText(this@LauncherActivity, if (ok) uiS.pastedToPcToast else uiS.sendToPcFailedToast, Toast.LENGTH_SHORT).show()
                            }
                        }
                    }
                } else {
                    scope.launch(Dispatchers.IO) {
                        val txt = try {
                            Desk2XRProtocol.fetchHostClipboard(ip, Desk2XRProtocol.DEFAULT_TCP_PORT, token)
                        } catch (_: Exception) { null }
                        withContext(Dispatchers.Main) {
                            val uiS = AppI18n.s(this@LauncherActivity)
                            if (txt == null) {
                                Toast.makeText(this@LauncherActivity, uiS.fetchFromPcFailedToast, Toast.LENGTH_SHORT).show()
                            } else {
                                cm?.setPrimaryClip(ClipData.newPlainText("Desk2XR", txt))
                                Toast.makeText(this@LauncherActivity, AppI18n.fmt(uiS.copiedToAuraFmt, txt.length), Toast.LENGTH_SHORT).show()
                            }
                        }
                    }
                }
            }
            .show()
    }

    private fun showAppWindowSettingsDialog(w: WindowItem) {
        val s = AppI18n.s(this)
        val uri = StreamWindowRegistry.buildUri(currentHostKey(), "window", w.id)
        val liveAct = StreamWindowRegistry.getActivity(uri)
        val touchOn = liveAct?.isTouchEnabled() ?: MonitorControlPrefs.isTouchEnabled(this, "window", w.id)
        val preferTouch = liveAct?.isPreferTouchModeNow() ?: MonitorControlPrefs.isPreferTouchMode(this, "window", w.id)
        val aspectLocked = liveAct?.isAspectLockedNow() ?: MonitorControlPrefs.isAspectLocked(this, "window", w.id)
        val items = arrayOf(
            if (aspectLocked) s.aspectLockOn else s.aspectLockOff,
            AppI18n.fmt(s.inputModeSwitchFmt, if (preferTouch) s.inputModeTouch else s.inputModeMouse),
            if (touchOn) s.screenCtrlOn else s.screenCtrlOff,
            s.native1To1Size,
            s.videoResyncItem
        )
        AlertDialog.Builder(this)
            .setTitle(AppI18n.fmt(s.winSettingsTitleFmt, w.title))
            .setItems(items) { _, idx ->
                when (idx) {
                    0 -> {
                        MonitorControlPrefs.setAspectLocked(this, "window", w.id, !aspectLocked)
                        liveAct?.setAspectLockedFromControl(!aspectLocked)
                    }
                    1 -> {
                        MonitorControlPrefs.setPreferTouchMode(this, "window", w.id, !preferTouch)
                        liveAct?.setPreferTouchModeFromControl(!preferTouch)
                    }
                    2 -> {
                        MonitorControlPrefs.setTouchEnabled(this, "window", w.id, !touchOn)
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
        renderSources(lastConnectedIp, src)
        updateBulkMonitorButton()
        val gid = openGearMonitorId
        if (gid != null) {
            val mon = src.monitors.firstOrNull { it.id == gid }
            if (mon != null) {
                rebuildGearMenuRows(mon)
                positionGearOverlayCard(mon.id)
            } else {
                closeGearMenu()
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
            setBackgroundColor(Color.parseColor(if (isOpen) "#162B4D" else "#1E293B"))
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
            setTextColor(Color.parseColor("#F8FAFC"))
            maxLines = 1
        }
        val tvSub = TextView(this).apply {
            text = sub
            textSize = 12f
            setTextColor(Color.parseColor("#94A3B8"))
        }
        textCol.addView(tvTitle)
        textCol.addView(tvSub)

        val s = AppI18n.s(this)
        val btnToggle = if (isOpen) {
            makeButton(s.showingOnBtn, "#0EA5E9", Color.parseColor("#0B1120")) { onClick() }
        } else {
            makeButton(s.showingOffBtn, "#334155", Color.parseColor("#E2E8F0")) { onClick() }
        }
        card.addView(textCol)
        if (extraBtnLabel != null && onExtraClick != null) {
            card.addView(spacer(8))
            card.addView(makeButton(extraBtnLabel, "#475569") { onExtraClick() })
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
            btnAllMons.setBackgroundColor(Color.parseColor("#0284C7"))
            btnAllMons.setTextColor(Color.WHITE)
        } else {
            btnAllMons.text = s.expandAllMonitorsBtn
            btnAllMons.setBackgroundColor(Color.parseColor("#0EA5E9"))
            btnAllMons.setTextColor(Color.parseColor("#0B1120"))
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
