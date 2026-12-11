package com.k_root.kokage_desk

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.graphics.Typeface
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.text.InputFilter
import android.text.InputType
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.EditText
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

class LauncherActivity : AppCompatActivity() {

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private lateinit var prefs: android.content.SharedPreferences

    private lateinit var hostInput: EditText
    private lateinit var statusText: TextView
    private lateinit var displayCanvas: DisplayCanvasView
    private lateinit var appWindowsToggleBtn: Button
    private lateinit var appWindowsScroll: ScrollView
    private lateinit var sourcesContainer: LinearLayout
    private lateinit var bitrateBtn: Button
    private lateinit var codecBtn: Button
    private lateinit var btnAllMons: Button
    private lateinit var modeBtn: Button
    private lateinit var virtCountBtn: Button
    private lateinit var spkBtn: Button
    private lateinit var mutePcBtn: Button
    private lateinit var micBtn: Button

    private var selectedBitrateMbps = 50
    private var selectedFps = 60
    private var selectedCodec = "h264"
    private var lastMonitors: List<MonitorItem> = emptyList()
    private var lastSources: SourcesResult? = null
    private var lastConnectedIp: String = ""
    private var lastDisplayState: DisplayState? = null
    private var isBusyTopology = false
    private var isAppWindowsExpanded = false
    private var isActivityVisible = false
    private var pendingVirtCount: Int? = null
    private var pendingVirtCountJob: Job? = null

