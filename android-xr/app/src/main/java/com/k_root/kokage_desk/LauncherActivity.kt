package com.k_root.kokage_desk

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
import android.text.InputFilter
import android.text.InputType
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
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

    private val registryListener: () -> Unit = {
        refreshToggleStates()
    }
    private val audioListener: () -> Unit = {
        updateAudioControlUi()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences("kokage_desk_prefs", MODE_PRIVATE)
        AudioBridge.setBoostDb(prefs.getInt("audio_boost_db", 6))
        selectedBitrateMbps = prefs.getInt("selected_bitrate_mbps", 50)
        selectedCodec = prefs.getString("selected_codec", "hevc10") ?: "hevc10"
        StreamWindowRegistry.purgeZombieTasks(this)
        handleControlIntent(intent)
        buildUi()
        StreamWindowRegistry.addListener(registryListener)
        AudioBridge.addListener(audioListener)
        updateAudioControlUi()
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
            uri.scheme.equals("kokagedesk", ignoreCase = true) &&
            uri.host.equals("pair", ignoreCase = true)
        ) {
            KokageProtocol.parsePairingQr(uri.toString())?.let { payload ->
                pairWithQrPayload(payload)
            }
        }
    }

    override fun onResume() {
        super.onResume()
        isActivityVisible = true
        StreamWindowRegistry.purgeZombieTasks(this)
        refreshToggleStates()
        updateAudioControlUi()
    }

    override fun onPause() {
        super.onPause()
        isActivityVisible = false
    }

    override fun onDestroy() {
        super.onDestroy()
        observedStreamAct?.onStateChanged = null
        observedStreamAct = null
        StreamWindowRegistry.removeListener(registryListener)
        AudioBridge.removeListener(audioListener)
        scope.cancel()
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    private fun buildUi() {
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
            text = "Kokage Desk"
            textSize = 22f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#F8FAFC"))
        }
        val subtitle = TextView(this).apply {
            text = "  Android XR マルチウィンドウPC配信"
            textSize = 13f
            setTextColor(Color.parseColor("#94A3B8"))
        }
        header.addView(title)
        header.addView(subtitle)
        root.addView(header)

        // Connection bar (PC Selector - no manual IP entry required)
        val connRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(12), 0, dp(8))
        }
        hostSelectorBtn = makeButton("PC: 自動検索中...", "#1E293B", Color.parseColor("#F8FAFC")) {
            showHostPickerDialog()
        }.apply {
            gravity = Gravity.START or Gravity.CENTER_VERTICAL
            maxLines = 1
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val btnQr = makeButton("QRペアリング", "#0284C7") { launchQrScanner() }
        val btnScan = makeButton("PC切替", "#334155") { showHostPickerDialog(autoRescan = true) }
        val btnConnect = makeButton("再読込", "#0284C7") { refreshOrAutoConnect() }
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
        modeBtn = makeButton("表示モード: 物理＋仮想 (通常)", "#334155") {
            toggleDisplayMode()
        }
        val virtLabel = TextView(this).apply {
            text = "  仮想画面:"
            textSize = 13f
            setTextColor(Color.parseColor("#CBD5E1"))
            setPadding(dp(8), 0, dp(6), 0)
        }
        val btnVirtMinus = makeButton("-", "#1E293B") {
            scheduleVirtualCountDelta(-1)
        }
        virtCountBtn = makeButton("1枚", "#1E293B") {
            promptVirtualCount()
        }
        val btnVirtPlus = makeButton("+", "#1E293B") {
            scheduleVirtualCountDelta(+1)
        }
        btnAllMons = makeButton("全モニターを一括展開", "#0EA5E9", Color.parseColor("#0B1120")) {
            toggleAllMonitors()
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
        root.addView(vddRow)

        // Row 2: Audio & Stream quality controls
        val audioRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, 0, 0, dp(8))
        }
        spkBtn = makeButton("PC音声: OFF", "#334155") {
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
        mutePcBtn = makeButton("PC本体消音: ON", "#0284C7") {
            applyAudioToggle(AudioBridge.speakerOn, AudioBridge.micOn, !AudioBridge.mutePcOn)
        }
        micBtn = makeButton("AURAマイク: OFF", "#334155") {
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
            text = "ホストを検索中..."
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
            onVirtualMonitorLongPress = { m ->
                val ip = currentHost?.ip ?: lastConnectedIp
                if (ip.isNotEmpty() && m.isVirtual) {
                    promptVirtualResolution(ip, m)
                }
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
            visibility = View.GONE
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
                text = "はじめてのPC接続セットアップ"
                textSize = 17f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#F8FAFC"))
                setPadding(0, 0, 0, dp(8))
            })

            addView(TextView(this@LauncherActivity).apply {
                text = "1. Windows PC に Kokage Desk Host をダウンロードして起動してください\n" +
                    "   配布ページ: ${KokageProtocol.PC_HOST_DISPLAY_URL}\n" +
                    "2. PC側を起動するとペアリング用の QR コードが表示されます\n" +
                    "3. 下のボタンを押して AURA のカメラで PC 画面の QR を読み取ります"
                textSize = 13f
                setTextColor(Color.parseColor("#CBD5E1"))
                setLineSpacing(dp(4).toFloat(), 1.0f)
                setPadding(0, 0, 0, dp(12))
            })

            val linkRow = LinearLayout(this@LauncherActivity).apply {
                orientation = LinearLayout.HORIZONTAL
                setPadding(0, 0, 0, dp(10))
            }
            linkRow.addView(makeButton("配布URLをコピー", "#334155") {
                val cm = getSystemService(CLIPBOARD_SERVICE) as? ClipboardManager
                cm?.setPrimaryClip(ClipData.newPlainText("Kokage Desk Host URL", KokageProtocol.PC_HOST_DOWNLOAD_URL))
                Toast.makeText(this@LauncherActivity, "PC向け配布URLをコピーしました", Toast.LENGTH_SHORT).show()
            })
            linkRow.addView(spacer(8))
            linkRow.addView(makeButton("配布ページを開く", "#334155") {
                try {
                    startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(KokageProtocol.PC_HOST_DOWNLOAD_URL)))
                } catch (_: Exception) {
                    Toast.makeText(this@LauncherActivity, "ブラウザを開けませんでした。URLをコピーしてPCで開いてください", Toast.LENGTH_SHORT).show()
                }
            })
            addView(linkRow)

            val ctaRow = LinearLayout(this@LauncherActivity).apply {
                orientation = LinearLayout.HORIZONTAL
            }
            ctaRow.addView(makeButton("カメラでQRコードを読み取ってペアリング", "#0EA5E9", Color.parseColor("#0B1120")) {
                launchQrScanner()
            }.apply {
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            })
            ctaRow.addView(spacer(8))
            ctaRow.addView(makeButton("自動検索 / IP接続", "#334155") {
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
        appWindowsToggleBtn = makeButton("個別アプリウィンドウ (0) ▾", "#1E293B", Color.parseColor("#CBD5E1")) {
            isAppWindowsExpanded = !isAppWindowsExpanded
            appWindowsScroll.visibility = if (isAppWindowsExpanded) View.VISIBLE else View.GONE
            val cnt = lastSources?.windows?.size ?: 0
            appWindowsToggleBtn.text = "個別アプリウィンドウ ($cnt) " + if (isAppWindowsExpanded) "▴" else "▾"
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

    private fun updateHostSelectorUi(connected: Boolean) {
        val h = currentHost
        hostSelectorBtn.text = when {
            h != null && connected -> "PC: ${h.name}  •  接続中 (${h.via})  ▾"
            h != null -> "PC: ${h.name}  •  未接続 (${h.via})  ▾"
            else -> "PC: タップして接続先PCを選択  ▾"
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
        HostStore.migrateLegacyPrefs(prefs)
        hostSelectorBtn.text = "PC: 自動検索中..."
        statusText.text = "PCを自動検索中..."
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

            if (found.isEmpty()) {
                updateHostSelectorUi(connected = false)
                showOnboardingCard(true)
                statusText.text = "未接続 — PCで Kokage Desk Host を起動して「カメラでQRコードを読み取ってペアリング」を押してください"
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
                statusText.text = "未ペアリングのPC (${only.name}) を検出しました — カメラでQRコードを読み取ってペアリングしてください"
            } else {
                statusText.text = "${found.size}台のPCを検出しました — ペアリングしたいPC画面のQRコードを読み取ってください"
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

        statusText.text = "${host.name} に接続中..."
        scope.launch {
            try {
                val (res, st) = withContext(Dispatchers.IO) {
                    val s = KokageProtocol.fetchSources(host.ip, host.port, token)
                    val d = try {
                        KokageProtocol.fetchDisplayState(host.ip, host.port, token)
                    } catch (_: Exception) {
                        null
                    }
                    s to d
                }
                HostStore.upsertHost(prefs, host, token, setAsLast = true)
                lastMonitors = res.monitors
                lastSources = res
                lastConnectedIp = host.ip
                showOnboardingCard(false)
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, currentHostKey(), res)
                if (st != null) {
                    lastDisplayState = st
                    updateDisplayControlUi(st)
                }
                renderSources(host.ip, res)
                updateBulkMonitorButton()
                updateHostSelectorUi(connected = true)
                val modeStr = if (st?.arOnlyMode == true) "AR専用" else "通常"
                statusText.text = "接続中 (${host.name} | ${host.via} | $modeStr) | モニター ${res.monitors.size}台 / ウィンドウ ${res.windows.size}個"
            } catch (_: SecurityException) {
                HostStore.clearToken(prefs, host)
                updateHostSelectorUi(connected = false)
                promptForPin(host)
            } catch (e: Exception) {
                updateHostSelectorUi(connected = false)
                if (lastMonitors.isEmpty()) showOnboardingCard(true)
                statusText.text = "接続エラー (${host.name}): ${e.message}"
            }
        }
    }

    private fun showHostPickerDialog(autoRescan: Boolean = false) {
        if (autoRescan) {
            statusText.text = "PCを再スキャン中..."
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
            val badge = when {
                isCur -> "接続中 • ${h.via}"
                paired -> "ペアリング済 • ${h.via}"
                else -> "未ペアリング • ${h.via}"
            }
            entries.add("${h.name}  [$badge]" to { connectToHost(h) })
        }
        for (sh in offlineSaved) {
            entries.add("${sh.name}  [保存済 • 応答確認]" to {
                scope.launch {
                    statusText.text = "${sh.name} に接続を試行中..."
                    val probed = HostDiscovery.probeSavedHostFast(sh, 1000)
                    if (probed != null) {
                        connectToHost(probed)
                    } else {
                        statusText.text = "${sh.name} に接続できませんでした"
                    }
                }
            })
        }

        val builder = AlertDialog.Builder(this)
            .setTitle("接続先PCを選択")
            .setNeutralButton("再スキャン") { _, _ -> showHostPickerDialog(autoRescan = true) }
            .setNegativeButton("IP手動追加...") { _, _ -> promptManualIpDialog() }
            .setPositiveButton("閉じる", null)

        if (entries.isEmpty()) {
            builder.setMessage("同一ネットワーク上に Kokage Desk Host が見つかりませんでした。\nPC側でホストを起動するか、「IP手動追加...」で接続してください。")
        } else {
            builder.setItems(entries.map { it.first }.toTypedArray()) { _, idx ->
                entries[idx].second.invoke()
            }
        }
        builder.show()
    }

    private fun promptManualIpDialog() {
        val ipInput = EditText(this).apply {
            hint = "例: 192.168.x.x または Tailscale IP"
            inputType = InputType.TYPE_CLASS_TEXT
        }
        AlertDialog.Builder(this)
            .setTitle("IPアドレスでPCを追加")
            .setMessage("自動検出できない別サブネットやTailscale上のPC IPを入力してください。")
            .setView(ipInput)
            .setPositiveButton("接続") { _, _ ->
                val ip = ipInput.text.toString().trim()
                if (ip.isEmpty()) return@setPositiveButton
                statusText.text = "$ip を確認中..."
                scope.launch {
                    val info = withContext(Dispatchers.IO) {
                        KokageProtocol.fetchHostInfo(ip, KokageProtocol.DEFAULT_TCP_PORT, 2500)
                    }
                    if (info != null) {
                        connectToHost(info)
                    } else {
                        statusText.text = "$ip から応答がありませんでした"
                    }
                }
            }
            .setNegativeButton("キャンセル", null)
            .show()
    }

    private fun promptForPin(host: DiscoveredHost) {
        val pinInput = EditText(this).apply {
            hint = "ホストの6桁PINコード"
            inputType = InputType.TYPE_CLASS_NUMBER
            filters = arrayOf(InputFilter.LengthFilter(6))
        }
        AlertDialog.Builder(this)
            .setTitle("PCとペアリング (${host.name})")
            .setMessage("PC側の Kokage Desk Host に表示されている6桁のPINを入力してください。\n(一度ペアリングすると次回から自動接続します)")
            .setView(pinInput)
            .setPositiveButton("ペアリング") { _, _ ->
                val pin = pinInput.text.toString().trim()
                scope.launch {
                    try {
                        val pr = withContext(Dispatchers.IO) {
                            KokageProtocol.pair(host.ip, host.port, pin, Build.MODEL ?: "AndroidXR")
                        }
                        val updatedHost = host.copy(
                            hostId = pr.hostId,
                            name = pr.name,
                            addresses = (listOf(host.ip) + pr.addresses).distinct(),
                        )
                        HostStore.upsertHost(prefs, updatedHost, pr.token, setAsLast = true)
                        Toast.makeText(
                    this@LauncherActivity,
                    "ペアリング完了: ${pr.name} と接続しました",
                    Toast.LENGTH_SHORT
                ).show()
                connectToHost(updatedHost)
                    } catch (e: Exception) {
                        statusText.text = "ペアリング失敗: ${e.message}"
                    }
                }
            }
            .setNegativeButton("キャンセル", null)
            .show()
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == 1001 && grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
            applyAudioToggle(AudioBridge.speakerOn, true, AudioBridge.mutePcOn)
        } else if (requestCode == 1001) {
            Toast.makeText(this, "マイク権限が許可されませんでした", Toast.LENGTH_SHORT).show()
        } else if (requestCode == 1002 && grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
            QrScannerDialog(this) { payload -> pairWithQrPayload(payload) }.show()
        } else if (requestCode == 1002) {
            Toast.makeText(this, "QR読み取りにはカメラ権限が必要です", Toast.LENGTH_SHORT).show()
        }
    }

    private fun showOnboardingCard(show: Boolean) {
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

        statusText.text = "QRコードから ${payload.name} へ接続試行中..."
        scope.launch {
            try {
                val cands = (listOf("127.0.0.1") + payload.ips).distinct()
                val reached = withContext(Dispatchers.IO) {
                    val found = ArrayList<DiscoveredHost>()
                    for (cand in cands) {
                        val info = KokageProtocol.fetchHostInfo(cand, payload.port, 900)
                        if (info != null && (payload.hostId.isEmpty() || info.hostId == payload.hostId)) {
                            found.add(info)
                        }
                    }
                    found.minByOrNull { HostDiscovery.transportRank(it) }
                }

                val targetHost = reached ?: run {
                    val fallbackIp = payload.ips.firstOrNull()
                    if (fallbackIp.isNullOrEmpty()) {
                        statusText.text = "QR内のIPへ到達できませんでした (同じWi-FiまたはUSB接続を確認してください)"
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
                    KokageProtocol.pair(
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
                if (pr.vddAvailable == false) {
                    Toast.makeText(
                        this@LauncherActivity,
                        "ペアリング完了 (仮想画面を使う場合はPC側でVDDを導入してください)",
                        Toast.LENGTH_LONG
                    ).show()
                }
                Toast.makeText(
                    this@LauncherActivity,
                    "ペアリング完了: ${pr.name} と接続しました",
                    Toast.LENGTH_SHORT
                ).show()
                connectToHost(updatedHost)
            } catch (e: Exception) {
                statusText.text = "QRペアリング失敗: ${e.message}"
            }
        }
    }

    private fun updateAudioControlUi() {
        if (!::spkBtn.isInitialized) return
        if (AudioBridge.speakerOn) {
            spkBtn.text = "PC音声: AURA再生 ON"
            spkBtn.setBackgroundColor(Color.parseColor("#0EA5E9"))
            spkBtn.setTextColor(Color.parseColor("#0B1120"))
        } else {
            spkBtn.text = "PC音声: OFF"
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
            mutePcBtn.text = "PC本体消音: ON"
            mutePcBtn.setBackgroundColor(Color.parseColor("#0284C7"))
            mutePcBtn.setTextColor(Color.WHITE)
        } else {
            mutePcBtn.text = "PC本体消音: OFF"
            mutePcBtn.setBackgroundColor(Color.parseColor("#334155"))
            mutePcBtn.setTextColor(Color.parseColor("#CBD5E1"))
        }
        if (AudioBridge.micOn) {
            micBtn.text = "AURAマイク: PC入力 ON"
            micBtn.setBackgroundColor(Color.parseColor("#10B981"))
            micBtn.setTextColor(Color.parseColor("#0B1120"))
        } else {
            micBtn.text = "AURAマイク: OFF"
            micBtn.setBackgroundColor(Color.parseColor("#334155"))
            micBtn.setTextColor(Color.WHITE)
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
            ip, KokageProtocol.DEFAULT_TCP_PORT, token, spk, mic, mutePc,
            context = this, hostId = currentHost?.hostId ?: ""
        )
    }

    private fun scheduleVirtualCountDelta(delta: Int) {
        val arOnly = lastDisplayState?.arOnlyMode == true
        val minCount = if (arOnly) 1 else 0
        val base = pendingVirtCount ?: lastDisplayState?.virtualCount ?: 1
        val next = (base + delta).coerceIn(minCount, 4)
        pendingVirtCount = next
        virtCountBtn.text = "${next}枚"
        pendingVirtCountJob?.cancel()
        pendingVirtCountJob = scope.launch {
            delay(600)
            val target = pendingVirtCount ?: return@launch
            pendingVirtCount = null
            changeVirtualCount(target)
        }
    }

    private fun startHeartbeatLoop() {
        scope.launch {
            while (isActive) {
                delay(4000)
                val h = currentHost
                val ip = h?.ip ?: lastConnectedIp
                val token = currentToken()
                if (ip.isEmpty() || token.isNullOrEmpty()) continue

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
                        updateHostSelectorUi(connected = true)
                        statusText.text = "USB有線に自動切替しました (${wired.name} | ${wired.via})"
                        continue
                    }
                }

                val pingOk = withContext(Dispatchers.IO) {
                    try {
                        KokageProtocol.pingHost(ip, h?.port ?: KokageProtocol.DEFAULT_TCP_PORT, token)
                        true
                    } catch (_: Exception) {
                        false
                    }
                }
                if (!pingOk && h != null) {
                    val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == h.hostId }
                    if (saved != null) {
                        val fallback = withContext(Dispatchers.IO) {
                            HostDiscovery.probeSavedHostFast(saved, 700)
                        }
                        if (fallback != null && fallback.ip != ip) {
                            HostStore.upsertHost(prefs, fallback, token, setAsLast = true)
                            currentHost = fallback
                            lastConnectedIp = fallback.ip
                            StreamWindowRegistry.notifyTransportChanged(currentHostKey(), fallback.ip, token, fallback.isUsbWired)
                            if (AudioBridge.speakerOn || AudioBridge.micOn) {
                                AudioBridge.notifyTransportSwitched(fallback.ip, token, this@LauncherActivity, fallback.hostId)
                            }
                            updateHostSelectorUi(connected = true)
                            statusText.text = "接続経路を切替しました (${fallback.name} | ${fallback.via})"
                        }
                    }
                }
            }
        }
    }

    private fun formatBoostLabel(db: Int): String = if (db <= 0) "音量: 標準" else "音量: +${db}dB"

    private fun formatBitrateLabel(mbps: Int): String = if (mbps >= 150) {
        "画質: ${mbps} Mbps (USB推奨)"
    } else {
        "画質: $mbps Mbps"
    }

    private fun formatCodecLabel(codec: String): String = when (codec) {
        "hevc10" -> "コーデック: HEVC 10bit"
        "hevc" -> "コーデック: HEVC 8bit"
        else -> "コーデック: H264"
    }

    private fun updateDisplayControlUi(st: DisplayState) {
        if (st.arOnlyMode) {
            modeBtn.text = "表示モード: AR専用 (物理消灯中)"
            modeBtn.setBackgroundColor(Color.parseColor("#7C3AED"))
            modeBtn.setTextColor(Color.WHITE)
        } else {
            modeBtn.text = "表示モード: 物理＋仮想 (通常)"
            modeBtn.setBackgroundColor(Color.parseColor("#334155"))
            modeBtn.setTextColor(Color.WHITE)
        }
        virtCountBtn.text = "${st.virtualCount}枚"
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

        isBusyTopology = true
        statusText.text = if (targetArOnly) {
            "AR専用モードへ切替中 (物理モニター消灯・仮想画面準備)..."
        } else {
            "通常モードへ復元中 (物理モニター再点灯)..."
        }
        scope.launch {
            try {
                val oldPhysicalIds = lastMonitors.filter { !it.isVirtual }.map { it.id }
                val st = withContext(Dispatchers.IO) {
                    KokageProtocol.setDisplayMode(ip, KokageProtocol.DEFAULT_TCP_PORT, token, targetArOnly, targetVirtCount)
                }
                lastDisplayState = st
                updateDisplayControlUi(st)
                if (targetArOnly) {
                    for (pid in oldPhysicalIds) {
                        StreamWindowRegistry.close(this@LauncherActivity, StreamWindowRegistry.buildUri(ip, "monitor", pid))
                    }
                    if (!AudioBridge.speakerOn) {
                        AudioBridge.updateConfig(
                            ip, KokageProtocol.DEFAULT_TCP_PORT, token, true, AudioBridge.micOn, true,
                            context = this@LauncherActivity, hostId = currentHost?.hostId ?: ""
                        )
                    }
                }
                val res = withContext(Dispatchers.IO) {
                    KokageProtocol.fetchSources(ip, KokageProtocol.DEFAULT_TCP_PORT, token)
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
                statusText.text = if (st.arOnlyMode) {
                    "AR専用モード稼働中 ($ip) | 仮想 ${st.virtualCount}枚 (15秒無通信/Ctrl+Alt+Shift+Rで自動復元)"
                } else {
                    "通常モード稼働中 ($ip) | 物理 ${st.physicalActiveCount}台 + 仮想 ${st.virtualCount}台"
                }
            } catch (e: Exception) {
                statusText.text = "モード切替エラー: ${e.message}"
            } finally {
                isBusyTopology = false
            }
        }
    }

    private fun promptVirtualCount() {
        val options = arrayOf("0枚 (仮想なし)", "1枚", "2枚", "3枚", "4枚")
        AlertDialog.Builder(this)
            .setTitle("仮想モニター枚数")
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
        statusText.text = "仮想モニター数を ${count}枚 に変更中..."
        scope.launch {
            try {
                val oldMonitors = lastMonitors
                val st = withContext(Dispatchers.IO) {
                    KokageProtocol.setVirtualCount(ip, KokageProtocol.DEFAULT_TCP_PORT, token, count)
                }
                lastDisplayState = st
                updateDisplayControlUi(st)
                val res = withContext(Dispatchers.IO) {
                    KokageProtocol.fetchSources(ip, KokageProtocol.DEFAULT_TCP_PORT, token)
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
                statusText.text = "接続中 ($ip) | モニター ${res.monitors.size}台 / ウィンドウ ${res.windows.size}個"
            } catch (e: Exception) {
                statusText.text = "仮想画面数変更エラー: ${e.message}"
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
        val presets = listOf(
            DisplayModeOption(1600, 1000, 72, "1600 x 1000 @ 72Hz / 100% (AURA最適 16:10 等倍くっきり)", 100),
            DisplayModeOption(1600, 900, 72, "1600 x 900 @ 72Hz / 100% (AURA最適 16:9 等倍くっきり)", 100),
            DisplayModeOption(1280, 800, 72, "1280 x 800 @ 72Hz / 100% (AURAマルチ画面・軽量等倍)", 100),
            DisplayModeOption(2560, 1600, 72, "2560 x 1600 @ 72Hz / 200% (AURA超解像HiDPI・実質4:4:4)", 200),
            DisplayModeOption(1920, 1200, 72, "1920 x 1200 @ 72Hz / 100% (AURAネイティブ 16:10)", 100),
            DisplayModeOption(1920, 1080, 72, "1920 x 1080 @ 72Hz / 100% (FHD 72fps)", 100),
            DisplayModeOption(2560, 1440, 72, "2560 x 1440 @ 72Hz / 100% (WQHD 72fps 等倍・ゲーム最適)", 100),
            DisplayModeOption(2560, 1440, 72, "2560 x 1440 @ 72Hz / 125% (WQHD 72fps)", 125),
            DisplayModeOption(2880, 1920, 60, "2880 x 1920 @ 60Hz / 150% (3K 3:2)", 150),
        )
        AlertDialog.Builder(this)
            .setTitle("仮想画面 解像度変更 ($titleLabel)")
            .setItems(presets.map { it.label }.toTypedArray()) { _, idx ->
                val opt = presets[idx]
                statusText.text = "$titleLabel を ${opt.width}x${opt.height}@${opt.hz}Hz へ変更中..."
                scope.launch {
                    try {
                        var lastSt: DisplayState? = null
                        withContext(Dispatchers.IO) {
                            for (m in targets) {
                                lastSt = KokageProtocol.setMonitorResolution(
                                    ip, KokageProtocol.DEFAULT_TCP_PORT, token,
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
                        statusText.text = "解像度変更エラー: ${e.message}"
                    }
                }
            }
            .show()
    }

    private fun promptVirtualDpi(ip: String, monitor: MonitorItem) {
        val token = currentToken() ?: return
        val options = listOf(
            100 to "100% (等倍・ゲーム最適)",
            125 to "125%",
            150 to "150%",
            175 to "175%",
            200 to "200% (HiDPI くっきり)",
        )
        AlertDialog.Builder(this)
            .setTitle("表示スケール / DPI (${monitor.id})")
            .setItems(options.map { it.second }.toTypedArray()) { _, idx ->
                val selectedDpi = options[idx].first
                statusText.text = "${monitor.id} の表示スケールを ${selectedDpi}% へ変更中..."
                scope.launch {
                    try {
                        val st = withContext(Dispatchers.IO) {
                            KokageProtocol.setMonitorDpi(
                                ip, KokageProtocol.DEFAULT_TCP_PORT, token,
                                monitor.id, selectedDpi
                            )
                        }
                        lastDisplayState = st
                        updateDisplayControlUi(st)
                        refreshOrAutoConnect()
                    } catch (e: Exception) {
                        statusText.text = "DPI変更エラー: ${e.message}"
                    }
                }
            }
            .show()
    }

    private fun triggerFitMonitorWindows(ip: String, monitor: MonitorItem) {
        val token = currentToken() ?: return
        scope.launch {
            try {
                val res = withContext(Dispatchers.IO) {
                    KokageProtocol.fitMonitorWindows(
                        ip, KokageProtocol.DEFAULT_TCP_PORT, token, monitor.id
                    )
                }
                val msg = if (res.fittedCount > 0) {
                    val names = res.titles.take(2).joinToString(", ")
                    if (names.isNotEmpty()) {
                        "${monitor.id}: ${res.fittedCount}個のウィンドウを画面枠に収めました ($names)"
                    } else {
                        "${monitor.id}: ${res.fittedCount}個のウィンドウを画面枠に収めました"
                    }
                } else {
                    "${monitor.id}: はみ出しているウィンドウはありません"
                }
                statusText.text = msg
                Toast.makeText(this@LauncherActivity, msg, Toast.LENGTH_SHORT).show()
            } catch (e: Exception) {
                val err = "ウィンドウ枠合わせエラー: ${e.message}"
                statusText.text = err
                Toast.makeText(this@LauncherActivity, err, Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun startThumbnailLoop() {
        scope.launch {
            while (isActive) {
                delay(3000)
                if (!isActivityVisible) continue
                val ip = lastConnectedIp
                val mons = lastMonitors
                val token = currentToken()
                if (ip.isEmpty() || token.isNullOrEmpty() || mons.isEmpty()) continue

                val fetched = withContext(Dispatchers.IO) {
                    val map = HashMap<String, Bitmap>()
                    for (m in mons) {
                        val bytes = KokageProtocol.fetchMonitorThumbnail(
                            ip, KokageProtocol.DEFAULT_TCP_PORT, token, m.id, 256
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

        val statsSuffix = if (liveAct != null) " • ${liveAct.latestStatsLine}" else if (isOpen) " • 起動中" else ""
        gearHeaderTitle.text = "${monitor.id} (${monitor.width}x${monitor.height})$statsSuffix"
        gearListContainer.removeAllViews()

        val touchOn = liveAct?.isTouchEnabled() ?: MonitorControlPrefs.isTouchEnabled(this, "monitor", monitor.id)
        val preferTouch = liveAct?.isPreferTouchModeNow() ?: MonitorControlPrefs.isPreferTouchMode(this, "monitor", monitor.id)
        val aspectLocked = liveAct?.isAspectLockedNow() ?: MonitorControlPrefs.isAspectLocked(this, "monitor", monitor.id)
        val rightArmed = liveAct?.isRightClickArmedNow() ?: false

        addGearFullRow(
            if (isOpen) "表示: ON (閉じる)" else "表示: OFF (開く)",
            if (isOpen) "#0284C7" else "#334155"
        ) {
            if (ip.isNotEmpty()) {
                toggleStreamWindow(ip, "monitor", monitor.id, monitor.name, monitor.width, monitor.height)
            }
        }

        if (monitor.isVirtual && ip.isNotEmpty()) {
            addGearFullRow("解像度: ${monitor.width}x${monitor.height}@${monitor.refreshHz}Hz ▾", "#1E293B") {
                promptVirtualResolution(ip, monitor)
            }
            addGearFullRow("スケール(DPI): ${monitor.dpiPercent}% ▾", "#1E293B") {
                promptVirtualDpi(ip, monitor)
            }
        }

        if (ip.isNotEmpty()) {
            addGearFullRow("はみ出しウィンドウを枠に収める", "#1E293B") {
                triggerFitMonitorWindows(ip, monitor)
            }
        }

        addGearFullRow(
            if (aspectLocked) "アスペクト比固定: ON" else "アスペクト比固定: OFF",
            if (aspectLocked) "#0D9488" else "#334155"
        ) {
            val next = !aspectLocked
            MonitorControlPrefs.setAspectLocked(this, "monitor", monitor.id, next)
            liveAct?.setAspectLockedFromControl(next) ?: rebuildGearMenuRows(monitor)
        }

        addGearFullRow(
            if (preferTouch) "入力モード: タッチ" else "入力モード: マウス",
            if (preferTouch) "#0D9488" else "#475569"
        ) {
            val next = !preferTouch
            MonitorControlPrefs.setPreferTouchMode(this, "monitor", monitor.id, next)
            liveAct?.setPreferTouchModeFromControl(next) ?: rebuildGearMenuRows(monitor)
        }

        addGearFullRow(
            if (touchOn) "画面操作: ON (操作可)" else "画面操作: OFF (閲覧のみ)",
            if (touchOn) "#0284C7" else "#334155"
        ) {
            val next = !touchOn
            MonitorControlPrefs.setTouchEnabled(this, "monitor", monitor.id, next)
            liveAct?.setTouchEnabledFromControl(next) ?: rebuildGearMenuRows(monitor)
        }

        addGearMultiRow(
            listOf(
                Triple(
                    if (rightArmed) "右クリック: 予約中" else "右クリック予約",
                    if (rightArmed) "#D97706" else "#334155"
                ) {
                    if (liveAct == null) {
                        Toast.makeText(this, "先にこのモニターを表示 ON にしてください", Toast.LENGTH_SHORT).show()
                    } else {
                        liveAct.setRightClickArmedFromControl(!rightArmed)
                    }
                },
                Triple("等倍 1:1 サイズ", "#334155") {
                    if (liveAct == null) {
                        Toast.makeText(this, "先にこのモニターを表示 ON にしてください", Toast.LENGTH_SHORT).show()
                    } else {
                        liveAct.applyNative1To1FromControl()
                    }
                }
            )
        )

        addGearMultiRow(
            listOf(
                Triple("ソフトKB", "#334155") {
                    if (liveAct == null) {
                        Toast.makeText(this, "先にこのモニターを表示 ON にしてください", Toast.LENGTH_SHORT).show()
                    } else {
                        liveAct.openSoftKeyboardFromControl()
                    }
                },
                Triple("クリップボード", "#334155") {
                    showClipboardDialog()
                },
                Triple("再同期", "#334155") {
                    if (liveAct == null) {
                        Toast.makeText(this, "先にこのモニターを表示 ON にしてください", Toast.LENGTH_SHORT).show()
                    } else {
                        liveAct.requestIdrFromControl()
                    }
                }
            )
        )
    }

    private fun showClipboardDialog() {
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty()) {
            Toast.makeText(this, "先にPCへ接続してください", Toast.LENGTH_SHORT).show()
            return
        }
        val options = arrayOf("AURA → PC へ貼り付け (Ctrl+V)", "PC → AURA へコピー取得")
        AlertDialog.Builder(this)
            .setTitle("双方向クリップボード同期")
            .setItems(options) { _, which ->
                val cm = getSystemService(CLIPBOARD_SERVICE) as? ClipboardManager
                if (which == 0) {
                    val clipText = cm?.primaryClip?.getItemAt(0)?.coerceToText(this)?.toString()
                    if (clipText.isNullOrEmpty()) {
                        Toast.makeText(this, "AURA側のクリップボードが空です", Toast.LENGTH_SHORT).show()
                    } else {
                        scope.launch(Dispatchers.IO) {
                            val ok = try {
                                KokageProtocol.pushHostClipboard(ip, KokageProtocol.DEFAULT_TCP_PORT, token, clipText, paste = true)
                            } catch (_: Exception) { false }
                            withContext(Dispatchers.Main) {
                                Toast.makeText(this@LauncherActivity, if (ok) "PCへ貼り付けました" else "PCへの送信に失敗しました", Toast.LENGTH_SHORT).show()
                            }
                        }
                    }
                } else {
                    scope.launch(Dispatchers.IO) {
                        val txt = try {
                            KokageProtocol.fetchHostClipboard(ip, KokageProtocol.DEFAULT_TCP_PORT, token)
                        } catch (_: Exception) { null }
                        withContext(Dispatchers.Main) {
                            if (txt == null) {
                                Toast.makeText(this@LauncherActivity, "PCからの取得に失敗しました", Toast.LENGTH_SHORT).show()
                            } else {
                                cm?.setPrimaryClip(ClipData.newPlainText("Kokage Desk", txt))
                                Toast.makeText(this@LauncherActivity, "AURAへコピーしました (${txt.length}文字)", Toast.LENGTH_SHORT).show()
                            }
                        }
                    }
                }
            }
            .show()
    }

    private fun showAppWindowSettingsDialog(w: WindowItem) {
        val uri = StreamWindowRegistry.buildUri(currentHostKey(), "window", w.id)
        val liveAct = StreamWindowRegistry.getActivity(uri)
        val touchOn = liveAct?.isTouchEnabled() ?: MonitorControlPrefs.isTouchEnabled(this, "window", w.id)
        val preferTouch = liveAct?.isPreferTouchModeNow() ?: MonitorControlPrefs.isPreferTouchMode(this, "window", w.id)
        val aspectLocked = liveAct?.isAspectLockedNow() ?: MonitorControlPrefs.isAspectLocked(this, "window", w.id)
        val items = arrayOf(
            "アスペクト比固定: ${if (aspectLocked) "ON" else "OFF"}",
            "入力モード切替 (現在: ${if (preferTouch) "タッチ" else "マウス"})",
            "画面操作: ${if (touchOn) "ON" else "OFF"}",
            "等倍 1:1 サイズ",
            "映像再同期"
        )
        AlertDialog.Builder(this)
            .setTitle("${w.title} 設定")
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

        appWindowsToggleBtn.text = "個別アプリウィンドウ (${res.windows.size}) " + if (isAppWindowsExpanded) "▴" else "▾"

        sourcesContainer.removeAllViews()
        for (w in res.windows) {
            val uri = StreamWindowRegistry.buildUri(hostKey, "window", w.id)
            val isOpen = StreamWindowRegistry.isOpen(this, uri)
            addSourceCard(
                title = w.title,
                sub = w.process,
                isOpen = isOpen,
                extraBtnLabel = "設定",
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

        val btnToggle = if (isOpen) {
            makeButton("表示中 ON", "#0EA5E9", Color.parseColor("#0B1120")) { onClick() }
        } else {
            makeButton("表示 OFF", "#334155", Color.parseColor("#E2E8F0")) { onClick() }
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
        val ip = currentHost?.ip ?: lastConnectedIp
        if (areAllMonitorsOpen(ip)) {
            btnAllMons.text = "全モニターを閉じる"
            btnAllMons.setBackgroundColor(Color.parseColor("#0284C7"))
            btnAllMons.setTextColor(Color.WHITE)
        } else {
            btnAllMons.text = "全モニターを一括展開"
            btnAllMons.setBackgroundColor(Color.parseColor("#0EA5E9"))
            btnAllMons.setTextColor(Color.parseColor("#0B1120"))
        }
    }

    private fun toggleAllMonitors() {
        val ip = currentHost?.ip ?: lastConnectedIp
        if (lastMonitors.isEmpty() || ip.isEmpty()) {
            Toast.makeText(this, "先にホストへ接続してモニター一覧を取得してください", Toast.LENGTH_SHORT).show()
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
        val uri = StreamWindowRegistry.buildUri(currentHostKey(), type, id)
        if (StreamWindowRegistry.isOpen(this, uri)) {
            StreamWindowRegistry.close(this, uri)
        } else {
            openStreamWindow(ip, type, id, label, srcW, srcH)
        }
        refreshToggleStates()
    }

    private fun clampNativeBounds(srcW: Int, srcH: Int): Pair<Int, Int> {
        var w = srcW.coerceAtLeast(800)
        var h = srcH.coerceAtLeast(480)
        val maxW = 3408
        val maxH = 2396
        if (w > maxW || h > maxH) {
            val scale = minOf(maxW.toFloat() / w.toFloat(), maxH.toFloat() / h.toFloat())
            w = (w * scale).toInt().coerceAtLeast(800)
            h = (h * scale).toInt().coerceAtLeast(480)
        }
        return w to h
    }

    private fun openStreamWindow(ip: String, type: String, id: String, label: String, srcW: Int, srcH: Int) {
        val token = currentToken() ?: return
        val uri = StreamWindowRegistry.buildUri(currentHostKey(), type, id)
        if (StreamWindowRegistry.isOpen(this, uri)) return
        val (boundW, boundH) = clampNativeBounds(srcW, srcH)
        val intent = Intent(this, StreamWindowActivity::class.java).apply {
            data = uri
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            putExtra("ip", ip)
            putExtra("hostId", currentHost?.hostId ?: "")
            putExtra("isUsbWired", currentHost?.isUsbWired == true || ip == "127.0.0.1")
            putExtra("port", KokageProtocol.DEFAULT_TCP_PORT)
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
        StreamWindowRegistry.markLaunching(uri)
        startActivity(intent, opts.toBundle())
    }
}
