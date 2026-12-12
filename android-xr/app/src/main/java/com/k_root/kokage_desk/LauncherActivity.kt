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

    private lateinit var hostSelectorBtn: Button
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
    private lateinit var resPresetBtn: Button
    private lateinit var spkBtn: Button
    private lateinit var mutePcBtn: Button
    private lateinit var micBtn: Button
    private lateinit var clearTextBtn: Button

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

    private val registryListener: () -> Unit = {
        refreshToggleStates()
    }
    private val audioListener: () -> Unit = {
        updateAudioControlUi()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences("kokage_desk_prefs", MODE_PRIVATE)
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
        val btnScan = makeButton("PC切替", "#334155") { showHostPickerDialog(autoRescan = true) }
        val btnConnect = makeButton("再読込", "#0284C7") { refreshOrAutoConnect() }
        connRow.addView(hostSelectorBtn)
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
        resPresetBtn = makeButton("解像度プリセット", "#1E293B") {
            promptVirtualResolutionPicker()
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
        vddRow.addView(spacer(8))
        vddRow.addView(resPresetBtn)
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
        clearTextBtn = makeButton("文字くっきり: ON", "#0D9488") {
            toggleClearTextMode()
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
        audioRow.addView(mutePcBtn)
        audioRow.addView(spacer(6))
        audioRow.addView(micBtn)
        audioRow.addView(spacer(6))
        audioRow.addView(clearTextBtn)
        audioRow.addView(spacer(8))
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
                val ip = currentHost?.ip ?: lastConnectedIp
                if (ip.isNotEmpty()) {
                    toggleStreamWindow(ip, "monitor", m.id, m.name, m.width, m.height)
                }
            }
            onVirtualMonitorLongPress = { m ->
                val ip = currentHost?.ip ?: lastConnectedIp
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
                statusText.text = "PCが見つかりません (「PC切替」から再スキャンまたはIP追加)"
                return@launch
            }

            val pairedMatch = found.firstOrNull { !HostStore.findToken(prefs, it).isNullOrEmpty() }
            if (pairedMatch != null) {
                connectToHost(pairedMatch)
                return@launch
            }

            if (found.size == 1) {
                val only = found.first()
                currentHost = only
                updateHostSelectorUi(connected = false)
                statusText.text = "PC検出: ${only.name} (${only.via}) — 初回PINペアリングが必要です"
                promptForPin(only)
            } else {
                updateHostSelectorUi(connected = false)
                statusText.text = "${found.size}台のPCを検出しました。接続先を選択してください"
                showHostPickerDialog(autoRescan = false)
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

    private fun toggleClearTextMode() {
        val ip = currentHost?.ip ?: lastConnectedIp
        val token = currentToken()
        if (ip.isEmpty() || token.isNullOrEmpty()) return
        val next = !(lastDisplayState?.clearTextMode ?: true)
        scope.launch {
            try {
                val st = withContext(Dispatchers.IO) {
                    KokageProtocol.setClearTextMode(ip, KokageProtocol.DEFAULT_TCP_PORT, token, next)
                }
                lastDisplayState = st
                updateDisplayControlUi(st)
                Toast.makeText(
                    this@LauncherActivity,
                    if (st.clearTextMode) "文字くっきり補正 (ClearType自動OFF) を有効にしました" else "文字くっきり補正を無効にしました",
                    Toast.LENGTH_SHORT
                ).show()
            } catch (e: Exception) {
                statusText.text = "文字補正切替エラー: ${e.message}"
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
        if (::clearTextBtn.isInitialized) {
            if (st.clearTextMode) {
                clearTextBtn.text = "文字くっきり: ON"
                clearTextBtn.setBackgroundColor(Color.parseColor("#0D9488"))
            } else {
                clearTextBtn.text = "文字くっきり: OFF"
                clearTextBtn.setBackgroundColor(Color.parseColor("#334155"))
            }
        }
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

    private fun promptVirtualResolutionPicker() {
        val ip = currentHost?.ip ?: lastConnectedIp
        if (ip.isEmpty()) return
        val virtMons = lastMonitors.filter { it.isVirtual }
        if (virtMons.isEmpty()) {
            Toast.makeText(this, "先に仮想画面を1枚以上に増やしてください", Toast.LENGTH_SHORT).show()
            return
        }
        if (virtMons.size == 1) {
            promptVirtualResolution(ip, virtMons[0])
            return
        }
        val items = ArrayList<String>()
        items.add("全仮想画面 (${virtMons.size}枚) に一括適用")
        for (m in virtMons) {
            items.add("${m.id} (${m.width}x${m.height}@${m.refreshHz}Hz)")
        }
        AlertDialog.Builder(this)
            .setTitle("解像度プリセットを適用する仮想画面")
            .setItems(items.toTypedArray()) { _, idx ->
                if (idx == 0) {
                    promptVirtualResolutionForTargets(ip, "全仮想画面 (${virtMons.size}枚)", virtMons)
                } else {
                    promptVirtualResolution(ip, virtMons[idx - 1])
                }
            }
            .show()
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

    private fun refreshToggleStates() {
        val src = lastSources ?: return
        if (lastConnectedIp.isEmpty()) return
        renderSources(lastConnectedIp, src)
        updateBulkMonitorButton()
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