    private val registryListener: () -> Unit = {
        refreshToggleStates()
    }
    private val audioListener: () -> Unit = {
        updateAudioControlUi()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences("kokage_desk_prefs", MODE_PRIVATE)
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

        // Connection bar
        val connRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(12), 0, dp(8))
        }
        hostInput = EditText(this).apply {
            hint = "ホストIP (例: 198.51.100.10)"
            setText(prefs.getString("last_ip", "198.51.100.10"))
            setTextColor(Color.WHITE)
            setHintTextColor(Color.parseColor("#64748B"))
            setBackgroundColor(Color.parseColor("#1E293B"))
            setPadding(dp(12), dp(8), dp(12), dp(8))
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val btnScan = makeButton("自動検索", "#334155") { autoDiscoverAndLoad() }
        val btnConnect = makeButton("接続 / 更新", "#0284C7") { connectAndLoadSources() }
        connRow.addView(hostInput)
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
        bitrateBtn = makeButton("画質: 50 Mbps", "#1E293B") {
            selectedBitrateMbps = when (selectedBitrateMbps) {
                30 -> 50
                50 -> 80
                80 -> 120
                else -> 30
            }
            bitrateBtn.text = "画質: $selectedBitrateMbps Mbps"
        }
        codecBtn = makeButton("コーデック: H264", "#1E293B") {
            selectedCodec = if (selectedCodec == "h264") "hevc" else "h264"
            codecBtn.text = "コーデック: ${selectedCodec.uppercase()}"
        }
        audioRow.addView(spkBtn)
        audioRow.addView(spacer(6))
        audioRow.addView(mutePcBtn)
        audioRow.addView(spacer(6))
        audioRow.addView(micBtn)
        audioRow.addView(spacer(10))
        audioRow.addView(bitrateBtn)
        audioRow.addView(spacer(6))
        audioRow.addView(codecBtn)
        root.addView(audioRow)

        statusText = TextView(this).apply {
            text = "ホストを検索中..."
            textSize = 13f
            setTextColor(Color.parseColor("#38BDF8"))
            setPadding(0, 0, 0, dp(8))
        }
        root.addView(statusText)

        // Main Centerpiece: 2D Spatial Display Topology Canvas
        displayCanvas = DisplayCanvasView(this).apply {
            minimumHeight = dp(260)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f
            )
            onMonitorTap = { m ->
                val ip = if (lastConnectedIp.isNotEmpty()) lastConnectedIp else hostInput.text.toString().trim()
                if (ip.isNotEmpty()) {
                    toggleStreamWindow(ip, "monitor", m.id, m.name, m.width, m.height)
                }
            }
            onVirtualMonitorLongPress = { m ->
                val ip = if (lastConnectedIp.isNotEmpty()) lastConnectedIp else hostInput.text.toString().trim()
                if (ip.isNotEmpty() && m.isVirtual) {
                    promptVirtualResolution(ip, m)
                }
            }
        }
        root.addView(displayCanvas)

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

    private fun autoDiscoverAndLoad() {
        statusText.text = "LAN内の Kokage Desk Host を検索中..."
        scope.launch {
            val hosts = withContext(Dispatchers.IO) { KokageProtocol.discoverHosts(1500) }
            if (hosts.isNotEmpty()) {
                val h = hosts.first()
                hostInput.setText(h.ip)
                prefs.edit().putString("last_ip", h.ip).apply()
                statusText.text = "ホスト検出: ${h.name} (${h.ip}:${h.port})"
            } else {
                statusText.text = "自動検出なし。入力済みIP (${hostInput.text}) に接続します..."
            }
            connectAndLoadSources()
        }
    }

    private fun connectAndLoadSources() {
        val ip = hostInput.text.toString().trim()
        if (ip.isEmpty()) return
        prefs.edit().putString("last_ip", ip).apply()
        val token = prefs.getString("token_$ip", null)
        if (token.isNullOrEmpty()) {
            promptForPin(ip)
            return
        }

        statusText.text = "$ip から画面一覧を取得中..."
        scope.launch {
            try {
                val (res, st) = withContext(Dispatchers.IO) {
                    val s = KokageProtocol.fetchSources(ip, KokageProtocol.DEFAULT_TCP_PORT, token)
                    val d = try {
                        KokageProtocol.fetchDisplayState(ip, KokageProtocol.DEFAULT_TCP_PORT, token)
                    } catch (_: Exception) {
                        null
                    }
                    s to d
                }
                lastMonitors = res.monitors
                lastSources = res
                lastConnectedIp = ip
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, ip, res)
                if (st != null) {
                    lastDisplayState = st
                    updateDisplayControlUi(st)
                }
                renderSources(ip, res)
                updateBulkMonitorButton()
                val modeStr = if (st?.arOnlyMode == true) "AR専用" else "通常"
                statusText.text = "接続中 ($ip | $modeStr) | モニター ${res.monitors.size}台 / ウィンドウ ${res.windows.size}個"
            } catch (_: SecurityException) {
                prefs.edit().remove("token_$ip").apply()
                promptForPin(ip)
            } catch (e: Exception) {
                statusText.text = "接続エラー ($ip): ${e.message}"
            }
        }
    }

    private fun promptForPin(ip: String) {
        val pinInput = EditText(this).apply {
            hint = "ホストの6桁PINコード"
            inputType = InputType.TYPE_CLASS_NUMBER
            filters = arrayOf(InputFilter.LengthFilter(6))
        }
        AlertDialog.Builder(this)
            .setTitle("ホストとペアリング ($ip)")
            .setMessage("PC側の Kokage Desk Host に表示されている6桁のPINを入力してください。")
            .setView(pinInput)
            .setPositiveButton("ペアリング") { _, _ ->
                val pin = pinInput.text.toString().trim()
                scope.launch {
                    try {
                        val tok = withContext(Dispatchers.IO) {
                            KokageProtocol.pair(ip, KokageProtocol.DEFAULT_TCP_PORT, pin, Build.MODEL ?: "AndroidXR")
                        }
                        prefs.edit().putString("token_$ip", tok).apply()
                        connectAndLoadSources()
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

    private fun applyAudioToggle(spk: Boolean, mic: Boolean, mutePc: Boolean) {
        val ip = if (lastConnectedIp.isNotEmpty()) lastConnectedIp else hostInput.text.toString().trim()
        val token = prefs.getString("token_$ip", null) ?: ""
        AudioBridge.updateConfig(ip, KokageProtocol.DEFAULT_TCP_PORT, token, spk, mic, mutePc)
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
                delay(5000)
                val ip = if (lastConnectedIp.isNotEmpty()) lastConnectedIp else hostInput.text.toString().trim()
                val token = if (ip.isNotEmpty()) prefs.getString("token_$ip", null) else null
                if (!token.isNullOrEmpty()) {
                    withContext(Dispatchers.IO) {
                        try {
                            KokageProtocol.pingHost(ip, KokageProtocol.DEFAULT_TCP_PORT, token)
                        } catch (_: Exception) {
                        }
                    }
                }
            }
        }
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
        val ip = if (lastConnectedIp.isNotEmpty()) lastConnectedIp else hostInput.text.toString().trim()
        val token = prefs.getString("token_$ip", null) ?: return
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
                        AudioBridge.updateConfig(ip, KokageProtocol.DEFAULT_TCP_PORT, token, true, AudioBridge.micOn, true)
                    }
                }
                val res = withContext(Dispatchers.IO) {
                    KokageProtocol.fetchSources(ip, KokageProtocol.DEFAULT_TCP_PORT, token)
                }
                lastMonitors = res.monitors
                lastSources = res
                lastConnectedIp = ip
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, ip, res)
                if (targetArOnly) {
                    for (m in res.monitors.filter { it.isVirtual }) {
                        val uri = StreamWindowRegistry.buildUri(ip, "monitor", m.id)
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
        val ip = if (lastConnectedIp.isNotEmpty()) lastConnectedIp else hostInput.text.toString().trim()
        val token = prefs.getString("token_$ip", null) ?: return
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
                StreamWindowRegistry.reconcileWithSources(this@LauncherActivity, ip, res)
                val activeIds = res.monitors.map { it.id }.toSet()
                for (prevM in oldMonitors) {
                    if (prevM.id !in activeIds) {
                        StreamWindowRegistry.close(this@LauncherActivity, StreamWindowRegistry.buildUri(ip, "monitor", prevM.id))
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
        val token = prefs.getString("token_$ip", null) ?: return
        val presets = listOf(
            DisplayModeOption(2560, 1440, 60, "2560 x 1440 @ 60 Hz (WQHD)"),
            DisplayModeOption(2560, 1440, 72, "2560 x 1440 @ 72 Hz (WQHD 72fps)"),
            DisplayModeOption(1920, 1080, 60, "1920 x 1080 @ 60 Hz (FHD)"),
            DisplayModeOption(1920, 1080, 72, "1920 x 1080 @ 72 Hz (FHD 72fps)"),
            DisplayModeOption(1920, 1200, 72, "1920 x 1200 @ 72 Hz (16:10 72fps)"),
            DisplayModeOption(2880, 1920, 60, "2880 x 1920 @ 60 Hz (3K 3:2)"),
            DisplayModeOption(2880, 1920, 72, "2880 x 1920 @ 72 Hz (3K 3:2 72fps)"),
        )
        AlertDialog.Builder(this)
            .setTitle("仮想画面 解像度変更 (${monitor.id})")
            .setItems(presets.map { it.label }.toTypedArray()) { _, idx ->
                val opt = presets[idx]
                statusText.text = "${monitor.id} を ${opt.width}x${opt.height}@${opt.hz}Hz へ変更中..."
                scope.launch {
                    try {
                        val st = withContext(Dispatchers.IO) {
                            KokageProtocol.setMonitorResolution(
                                ip, KokageProtocol.DEFAULT_TCP_PORT, token,
                                monitor.id, opt.width, opt.height, opt.hz
                            )
                        }
                        if (opt.hz == 72) {
                            selectedFps = 72
                        } else {
                            selectedFps = 60
                        }
                        lastDisplayState = st
                        updateDisplayControlUi(st)
                        connectAndLoadSources()
                    } catch (e: Exception) {
                        statusText.text = "解像度変更エラー: ${e.message}"
                    }
                }
            }
            .show()
    }

    private fun startThumbnailLoop() {
        scope.launch {
            while (isActive) {
                delay(800)
                if (!isActivityVisible) continue
                val ip = lastConnectedIp
                val mons = lastMonitors
                val token = if (ip.isNotEmpty()) prefs.getString("token_$ip", null) else null
                if (ip.isEmpty() || token.isNullOrEmpty() || mons.isEmpty()) continue

                val fetched = withContext(Dispatchers.IO) {
                    val map = HashMap<String, Bitmap>()
                    for (m in mons) {
                        val bytes = KokageProtocol.fetchMonitorThumbnail(
                            ip, KokageProtocol.DEFAULT_TCP_PORT, token, m.id, 384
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

    private fun refreshToggleStates() {
        val src = lastSources ?: return
        if (lastConnectedIp.isEmpty()) return
        renderSources(lastConnectedIp, src)
        updateBulkMonitorButton()
    }

    private fun renderSources(ip: String, res: SourcesResult) {
        val openMonIds = res.monitors
            .filter { StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(ip, "monitor", it.id)) }
            .map { it.id }
            .toSet()
        displayCanvas.setState(res.monitors, openMonIds)

        appWindowsToggleBtn.text = "個別アプリウィンドウ (${res.windows.size}) " + if (isAppWindowsExpanded) "▴" else "▾"

        sourcesContainer.removeAllViews()
        for (w in res.windows) {
            val uri = StreamWindowRegistry.buildUri(ip, "window", w.id)
            val isOpen = StreamWindowRegistry.isOpen(this, uri)
            addSourceCard(
                title = w.title,
                sub = w.process,
                isOpen = isOpen,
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
        return lastMonitors.all { m ->
            StreamWindowRegistry.isOpen(this, StreamWindowRegistry.buildUri(ip, "monitor", m.id))
        }
    }

    private fun updateBulkMonitorButton() {
        val ip = if (lastConnectedIp.isNotEmpty()) lastConnectedIp else hostInput.text.toString().trim()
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
        val ip = if (lastConnectedIp.isNotEmpty()) lastConnectedIp else hostInput.text.toString().trim()
        if (lastMonitors.isEmpty()) {
            Toast.makeText(this, "先にホストへ接続してモニター一覧を取得してください", Toast.LENGTH_SHORT).show()
            return
        }
        if (areAllMonitorsOpen(ip)) {
            for (m in lastMonitors) {
                StreamWindowRegistry.close(this, StreamWindowRegistry.buildUri(ip, "monitor", m.id))
            }
        } else {
            for (m in lastMonitors) {
                val uri = StreamWindowRegistry.buildUri(ip, "monitor", m.id)
                if (!StreamWindowRegistry.isOpen(this, uri)) {
                    openStreamWindow(ip, "monitor", m.id, "Monitor ${m.id}: ${m.name}", m.width, m.height)
                }
            }
        }
        refreshToggleStates()
    }

    private fun toggleStreamWindow(ip: String, type: String, id: String, label: String, srcW: Int, srcH: Int) {
        val uri = StreamWindowRegistry.buildUri(ip, type, id)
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
        val token = prefs.getString("token_$ip", null) ?: return
        val uri = StreamWindowRegistry.buildUri(ip, type, id)
        if (StreamWindowRegistry.isOpen(this, uri)) return
        val (boundW, boundH) = clampNativeBounds(srcW, srcH)
        val intent = Intent(this, StreamWindowActivity::class.java).apply {
            data = uri
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            putExtra("ip", ip)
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
