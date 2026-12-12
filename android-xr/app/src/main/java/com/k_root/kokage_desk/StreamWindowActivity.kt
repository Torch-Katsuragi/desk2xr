package com.k_root.kokage_desk

import android.annotation.SuppressLint
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.graphics.Color
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.speech.RecognizerIntent
import android.text.Editable
import android.text.InputType
import android.text.TextWatcher
import android.util.TypedValue
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import java.io.BufferedInputStream
import java.io.OutputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.hypot
import kotlin.math.roundToInt

class StreamWindowActivity : AppCompatActivity(), SurfaceHolder.Callback {

    private lateinit var rootFrame: FrameLayout
    private lateinit var surfaceView: SurfaceView
    private lateinit var casLoupeGlView: CasLoupeGlView
    private lateinit var hudContainer: LinearLayout
    private lateinit var hudBar: LinearLayout
    private lateinit var modBarScroll: HorizontalScrollView
    private lateinit var modBar: LinearLayout
    private lateinit var hudToggleBtn: Button
    private lateinit var titleText: TextView
    private lateinit var statsText: TextView
    private lateinit var touchToggleBtn: Button
    private lateinit var inputModeBtn: Button
    private lateinit var rightClickBtn: Button
    private lateinit var loupeBtn: Button
    private lateinit var casBtn: Button
    private lateinit var keyBarBtn: Button
    private lateinit var imeCatcher: EditText

    private val mainHandler = Handler(Looper.getMainLooper())
    private val stopFlag = AtomicBoolean(false)
    private var surfaceReady = false
    private var currentSurface: Surface? = null

    private var streamSocket: Socket? = null
    private val sendQueue = LinkedBlockingQueue<ByteArray>()
    private var netThread: Thread? = null
    private var sendThread: Thread? = null

    private var codec: MediaCodec? = null
    private val codecLock = Any()
    private val codecRunning = AtomicBoolean(false)
    private var drainThread: Thread? = null
    @Volatile
    private var needKeyframe = true
    private val renderedFrames = AtomicInteger(0)
    private val usbUpgradeProbing = AtomicBoolean(false)
    private var statsTickCount = 0
    private val submitPtsUs = LongArray(64)
    private val submitNano = LongArray(64)
    private var submitIdx = 0
    private val decTimeLock = Any()
    private var decAccumNs = 0L
    private var decCount = 0
    private var codecWidth = 0
    private var codecHeight = 0
    private var codecIsHevc = false
    private var codecIs10Bit = false
    private var lastAppliedXrW = 0
    private var lastAppliedXrH = 0

    private var touchInputEnabled = true
    // 0 = Touch, 1 = Mouse, 2 = Relative Trackpad
    private var inputMode = 0
    private var currentGestureIsTouch = true
    private val touchSlotOwner = IntArray(10) { -1 }
    private var rightClickArmed = false
    private var activeTouchBtn: Short = 1
    private var twoFingerRightArmed = false
    private var isResettingIme = false
    private var softKbRequested = false

    private var casEnabled = false
    private var loupeModeEnabled = false

    private data class HoverSample(val timeMs: Long, val nx: Float, val ny: Float)
    private val hoverHistory = ArrayDeque<HoverSample>(16)
    private var pinchAnchorNx = 0f
    private var pinchAnchorNy = 0f
    private var pinchDownTimeMs = 0L
    private var pinchStartRawX = 0f
    private var pinchStartRawY = 0f
    private var pinchDeadzoneBroken = false

    private var tpDownTimeMs = 0L
    private var tpDownX = 0f
    private var tpDownY = 0f
    private var tpLastX = 0f
    private var tpLastY = 0f
    private var tpLastMoveMs = 0L
    private var tpTravelPx = 0f
    private var tpMaxPointers = 0
    private var tpLastTapUpMs = 0L
    private var tpDragActive = false
    private var tpNeedWarpOnFirstMove = true
    private var tpTwoFingerLastX = 0f
    private var tpTwoFingerLastY = 0f

    private val latchedModifiers = LinkedHashMap<Int, Pair<Boolean, Button>>()

    private val voiceLauncher = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { res ->
        val matches = res.data?.getStringArrayListExtra(RecognizerIntent.EXTRA_RESULTS)
        val spoken = matches?.firstOrNull()?.trim()
        if (!spoken.isNullOrEmpty()) {
            sendAtomicTextToHost(spoken)
        }
    }
    private var streamUriStr = ""
    @Volatile
    private var hostIp = ""
    private var hostId = ""
    private var hostKey = ""
    private var hostPort = KokageProtocol.DEFAULT_TCP_PORT
    @Volatile
    private var token = ""
    @Volatile
    private var pendingHandover = false
    @Volatile
    private var currentIsUsb = false
    private var srcType = "monitor"
    private var srcId = "0"
    private var srcLabel = "Kokage Desk"
    private var reqFps = 60
    private var reqBitrate = 50_000_000
    private var reqCodec = "h264"
    private var initSrcW = 1920
    private var initSrcH = 1080
    private var wasRestoredFromKill = false

    private val hideHudRunnable = Runnable {
        if (::modBarScroll.isInitialized && modBarScroll.visibility == View.VISIBLE) return@Runnable
        if (latchedModifiers.isNotEmpty()) return@Runnable
        hudContainer.visibility = View.GONE
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        wasRestoredFromKill = (savedInstanceState != null)
        hostIp = intent.getStringExtra("ip") ?: ""
        hostId = intent.getStringExtra("hostId") ?: ""
        hostKey = hostId.ifEmpty { hostIp }
        hostPort = intent.getIntExtra("port", KokageProtocol.DEFAULT_TCP_PORT)
        token = intent.getStringExtra("token") ?: ""
        srcType = intent.getStringExtra("type") ?: "monitor"
        srcId = intent.getStringExtra("id") ?: "0"
        srcLabel = intent.getStringExtra("label") ?: "$srcType:$srcId"
        reqFps = intent.getIntExtra("fps", 60)
        reqBitrate = intent.getIntExtra("bitrate", 50_000_000)
        reqCodec = intent.getStringExtra("codec") ?: "h264"
        initSrcW = intent.getIntExtra("srcWidth", 1920)
        initSrcH = intent.getIntExtra("srcHeight", 1080)
        currentIsUsb = intent.getBooleanExtra("isUsbWired", hostIp == "127.0.0.1") || hostIp == "127.0.0.1"
        val prefs = getSharedPreferences("kokage_prefs", MODE_PRIVATE)
        inputMode = if (prefs.contains("input_mode_v2")) {
            prefs.getInt("input_mode_v2", 0).coerceIn(0, 2)
        } else {
            if (prefs.getBoolean("prefer_touch_mode", true)) 0 else 1
        }
        casEnabled = prefs.getBoolean("cas_enabled", false)
        loupeModeEnabled = prefs.getBoolean("loupe_enabled", false)
        streamUriStr = intent.dataString ?: StreamWindowRegistry.buildUri(hostKey, srcType, srcId).toString()
        if (hostIp.isEmpty() || token.isEmpty()) {
            finishAndRemoveTask()
            return
        }
        title = srcLabel

        StreamWindowRegistry.register(streamUriStr, this)
        buildUi()
        scheduleHudHide()
        requestXrSpatialPixelSize(initSrcW, initSrcH)
        mainHandler.postDelayed({ StreamWindowRegistry.purgeZombieTasks(this) }, 1200)
    }

    fun onTransportUpdated(newIp: String, newToken: String, isUsbWired: Boolean = newIp == "127.0.0.1") {
        if (newIp.isEmpty() || newIp == hostIp) return
        hostIp = newIp
        currentIsUsb = isUsbWired || newIp == "127.0.0.1"
        if (newToken.isNotEmpty()) {
            token = newToken
        }
        pendingHandover = true
        mainHandler.post { statsText.text = "接続経路を切替中..." }
        Thread {
            try { streamSocket?.close() } catch (_: Exception) {}
        }.start()
    }

    override fun onStart() {
        super.onStart()
        if (::casLoupeGlView.isInitialized && useGlPipeline()) {
            casLoupeGlView.onResume()
        }
    }

    override fun onStop() {
        if (::casLoupeGlView.isInitialized && useGlPipeline()) {
            casLoupeGlView.onPause()
        }
        super.onStop()
    }

    override fun onPause() {
        super.onPause()
        releaseAllLatchedModifiers()
    }

    override fun onDestroy() {
        super.onDestroy()
        stopFlag.set(true)
        releaseAllLatchedModifiers()
        StreamWindowRegistry.unregister(streamUriStr, this)
        mainHandler.removeCallbacks(hideHudRunnable)
        try { streamSocket?.close() } catch (_: Exception) {}
        releaseCodec()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            tpNeedWarpOnFirstMove = true
        }
        enqueueKdi(KokageProtocol.CMD_WINDOW_FOCUS, if (hasFocus) 1 else 0, 0f, 0f)
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    private fun useGlPipeline(): Boolean = casEnabled || loupeModeEnabled

    private fun activeVideoView(): View = if (useGlPipeline() && ::casLoupeGlView.isInitialized) casLoupeGlView else surfaceView

    private fun activeOutputSurface(): Surface? {
        if (useGlPipeline() && ::casLoupeGlView.isInitialized) {
            return casLoupeGlView.getCurrentSurface() ?: currentSurface
        }
        return currentSurface
    }

    private fun switchOutputPipeline() {
        val glActive = useGlPipeline()
        if (::casLoupeGlView.isInitialized) {
            casLoupeGlView.casEnabled = casEnabled
            if (!loupeModeEnabled) {
                casLoupeGlView.loupeVisible = false
            }
            casLoupeGlView.visibility = if (glActive) View.VISIBLE else View.GONE
            if (glActive) {
                casLoupeGlView.onResume()
            } else {
                casLoupeGlView.onPause()
            }
        }
        val targetSurf = activeOutputSurface()
        val mc = synchronized(codecLock) { codec }
        if (mc != null && targetSurf != null) {
            try {
                mc.setOutputSurface(targetSurf)
            } catch (_: Throwable) {
                releaseCodec()
                enqueueKdi(KokageProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
            }
        }
        updateSurfaceAspectRatio()
    }

    @SuppressLint("ClickableViewAccessibility")
    private fun buildUi() {
        rootFrame = FrameLayout(this).apply {
            setBackgroundColor(Color.BLACK)
        }

        surfaceView = SurfaceView(this).apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT,
                Gravity.CENTER
            )
            isFocusable = true
            isFocusableInTouchMode = true
            holder.addCallback(this@StreamWindowActivity)
        }
        attachVideoInputListeners(surfaceView)
        rootFrame.addView(surfaceView)

        casLoupeGlView = CasLoupeGlView(this).apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT,
                Gravity.CENTER
            )
            isFocusable = true
            isFocusableInTouchMode = true
            casEnabled = this@StreamWindowActivity.casEnabled
            visibility = if (useGlPipeline()) View.VISIBLE else View.GONE
            onOutputSurfaceReady = { surf ->
                if (useGlPipeline()) {
                    val mc = synchronized(codecLock) { codec }
                    if (mc != null) {
                        try {
                            mc.setOutputSurface(surf)
                        } catch (_: Throwable) {
                            releaseCodec()
                            enqueueKdi(KokageProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
                        }
                    }
                }
            }
            onOutputSurfaceDestroyed = { destroyedSurf ->
                val mc = synchronized(codecLock) { codec }
                if (mc != null && currentSurface != null && currentSurface !== destroyedSurf) {
                    try {
                        mc.setOutputSurface(currentSurface!!)
                    } catch (_: Throwable) {
                        releaseCodec()
                    }
                }
            }
        }
        attachVideoInputListeners(casLoupeGlView)
        rootFrame.addView(casLoupeGlView)

        imeCatcher = EditText(this).apply {
            layoutParams = FrameLayout.LayoutParams(1, 1)
            alpha = 0f
            setBackgroundColor(Color.TRANSPARENT)
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_ACTION_NONE
            isFocusable = true
            isFocusableInTouchMode = true
            isResettingIme = true
            setText(" ")
            setSelection(1)
            isResettingIme = false
            addTextChangedListener(object : TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
                override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {}
                override fun afterTextChanged(s: Editable?) {
                    if (isResettingIme || s == null) return
                    val str = s.toString()
                    if (str.isEmpty()) {
                        sendVkEvent(0x08, true, false)
                        sendVkEvent(0x08, false, false)
                        resetImeSentinel(s)
                    } else if (str != " ") {
                        val committed = if (str.startsWith(" ")) str.substring(1) else str
                        if (committed.length >= 2 || committed.any { it.code > 0x7F }) {
                            sendAtomicTextToHost(committed)
                        } else {
                            for (i in committed.indices) {
                                val ch = committed[i]
                                if (ch == '\n') {
                                    sendVkEvent(0x0D, true, false)
                                    sendVkEvent(0x0D, false, false)
                                } else {
                                    enqueueKdi(KokageProtocol.CMD_UNICODE_CHAR, ch.code.toShort(), 0f, 0f)
                                }
                            }
                        }
                        resetImeSentinel(s)
                    }
                }
            })
        }
        rootFrame.addView(imeCatcher)

        hudContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP
            )
        }

        hudBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setBackgroundColor(Color.parseColor("#CC0F172A"))
            setPadding(dp(12), dp(6), dp(12), dp(6))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }

        titleText = TextView(this).apply {
            text = srcLabel
            textSize = 13f
            setTextColor(Color.WHITE)
            maxLines = 1
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        statsText = TextView(this).apply {
            text = "接続中..."
            textSize = 12f
            setTextColor(Color.parseColor("#38BDF8"))
            setPadding(dp(8), 0, dp(8), 0)
        }
        touchToggleBtn = makeHudBtn("操作 ON", "#0284C7") {
            touchInputEnabled = !touchInputEnabled
            if (!touchInputEnabled) {
                clearTouchSlots()
                enqueueKdi(KokageProtocol.CMD_TOUCH_CANCEL, (-1).toShort(), 0f, 0f)
            }
            touchToggleBtn.text = if (touchInputEnabled) "操作 ON" else "閲覧のみ"
            touchToggleBtn.setBackgroundColor(
                Color.parseColor(if (touchInputEnabled) "#0284C7" else "#334155")
            )
            scheduleHudHide()
        }
        inputModeBtn = makeHudBtn("", "#0D9488") {
            inputMode = (inputMode + 1) % 3
            getSharedPreferences("kokage_prefs", MODE_PRIVATE).edit()
                .putInt("input_mode_v2", inputMode)
                .apply()
            clearTouchSlots()
            enqueueKdi(KokageProtocol.CMD_TOUCH_CANCEL, (-1).toShort(), 0f, 0f)
            updateInputModeBtnUi()
            scheduleHudHide()
        }
        updateInputModeBtnUi()
        rightClickBtn = makeHudBtn("右クリック", "#334155") {
            rightClickArmed = !rightClickArmed
            updateRightClickBtnUi()
            scheduleHudHide()
        }
        loupeBtn = makeHudBtn("ルーペ", if (loupeModeEnabled) "#0D9488" else "#334155") {
            loupeModeEnabled = !loupeModeEnabled
            getSharedPreferences("kokage_prefs", MODE_PRIVATE).edit()
                .putBoolean("loupe_enabled", loupeModeEnabled)
                .apply()
            loupeBtn.setBackgroundColor(Color.parseColor(if (loupeModeEnabled) "#0D9488" else "#334155"))
            switchOutputPipeline()
            scheduleHudHide()
        }
        casBtn = makeHudBtn("鮮明", if (casEnabled) "#0D9488" else "#334155") {
            casEnabled = !casEnabled
            getSharedPreferences("kokage_prefs", MODE_PRIVATE).edit()
                .putBoolean("cas_enabled", casEnabled)
                .apply()
            casBtn.setBackgroundColor(Color.parseColor(if (casEnabled) "#0D9488" else "#334155"))
            switchOutputPipeline()
            scheduleHudHide()
        }
        keyBarBtn = makeHudBtn("キーバー", "#334155") {
            val nextVis = if (modBarScroll.visibility == View.VISIBLE) View.GONE else View.VISIBLE
            modBarScroll.visibility = nextVis
            keyBarBtn.setBackgroundColor(Color.parseColor(if (nextVis == View.VISIBLE) "#0284C7" else "#334155"))
            scheduleHudHide()
        }
        val kbBtn = makeHudBtn("KB", "#334155") {
            softKbRequested = true
            imeCatcher.requestFocus()
            val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
            imm?.showSoftInput(imeCatcher, InputMethodManager.SHOW_IMPLICIT)
            scheduleHudHide()
        }
        val voiceBtn = makeHudBtn("音声", "#334155") {
            launchVoiceInput()
            scheduleHudHide()
        }
        val clipBtn = makeHudBtn("クリップ", "#334155") {
            showClipboardDialog()
            scheduleHudHide()
        }
        val nativeSizeBtn = makeHudBtn("等倍1:1", "#334155") {
            if (codecWidth > 0 && codecHeight > 0) {
                requestXrSpatialPixelSize(codecWidth, codecHeight)
            } else {
                requestXrSpatialPixelSize(initSrcW, initSrcH)
            }
            scheduleHudHide()
        }
        val resyncBtn = makeHudBtn("再同期", "#334155") {
            enqueueKdi(KokageProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
            scheduleHudHide()
        }
        val closeBtn = makeHudBtn("閉じる", "#991B1B") {
            finishAndRemoveTask()
        }

        hudBar.addView(titleText)
        hudBar.addView(statsText)
        hudBar.addView(touchToggleBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(inputModeBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(rightClickBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(loupeBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(casBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(keyBarBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(kbBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(voiceBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(clipBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(nativeSizeBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(resyncBtn)
        hudBar.addView(spacer(4))
        hudBar.addView(closeBtn)

        modBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setBackgroundColor(Color.parseColor("#E61E293B"))
            setPadding(dp(10), dp(4), dp(10), dp(4))
        }
        populateModBar()
        modBarScroll = HorizontalScrollView(this).apply {
            visibility = View.GONE
            isHorizontalScrollBarEnabled = false
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
            addView(modBar)
        }

        hudContainer.addView(hudBar)
        hudContainer.addView(modBarScroll)
        rootFrame.addView(hudContainer)

        hudToggleBtn = makeHudBtn("HUD", "#881E293B") {
            if (hudContainer.visibility == View.VISIBLE) {
                hudContainer.visibility = View.GONE
            } else {
                hudContainer.visibility = View.VISIBLE
                scheduleHudHide()
            }
        }.apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP or Gravity.END
            ).apply {
                topMargin = dp(48)
                rightMargin = dp(8)
            }
        }
        rootFrame.addView(hudToggleBtn)

        rootFrame.addOnLayoutChangeListener { _, _, _, _, _, _, _, _, _ ->
            updateSurfaceAspectRatio()
        }

        setContentView(rootFrame)
    }

    private fun makeHudBtn(label: String, bgHex: String, onClick: () -> Unit): Button = Button(this).apply {
        text = label
        textSize = 11f
        isAllCaps = false
        setTextColor(Color.WHITE)
        setBackgroundColor(Color.parseColor(bgHex))
        setPadding(dp(10), dp(4), dp(10), dp(4))
        minimumHeight = dp(32)
        minHeight = dp(32)
        setOnClickListener { onClick() }
    }

    private fun spacer(wDp: Int): View = View(this).apply {
        layoutParams = LinearLayout.LayoutParams(dp(wDp), 1)
    }

    private fun scheduleHudHide() {
        mainHandler.removeCallbacks(hideHudRunnable)
        if (::modBarScroll.isInitialized && modBarScroll.visibility == View.VISIBLE) return
        if (latchedModifiers.isNotEmpty()) return
        mainHandler.postDelayed(hideHudRunnable, 3500)
    }

    private fun updateSurfaceAspectRatio() {
        val pw = rootFrame.width
        val ph = rootFrame.height
        if (pw <= 0 || ph <= 0 || codecWidth <= 0 || codecHeight <= 0) return

        val videoRatio = codecWidth.toFloat() / codecHeight.toFloat()
        val parentRatio = pw.toFloat() / ph.toFloat()
        val targetW: Int
        val targetH: Int
        if (videoRatio > parentRatio) {
            targetW = pw
            targetH = (pw / videoRatio).toInt().coerceAtLeast(1)
        } else {
            targetH = ph
            targetW = (ph * videoRatio).toInt().coerceAtLeast(1)
        }
        val lp = surfaceView.layoutParams as FrameLayout.LayoutParams
        if (lp.width != targetW || lp.height != targetH) {
            lp.width = targetW
            lp.height = targetH
            lp.gravity = Gravity.CENTER
            surfaceView.layoutParams = lp
        }
        if (::casLoupeGlView.isInitialized) {
            val glp = casLoupeGlView.layoutParams as FrameLayout.LayoutParams
            if (glp.width != targetW || glp.height != targetH) {
                glp.width = targetW
                glp.height = targetH
                glp.gravity = Gravity.CENTER
                casLoupeGlView.layoutParams = glp
            }
            casLoupeGlView.setVideoDimensions(codecWidth, codecHeight)
        }
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        currentSurface = holder.surface
        surfaceReady = true
        if (netThread == null && !stopFlag.get()) {
            startStreamLoop()
        }
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        currentSurface = holder.surface
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        surfaceReady = false
        currentSurface = null
        releaseCodec()
    }

    private fun showClipboardDialog() {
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
                        Thread {
                            val ok = try {
                                KokageProtocol.pushHostClipboard(hostIp, hostPort, token, clipText, paste = true)
                            } catch (_: Exception) { false }
                            mainHandler.post {
                                Toast.makeText(this, if (ok) "PCへ貼り付けました" else "PCへの送信に失敗しました", Toast.LENGTH_SHORT).show()
                            }
                        }.start()
                    }
                } else {
                    Thread {
                        val txt = try {
                            KokageProtocol.fetchHostClipboard(hostIp, hostPort, token)
                        } catch (_: Exception) { null }
                        mainHandler.post {
                            if (txt == null) {
                                Toast.makeText(this, "PCからの取得に失敗しました", Toast.LENGTH_SHORT).show()
                            } else {
                                cm?.setPrimaryClip(ClipData.newPlainText("Kokage Desk", txt))
                                Toast.makeText(this, "AURAへコピーしました (${txt.length}文字)", Toast.LENGTH_SHORT).show()
                            }
                        }
                    }.start()
                }
            }
            .show()
    }

    private fun updateRightClickBtnUi() {
        if (!::rightClickBtn.isInitialized) return
        rightClickBtn.setBackgroundColor(
            Color.parseColor(if (rightClickArmed) "#D97706" else "#334155")
        )
    }

    private fun updateInputModeBtnUi() {
        if (!::inputModeBtn.isInitialized) return
        val (txt, col) = when (inputMode) {
            0 -> "入力: タッチ" to "#0D9488"
            1 -> "入力: マウス" to "#475569"
            else -> "入力: パッド" to "#6366F1"
        }
        inputModeBtn.text = txt
        inputModeBtn.setBackgroundColor(Color.parseColor(col))
    }

    private fun recordHoverSample(timeMs: Long, nx: Float, ny: Float) {
        if (hoverHistory.size >= 16) hoverHistory.removeFirst()
        hoverHistory.addLast(HoverSample(timeMs, nx, ny))
    }

    private fun findStablePrePinchCoord(downTimeMs: Long, rawNx: Float, rawNy: Float): Pair<Float, Float> {
        var best: HoverSample? = null
        for (s in hoverHistory) {
            val age = downTimeMs - s.timeMs
            if (age in 55..140) {
                val dist = hypot(s.nx - rawNx, s.ny - rawNy)
                if (dist <= 0.035f) {
                    best = s
                }
            }
        }
        return if (best != null) best.nx to best.ny else rawNx to rawNy
    }

    private fun sendAtomicTextToHost(text: String) {
        if (text.isEmpty() || hostIp.isEmpty() || token.isEmpty()) return
        Thread {
            try {
                KokageProtocol.pushHostClipboard(hostIp, hostPort, token, text, paste = true, preserve = true)
            } catch (_: Exception) {}
        }.start()
    }

    private fun launchVoiceInput() {
        try {
            val intent = Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH).apply {
                putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM)
                putExtra(RecognizerIntent.EXTRA_LANGUAGE, "ja-JP")
                putExtra(RecognizerIntent.EXTRA_PROMPT, "PCへ入力する音声を話してください")
            }
            voiceLauncher.launch(intent)
        } catch (_: Exception) {
            Toast.makeText(this, "音声認識が利用できないためKBを開きます", Toast.LENGTH_SHORT).show()
            softKbRequested = true
            imeCatcher.requestFocus()
            val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
            imm?.showSoftInput(imeCatcher, InputMethodManager.SHOW_IMPLICIT)
        }
    }

    private fun populateModBar() {
        fun addStickyMod(label: String, vk: Int, ext: Boolean) {
            lateinit var btn: Button
            btn = makeHudBtn(label, "#334155") {
                val curHeld = latchedModifiers.containsKey(vk)
                if (curHeld) {
                    latchedModifiers.remove(vk)
                    sendVkEvent(vk, false, ext)
                    btn.setBackgroundColor(Color.parseColor("#334155"))
                } else {
                    latchedModifiers[vk] = ext to btn
                    sendVkEvent(vk, true, ext)
                    btn.setBackgroundColor(Color.parseColor("#D97706"))
                }
                scheduleHudHide()
            }
            modBar.addView(btn)
            modBar.addView(spacer(4))
        }

        fun addTapKey(label: String, vk: Int, ext: Boolean = false) {
            val btn = makeHudBtn(label, "#1E293B") {
                sendVkEvent(vk, true, ext)
                sendVkEvent(vk, false, ext)
                releaseAllLatchedModifiers()
                scheduleHudHide()
            }
            modBar.addView(btn)
            modBar.addView(spacer(4))
        }

        fun addCombo(label: String, modVk: Int, keyVk: Int, modExt: Boolean = false, keyExt: Boolean = false) {
            val btn = makeHudBtn(label, "#0F766E") {
                sendVkEvent(modVk, true, modExt)
                sendVkEvent(keyVk, true, keyExt)
                sendVkEvent(keyVk, false, keyExt)
                sendVkEvent(modVk, false, modExt)
                releaseAllLatchedModifiers()
                scheduleHudHide()
            }
            modBar.addView(btn)
            modBar.addView(spacer(4))
        }

        addStickyMod("Ctrl", 0xA2, false)
        addStickyMod("Shift", 0xA0, false)
        addStickyMod("Alt", 0xA4, false)
        addStickyMod("Win", 0x5B, true)
        addTapKey("Esc", 0x1B)
        addTapKey("Tab", 0x09)
        addTapKey("半/全", 0x19)
        addTapKey("BS", 0x08)
        addTapKey("Del", 0x2E, true)
        addTapKey("Enter", 0x0D)
        addTapKey("←", 0x25, true)
        addTapKey("↑", 0x26, true)
        addTapKey("↓", 0x28, true)
        addTapKey("→", 0x27, true)
        addCombo("Ctrl+C", 0xA2, 'C'.code)
        addCombo("Ctrl+V", 0xA2, 'V'.code)
        addCombo("Ctrl+Z", 0xA2, 'Z'.code)
        addCombo("Alt+Tab", 0xA4, 0x09)
        for (f in 1..12) {
            addTapKey("F$f", 0x70 + (f - 1))
        }
    }

    private fun releaseAllLatchedModifiers() {
        if (latchedModifiers.isEmpty()) return
        val copy = latchedModifiers.entries.toList()
        latchedModifiers.clear()
        for ((vk, pair) in copy) {
            sendVkEvent(vk, false, pair.first)
            pair.second.setBackgroundColor(Color.parseColor("#334155"))
        }
        scheduleHudHide()
    }

    @SuppressLint("ClickableViewAccessibility")
    private fun attachVideoInputListeners(targetView: View) {
        targetView.setOnTouchListener { v, ev ->
            if (!touchInputEnabled) return@setOnTouchListener false
            softKbRequested = false
            val w = v.width.coerceAtLeast(1).toFloat()
            val h = v.height.coerceAtLeast(1).toFloat()
            val action = ev.actionMasked
            val hwMouse = isHardwareMouseEvent(ev)

            if (inputMode == 2 && !hwMouse) {
                return@setOnTouchListener handleRelativeTrackpadTouch(ev, action)
            }

            if (action == MotionEvent.ACTION_DOWN) {
                currentGestureIsTouch = (inputMode == 0) && !rightClickArmed && !hwMouse
                val rawNx = (ev.getX(0) / w).coerceIn(0f, 1f)
                val rawNy = (ev.getY(0) / h).coerceIn(0f, 1f)
                val (stabNx, stabNy) = if (!hwMouse) findStablePrePinchCoord(ev.eventTime, rawNx, rawNy) else (rawNx to rawNy)
                pinchAnchorNx = stabNx
                pinchAnchorNy = stabNy
                pinchDownTimeMs = ev.eventTime
                pinchStartRawX = ev.getX(0)
                pinchStartRawY = ev.getY(0)
                pinchDeadzoneBroken = hwMouse

                if (loupeModeEnabled && !hwMouse && ::casLoupeGlView.isInitialized) {
                    casLoupeGlView.updateFocus(stabNx, stabNy, true)
                }

                if (currentGestureIsTouch) {
                    clearTouchSlots()
                    val slot = allocTouchSlot(ev.getPointerId(0))
                    if (slot >= 0) {
                        enqueueKdi(KokageProtocol.CMD_TOUCH_DOWN, (slot or KokageProtocol.TOUCH_FLAG_FLUSH).toShort(), stabNx, stabNy)
                    }
                    return@setOnTouchListener true
                }
                twoFingerRightArmed = false
                activeTouchBtn = when {
                    rightClickArmed -> {
                        rightClickArmed = false
                        updateRightClickBtnUi()
                        2
                    }
                    (ev.buttonState and MotionEvent.BUTTON_SECONDARY) != 0 -> 2
                    (ev.buttonState and MotionEvent.BUTTON_TERTIARY) != 0 -> 3
                    else -> 1
                }
                enqueueKdi(KokageProtocol.CMD_MOUSE_DOWN, activeTouchBtn, stabNx, stabNy)
                return@setOnTouchListener true
            }

            fun stabilizeSinglePointer(rawX: Float, rawY: Float): Pair<Float, Float> {
                val rawNx = (rawX / w).coerceIn(0f, 1f)
                val rawNy = (rawY / h).coerceIn(0f, 1f)
                if (hwMouse) return rawNx to rawNy
                if (!pinchDeadzoneBroken) {
                    val elapsed = ev.eventTime - pinchDownTimeMs
                    val travel = hypot(rawX - pinchStartRawX, rawY - pinchStartRawY)
                    if (elapsed < 260L && travel < dp(12).toFloat()) {
                        return pinchAnchorNx to pinchAnchorNy
                    }
                    pinchDeadzoneBroken = true
                }
                if (loupeModeEnabled) {
                    val startNx = (pinchStartRawX / w).coerceIn(0f, 1f)
                    val startNy = (pinchStartRawY / h).coerceIn(0f, 1f)
                    val nx = (pinchAnchorNx + (rawNx - startNx) * 0.45f).coerceIn(0f, 1f)
                    val ny = (pinchAnchorNy + (rawNy - startNy) * 0.45f).coerceIn(0f, 1f)
                    return nx to ny
                }
                return rawNx to rawNy
            }

            if (currentGestureIsTouch) {
                when (action) {
                    MotionEvent.ACTION_POINTER_DOWN -> {
                        val idx = ev.actionIndex
                        val slot = allocTouchSlot(ev.getPointerId(idx))
                        if (slot >= 0) {
                            val nx = (ev.getX(idx) / w).coerceIn(0f, 1f)
                            val ny = (ev.getY(idx) / h).coerceIn(0f, 1f)
                            enqueueKdi(KokageProtocol.CMD_TOUCH_DOWN, (slot or KokageProtocol.TOUCH_FLAG_FLUSH).toShort(), nx, ny)
                        }
                    }
                    MotionEvent.ACTION_MOVE -> {
                        val moves = ArrayList<Triple<Int, Float, Float>>(ev.pointerCount)
                        for (i in 0 until ev.pointerCount) {
                            val slot = findTouchSlot(ev.getPointerId(i))
                            if (slot >= 0) {
                                val (nx, ny) = if (i == 0 && ev.pointerCount == 1) {
                                    stabilizeSinglePointer(ev.getX(i), ev.getY(i))
                                } else {
                                    (ev.getX(i) / w).coerceIn(0f, 1f) to (ev.getY(i) / h).coerceIn(0f, 1f)
                                }
                                if (i == 0 && loupeModeEnabled && !hwMouse && ::casLoupeGlView.isInitialized) {
                                    casLoupeGlView.updateFocus(nx, ny, true)
                                }
                                moves.add(Triple(slot, nx, ny))
                            }
                        }
                        for (k in moves.indices) {
                            val (slot, nx, ny) = moves[k]
                            val flag = if (k == moves.lastIndex) KokageProtocol.TOUCH_FLAG_FLUSH else 0
                            enqueueKdi(KokageProtocol.CMD_TOUCH_MOVE, (slot or flag).toShort(), nx, ny)
                        }
                    }
                    MotionEvent.ACTION_POINTER_UP -> {
                        val idx = ev.actionIndex
                        val slot = freeTouchSlot(ev.getPointerId(idx))
                        if (slot >= 0) {
                            val nx = (ev.getX(idx) / w).coerceIn(0f, 1f)
                            val ny = (ev.getY(idx) / h).coerceIn(0f, 1f)
                            enqueueKdi(KokageProtocol.CMD_TOUCH_UP, (slot or KokageProtocol.TOUCH_FLAG_FLUSH).toShort(), nx, ny)
                        }
                    }
                    MotionEvent.ACTION_UP -> {
                        val idx = ev.actionIndex
                        val slot = freeTouchSlot(ev.getPointerId(idx))
                        if (slot >= 0) {
                            val (nx, ny) = stabilizeSinglePointer(ev.getX(idx), ev.getY(idx))
                            enqueueKdi(KokageProtocol.CMD_TOUCH_UP, (slot or KokageProtocol.TOUCH_FLAG_FLUSH).toShort(), nx, ny)
                        }
                        clearTouchSlots()
                        if (::casLoupeGlView.isInitialized) casLoupeGlView.loupeVisible = false
                        releaseAllLatchedModifiers()
                    }
                    MotionEvent.ACTION_CANCEL -> {
                        clearTouchSlots()
                        enqueueKdi(KokageProtocol.CMD_TOUCH_CANCEL, (-1).toShort(), 0f, 0f)
                        if (::casLoupeGlView.isInitialized) casLoupeGlView.loupeVisible = false
                        releaseAllLatchedModifiers()
                    }
                }
                return@setOnTouchListener true
            }

            val (nx, ny) = stabilizeSinglePointer(ev.getX(0), ev.getY(0))
            if (loupeModeEnabled && !hwMouse && ::casLoupeGlView.isInitialized) {
                casLoupeGlView.updateFocus(nx, ny, action != MotionEvent.ACTION_UP && action != MotionEvent.ACTION_CANCEL)
            }
            when (action) {
                MotionEvent.ACTION_POINTER_DOWN -> {
                    if (ev.pointerCount == 2 && activeTouchBtn == 1.toShort()) {
                        twoFingerRightArmed = true
                    }
                }
                MotionEvent.ACTION_MOVE -> enqueueKdi(KokageProtocol.CMD_MOUSE_MOVE, 0, nx, ny)
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    enqueueKdi(KokageProtocol.CMD_MOUSE_UP, activeTouchBtn, nx, ny)
                    if (twoFingerRightArmed) {
                        twoFingerRightArmed = false
                        enqueueKdi(KokageProtocol.CMD_MOUSE_DOWN, 2, nx, ny)
                        enqueueKdi(KokageProtocol.CMD_MOUSE_UP, 2, nx, ny)
                    }
                    activeTouchBtn = 1
                    releaseAllLatchedModifiers()
                }
            }
            true
        }

        targetView.setOnGenericMotionListener { v, ev ->
            if (!touchInputEnabled) return@setOnGenericMotionListener false
            val w = v.width.coerceAtLeast(1).toFloat()
            val h = v.height.coerceAtLeast(1).toFloat()
            val nx = (ev.x / w).coerceIn(0f, 1f)
            val ny = (ev.y / h).coerceIn(0f, 1f)
            when (ev.actionMasked) {
                MotionEvent.ACTION_HOVER_MOVE, MotionEvent.ACTION_HOVER_ENTER -> {
                    val isMouseTool = ev.pointerCount > 0 && ev.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE
                    if (!isMouseTool) {
                        recordHoverSample(ev.eventTime, nx, ny)
                    }
                    if (loupeModeEnabled && ::casLoupeGlView.isInitialized) {
                        casLoupeGlView.updateFocus(nx, ny, true)
                    }
                    if (inputMode == 1 || isMouseTool) {
                        enqueueKdi(KokageProtocol.CMD_MOUSE_MOVE, 0, nx, ny)
                        return@setOnGenericMotionListener true
                    }
                    false
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    if (loupeModeEnabled && ::casLoupeGlView.isInitialized) {
                        casLoupeGlView.loupeVisible = false
                    }
                    false
                }
                MotionEvent.ACTION_SCROLL -> {
                    val vScroll = ev.getAxisValue(MotionEvent.AXIS_VSCROLL)
                    val hScroll = ev.getAxisValue(MotionEvent.AXIS_HSCROLL)
                    if (vScroll != 0f) {
                        val delta = (vScroll * 120f).toInt().coerceIn(-3600, 3600).toShort()
                        enqueueKdi(KokageProtocol.CMD_MOUSE_WHEEL, delta, nx, ny)
                    }
                    if (hScroll != 0f) {
                        val delta = (hScroll * 120f).toInt().coerceIn(-3600, 3600).toShort()
                        enqueueKdi(KokageProtocol.CMD_MOUSE_HWHEEL, delta, nx, ny)
                    }
                    true
                }
                else -> false
            }
        }
    }

    private fun handleRelativeTrackpadTouch(ev: MotionEvent, action: Int): Boolean {
        when (action) {
            MotionEvent.ACTION_DOWN -> {
                tpDownTimeMs = ev.eventTime
                tpDownX = ev.getX(0)
                tpDownY = ev.getY(0)
                tpLastX = tpDownX
                tpLastY = tpDownY
                tpLastMoveMs = ev.eventTime
                tpTravelPx = 0f
                tpMaxPointers = 1
                tpDragActive = (ev.eventTime - tpLastTapUpMs) <= 280L
                if (tpDragActive) {
                    enqueueKdi(KokageProtocol.CMD_MOUSE_REL_BUTTON, 1, 0f, 0f)
                }
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                tpMaxPointers = maxOf(tpMaxPointers, ev.pointerCount)
                if (ev.pointerCount >= 2) {
                    tpTwoFingerLastX = (ev.getX(0) + ev.getX(1)) * 0.5f
                    tpTwoFingerLastY = (ev.getY(0) + ev.getY(1)) * 0.5f
                }
            }
            MotionEvent.ACTION_MOVE -> {
                if (ev.pointerCount >= 2) {
                    val cx = (ev.getX(0) + ev.getX(1)) * 0.5f
                    val cy = (ev.getY(0) + ev.getY(1)) * 0.5f
                    val dx = cx - tpTwoFingerLastX
                    val dy = cy - tpTwoFingerLastY
                    tpTwoFingerLastX = cx
                    tpTwoFingerLastY = cy
                    tpTravelPx += hypot(dx, dy)
                    val vScroll = (-dy * 2.2f).roundToInt().coerceIn(-1200, 1200)
                    val hScroll = (dx * 2.2f).roundToInt().coerceIn(-1200, 1200)
                    if (vScroll != 0 || hScroll != 0) {
                        enqueueKdi(KokageProtocol.CMD_MOUSE_REL_WHEEL, 0, hScroll.toFloat(), vScroll.toFloat())
                    }
                } else {
                    val curX = ev.getX(0)
                    val curY = ev.getY(0)
                    val dx = curX - tpLastX
                    val dy = curY - tpLastY
                    val dtMs = (ev.eventTime - tpLastMoveMs).coerceAtLeast(1L)
                    tpLastX = curX
                    tpLastY = curY
                    tpLastMoveMs = ev.eventTime
                    val dist = hypot(dx, dy)
                    tpTravelPx += dist
                    if (dist > 0.25f) {
                        val dpScale = resources.displayMetrics.density.coerceAtLeast(1f)
                        val speedDpPerMs = (dist / dpScale) / dtMs.toFloat()
                        val gain = (0.9f + speedDpPerMs * 1.1f).coerceIn(0.9f, 2.4f)
                        val warpFlag: Short = if (tpNeedWarpOnFirstMove) 1 else 0
                        tpNeedWarpOnFirstMove = false
                        enqueueKdi(KokageProtocol.CMD_MOUSE_REL_MOVE, warpFlag, dx * gain, dy * gain)
                    }
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                val dur = ev.eventTime - tpDownTimeMs
                val tapLimitPx = dp(10).toFloat()
                if (tpDragActive) {
                    enqueueKdi(KokageProtocol.CMD_MOUSE_REL_BUTTON, -1, 0f, 0f)
                    tpDragActive = false
                    releaseAllLatchedModifiers()
                } else if (action == MotionEvent.ACTION_UP && tpTravelPx < tapLimitPx) {
                    if (tpMaxPointers >= 2 && dur < 260L) {
                        enqueueKdi(KokageProtocol.CMD_MOUSE_REL_BUTTON, 2, 0f, 0f)
                        enqueueKdi(KokageProtocol.CMD_MOUSE_REL_BUTTON, -2, 0f, 0f)
                        releaseAllLatchedModifiers()
                    } else if (tpMaxPointers == 1 && dur < 230L) {
                        val btn: Short = if (rightClickArmed) {
                            rightClickArmed = false
                            updateRightClickBtnUi()
                            2
                        } else 1
                        enqueueKdi(KokageProtocol.CMD_MOUSE_REL_BUTTON, btn, 0f, 0f)
                        enqueueKdi(KokageProtocol.CMD_MOUSE_REL_BUTTON, (-btn).toShort(), 0f, 0f)
                        if (btn == 1.toShort()) {
                            tpLastTapUpMs = ev.eventTime
                        }
                        releaseAllLatchedModifiers()
                    }
                }
            }
        }
        return true
    }

    private fun isHardwareMouseEvent(ev: MotionEvent): Boolean {
        if (ev.pointerCount > 0 && ev.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE) return true
        val isMouseSrc = (ev.source and InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE &&
            (ev.source and InputDevice.SOURCE_TOUCHSCREEN) == 0
        if (isMouseSrc) return true
        return (ev.buttonState and (MotionEvent.BUTTON_SECONDARY or MotionEvent.BUTTON_TERTIARY)) != 0
    }

    private fun allocTouchSlot(pointerId: Int): Int {
        for (i in touchSlotOwner.indices) {
            if (touchSlotOwner[i] == pointerId) return i
        }
        for (i in touchSlotOwner.indices) {
            if (touchSlotOwner[i] == -1) {
                touchSlotOwner[i] = pointerId
                return i
            }
        }
        return -1
    }

    private fun findTouchSlot(pointerId: Int): Int {
        for (i in touchSlotOwner.indices) {
            if (touchSlotOwner[i] == pointerId) return i
        }
        return -1
    }

    private fun freeTouchSlot(pointerId: Int): Int {
        for (i in touchSlotOwner.indices) {
            if (touchSlotOwner[i] == pointerId) {
                touchSlotOwner[i] = -1
                return i
            }
        }
        return -1
    }

    private fun clearTouchSlots() {
        for (i in touchSlotOwner.indices) {
            touchSlotOwner[i] = -1
        }
    }

    private fun resetImeSentinel(s: Editable) {
        isResettingIme = true
        s.replace(0, s.length, " ")
        imeCatcher.setSelection(1)
        isResettingIme = false
    }

    private fun sendVkEvent(vk: Int, isDown: Boolean, isExtended: Boolean) {
        val packed = (vk and 0xFF) or (if (isDown) 0x0100 else 0) or (if (isExtended) 0x0200 else 0)
        enqueueKdi(KokageProtocol.CMD_KEY_EVENT, packed.toShort(), 0f, 0f)
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (touchInputEnabled && event.keyCode != KeyEvent.KEYCODE_BACK && event.keyCode != KeyEvent.KEYCODE_VOLUME_UP && event.keyCode != KeyEvent.KEYCODE_VOLUME_DOWN) {
            val dev = event.device
            val isPhysicalKeyboard = event.deviceId > 0 && dev != null && !dev.isVirtual &&
                dev.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC
            if (isPhysicalKeyboard && !softKbRequested && ::imeCatcher.isInitialized && imeCatcher.hasFocus()) {
                imeCatcher.clearFocus()
                activeVideoView().requestFocus()
            }
            val isDown = event.action == KeyEvent.ACTION_DOWN
            val isUp = event.action == KeyEvent.ACTION_UP
            if (isDown || isUp) {
                val mapped = mapAndroidKeyToVk(event.keyCode)
                if (mapped != null) {
                    sendVkEvent(mapped.first, isDown, mapped.second)
                    if (isUp && !isModifierVk(mapped.first)) {
                        releaseAllLatchedModifiers()
                    }
                    return true
                }
                if (isDown && event.unicodeChar > 0) {
                    val ch = event.unicodeChar
                    if (ch <= 0xFFFF) {
                        enqueueKdi(KokageProtocol.CMD_UNICODE_CHAR, ch.toShort(), 0f, 0f)
                    } else {
                        val chars = Character.toChars(ch)
                        for (c in chars) {
                            enqueueKdi(KokageProtocol.CMD_UNICODE_CHAR, c.code.toShort(), 0f, 0f)
                        }
                    }
                    releaseAllLatchedModifiers()
                    return true
                }
            }
        }
        return super.dispatchKeyEvent(event)
    }

    private fun isModifierVk(vk: Int): Boolean =
        vk == 0xA0 || vk == 0xA1 || vk == 0xA2 || vk == 0xA3 || vk == 0xA4 || vk == 0xA5 || vk == 0x5B || vk == 0x5C

    private fun mapAndroidKeyToVk(keyCode: Int): Pair<Int, Boolean>? {
        if (keyCode in KeyEvent.KEYCODE_A..KeyEvent.KEYCODE_Z) {
            return (0x41 + (keyCode - KeyEvent.KEYCODE_A)) to false
        }
        if (keyCode in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9) {
            return (0x30 + (keyCode - KeyEvent.KEYCODE_0)) to false
        }
        if (keyCode in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F12) {
            return (0x70 + (keyCode - KeyEvent.KEYCODE_F1)) to false
        }
        return when (keyCode) {
            KeyEvent.KEYCODE_DEL -> 0x08 to false
            KeyEvent.KEYCODE_TAB -> 0x09 to false
            KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> 0x0D to (keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER)
            KeyEvent.KEYCODE_SHIFT_LEFT -> 0xA0 to false
            KeyEvent.KEYCODE_SHIFT_RIGHT -> 0xA1 to false
            KeyEvent.KEYCODE_CTRL_LEFT -> 0xA2 to false
            KeyEvent.KEYCODE_CTRL_RIGHT -> 0xA3 to true
            KeyEvent.KEYCODE_ALT_LEFT -> 0xA4 to false
            KeyEvent.KEYCODE_ALT_RIGHT -> 0xA5 to true
            KeyEvent.KEYCODE_META_LEFT -> 0x5B to true
            KeyEvent.KEYCODE_META_RIGHT -> 0x5C to true
            KeyEvent.KEYCODE_CAPS_LOCK -> 0x14 to false
            KeyEvent.KEYCODE_ESCAPE -> 0x1B to false
            KeyEvent.KEYCODE_SPACE -> 0x20 to false
            KeyEvent.KEYCODE_PAGE_UP -> 0x21 to true
            KeyEvent.KEYCODE_PAGE_DOWN -> 0x22 to true
            KeyEvent.KEYCODE_MOVE_END -> 0x23 to true
            KeyEvent.KEYCODE_MOVE_HOME -> 0x24 to true
            KeyEvent.KEYCODE_DPAD_LEFT -> 0x25 to true
            KeyEvent.KEYCODE_DPAD_UP -> 0x26 to true
            KeyEvent.KEYCODE_DPAD_RIGHT -> 0x27 to true
            KeyEvent.KEYCODE_DPAD_DOWN -> 0x28 to true
            KeyEvent.KEYCODE_INSERT -> 0x2D to true
            KeyEvent.KEYCODE_FORWARD_DEL -> 0x2E to true
            KeyEvent.KEYCODE_SEMICOLON -> 0xBA to false
            KeyEvent.KEYCODE_EQUALS -> 0xBB to false
            KeyEvent.KEYCODE_COMMA -> 0xBC to false
            KeyEvent.KEYCODE_MINUS -> 0xBD to false
            KeyEvent.KEYCODE_PERIOD -> 0xBE to false
            KeyEvent.KEYCODE_SLASH -> 0xBF to false
            KeyEvent.KEYCODE_GRAVE -> 0xC0 to false
            KeyEvent.KEYCODE_LEFT_BRACKET -> 0xDB to false
            KeyEvent.KEYCODE_BACKSLASH -> 0xDC to false
            KeyEvent.KEYCODE_RIGHT_BRACKET -> 0xDD to false
            KeyEvent.KEYCODE_APOSTROPHE -> 0xDE to false
            KeyEvent.KEYCODE_ZENKAKU_HANKAKU -> 0x19 to false
            KeyEvent.KEYCODE_HENKAN -> 0x1C to false
            KeyEvent.KEYCODE_MUHENKAN -> 0x1D to false
            KeyEvent.KEYCODE_KATAKANA_HIRAGANA, KeyEvent.KEYCODE_KANA -> 0x15 to false
            KeyEvent.KEYCODE_EISU -> 0xF0 to false
            KeyEvent.KEYCODE_YEN -> 0xDC to false
            KeyEvent.KEYCODE_RO -> 0xE2 to false
            else -> null
        }
    }

    private fun enqueueKdi(cmd: Short, btn: Short, nx: Float, ny: Float) {
        sendQueue.offer(KokageProtocol.buildKdiPacket(cmd, btn, nx, ny))
    }

    private fun startStreamLoop() {
        netThread = Thread {
            try { Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY) } catch (_: Exception) {}
            var payloadBuf = ByteArray(524288)
            var consecutiveFailures = 0
            while (!stopFlag.get() && surfaceReady) {
                val connAlive = AtomicBoolean(true)
                var sock: Socket? = null
                var localSendThread: Thread? = null
                var shouldCloseWindow = false
                try {
                    val s = Socket()
                    s.connect(InetSocketAddress(hostIp, hostPort), 5000)
                    s.tcpNoDelay = true
                    s.soTimeout = 3000
                    sock = s
                    streamSocket = s

                    val encId = URLEncoder.encode(srcId, "UTF-8")
                    val encTok = URLEncoder.encode(token, "UTF-8")
                    val isUsbNow = currentIsUsb || hostIp == "127.0.0.1"
                    val effectiveBitrate = if (!isUsbNow && reqBitrate > 60_000_000) 50_000_000 else reqBitrate
                    val req = (
                        "GET /stream?type=$srcType&id=$encId&fps=$reqFps&bitrate=$effectiveBitrate&codec=$reqCodec&token=$encTok HTTP/1.1\r\n" +
                            "Host: $hostIp:$hostPort\r\n\r\n"
                        ).toByteArray(Charsets.US_ASCII)
                    val out: OutputStream = s.getOutputStream()
                    out.write(req)
                    out.flush()

                    localSendThread = Thread {
                        try {
                            while (!stopFlag.get() && connAlive.get() && !s.isClosed) {
                                val pkt = sendQueue.poll(250, TimeUnit.MILLISECONDS) ?: continue
                                out.write(pkt)
                                out.flush()
                            }
                        } catch (_: Exception) {
                        }
                    }.apply { isDaemon = true; start() }
                    sendThread = localSendThread

                    val input = BufferedInputStream(s.getInputStream(), 65536)
                    val httpBuf = ByteArray(4096)
                    var httpLen = 0
                    var headerDone = false
                    while (!headerDone && httpLen < httpBuf.size) {
                        val b = input.read()
                        if (b < 0) break
                        httpBuf[httpLen++] = b.toByte()
                        if (httpLen >= 4 &&
                            httpBuf[httpLen - 4] == '\r'.code.toByte() &&
                            httpBuf[httpLen - 3] == '\n'.code.toByte() &&
                            httpBuf[httpLen - 2] == '\r'.code.toByte() &&
                            httpBuf[httpLen - 1] == '\n'.code.toByte()
                        ) {
                            headerDone = true
                        }
                    }
                    val httpResp = String(httpBuf, 0, httpLen, Charsets.US_ASCII)
                    if (!headerDone || !httpResp.contains("200 OK")) {
                        if (httpResp.contains("404") || httpResp.contains("401") || httpResp.contains("403")) {
                            shouldCloseWindow = true
                        } else {
                            mainHandler.post { statsText.text = "接続失敗 (再試行中...)" }
                        }
                    } else {
                        consecutiveFailures = 0
                        needKeyframe = true
                        enqueueKdi(KokageProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
                        enqueueKdi(KokageProtocol.CMD_WINDOW_FOCUS, if (hasWindowFocus()) 1 else 0, 0f, 0f)

                        val hdrBytes = ByteArray(24)
                        var statBytes = 0L
                        var statLastMs = System.currentTimeMillis()

                        while (!stopFlag.get() && surfaceReady) {
                            if (!KokageProtocol.readExact(input, hdrBytes, 24)) break
                            val bb = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)
                            val magic = bb.getInt()
                            if (magic != KokageProtocol.KDV1_MAGIC) break
                            val flags = bb.getShort().toInt() and 0xFFFF
                            val w = bb.getShort().toInt() and 0xFFFF
                            val h = bb.getShort().toInt() and 0xFFFF
                            bb.getShort() // reserved
                            val ptsUs = bb.getLong()
                            val payloadLen = bb.getInt()
                            if (payloadLen <= 0 || payloadLen > 16 * 1024 * 1024) break

                            if (payloadLen > payloadBuf.size) {
                                var nextSz = payloadBuf.size
                                while (nextSz < payloadLen) nextSz *= 2
                                payloadBuf = ByteArray(nextSz)
                            }
                            if (!KokageProtocol.readExact(input, payloadBuf, payloadLen)) break

                            val isKey = (flags and KokageProtocol.FLAG_KEYFRAME) != 0
                            val resChanged = (flags and KokageProtocol.FLAG_RES_CHANGED) != 0
                            val isHevc = (flags and KokageProtocol.FLAG_HEVC) != 0
                            val is10Bit = (flags and KokageProtocol.FLAG_10BIT) != 0
                            if ((codec == null || resChanged || w != codecWidth || h != codecHeight || isHevc != codecIsHevc || is10Bit != codecIs10Bit) && isKey) {
                                if (isHevc) {
                                    val csd0 = KokageProtocol.extractHevcCsd0(payloadBuf, payloadLen)
                                    if (csd0 != null) {
                                        configureHevcCodec(w, h, csd0, is10Bit)
                                    }
                                } else {
                                    val (sps, pps) = KokageProtocol.extractSpsPps(payloadBuf, payloadLen)
                                    if (sps != null && pps != null) {
                                        configureAvcCodec(w, h, sps, pps)
                                    }
                                }
                            }

                            feedDecoder(payloadBuf, payloadLen, ptsUs, isKey)

                            statBytes += payloadLen
                            val nowMs = System.currentTimeMillis()
                            if (nowMs - statLastMs >= 1000) {
                                val elapsedMs = (nowMs - statLastMs).coerceAtLeast(1L)
                                val rendered = renderedFrames.getAndSet(0)
                                val fpsVal = rendered * 1000.0 / elapsedMs
                                val mbpsVal = (statBytes * 8.0) / (elapsedMs * 1000.0)
                                val avgDecMs: Double
                                synchronized(decTimeLock) {
                                    avgDecMs = if (decCount > 0) (decAccumNs / 1_000_000.0) / decCount else 0.0
                                    decAccumNs = 0L
                                    decCount = 0
                                }
                                val codecTag = when {
                                    codecIsHevc && codecIs10Bit -> "HEVC10"
                                    codecIsHevc -> "HEVC"
                                    else -> "H264"
                                }
                                val linkTag = if (currentIsUsb || hostIp == "127.0.0.1") "USB" else "Wi-Fi"
                                val msg = String.format("[%s] %s %dx%d | %.0f fps | %.1f Mbps | dec %.1fms", linkTag, codecTag, codecWidth, codecHeight, fpsVal, mbpsVal, avgDecMs)
                                android.util.Log.i("KokageDesk", "STATS [$srcType:$srcId] $msg")
                                mainHandler.post { statsText.text = msg }
                                statBytes = 0
                                statLastMs = nowMs

                                statsTickCount++
                                if (!(currentIsUsb || hostIp == "127.0.0.1") &&
                                    (statsTickCount % 4 == 0) &&
                                    !pendingHandover &&
                                    usbUpgradeProbing.compareAndSet(false, true)
                                ) {
                                    Thread({
                                        try {
                                            val usbHost = KokageProtocol.fetchHostInfo("127.0.0.1", KokageProtocol.DEFAULT_TCP_PORT, 200, "usb")
                                            if (usbHost != null && !stopFlag.get() && !(currentIsUsb || hostIp == "127.0.0.1")) {
                                                android.util.Log.i("KokageDesk", "USB bridge detected while streaming on Wi-Fi, upgrading to 127.0.0.1")
                                                AudioBridge.notifyTransportSwitched("127.0.0.1", token, applicationContext, usbHost.hostId)
                                                onTransportUpdated("127.0.0.1", token, true)
                                            }
                                        } catch (_: Exception) {
                                        } finally {
                                            usbUpgradeProbing.set(false)
                                        }
                                    }, "usb-upgrade-probe").apply { isDaemon = true }.start()
                                }
                            }
                        }
                        if (!stopFlag.get() && surfaceReady && !shouldCloseWindow) {
                            mainHandler.post {
                                statsText.text = if (pendingHandover) "接続経路を切替中..." else "切断 — 再接続中..."
                            }
                        }
                    }
                } catch (e: Exception) {
                    if (!stopFlag.get()) {
                        mainHandler.post { statsText.text = "再接続中..." }
                    }
                } finally {
                    connAlive.set(false)
                    try { sock?.close() } catch (_: Exception) {}
                    if (streamSocket === sock) {
                        streamSocket = null
                    }
                    try { localSendThread?.join(300) } catch (_: Exception) {}
                }

                if (stopFlag.get() || !surfaceReady) break
                if (shouldCloseWindow) {
                    mainHandler.post { finishAndRemoveTask() }
                    break
                }

                var sourceMissing = false
                var hostReachable = false
                val wasHandover = pendingHandover
                pendingHandover = false
                if (token.isNotEmpty() && hostIp.isNotEmpty()) {
                    try {
                        val src = KokageProtocol.fetchSources(hostIp, hostPort, token)
                        hostReachable = true
                        val stillPresent = if (srcType == "monitor") {
                            src.monitors.any { it.id == srcId || it.device == srcId }
                        } else {
                            src.windows.any { it.id == srcId }
                        }
                        if (!stillPresent) {
                            sourceMissing = true
                        }
                    } catch (_: Exception) {
                        if (hostId.isNotEmpty()) {
                            val prefs = getSharedPreferences("kokage_desk_prefs", MODE_PRIVATE)
                            val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == hostId }
                            val probeList = (listOf("127.0.0.1") + (saved?.addresses ?: emptyList()))
                                .filter { it.isNotEmpty() }
                                .distinct()
                            val matches = ArrayList<DiscoveredHost>()
                            for (candIp in probeList) {
                                val info = KokageProtocol.fetchHostInfo(candIp, hostPort, 450)
                                if (info != null && (hostId.startsWith("ip:") || info.hostId == hostId)) {
                                    matches.add(info)
                                }
                            }
                            val best = matches.minByOrNull { HostDiscovery.transportRank(it) }
                            if (best != null) {
                                val oldIp = hostIp
                                val newTok = HostStore.findTokenByIdOrIp(prefs, hostId, best.ip, saved?.addresses ?: emptyList()) ?: token
                                hostIp = best.ip
                                currentIsUsb = best.isUsbWired || best.ip == "127.0.0.1"
                                token = newTok
                                if (best.ip != oldIp) {
                                    AudioBridge.notifyTransportSwitched(best.ip, newTok, applicationContext, hostId)
                                }
                                try {
                                    val src2 = KokageProtocol.fetchSources(hostIp, hostPort, token)
                                    hostReachable = true
                                    val stillPresent = if (srcType == "monitor") {
                                        src2.monitors.any { it.id == srcId || it.device == srcId }
                                    } else {
                                        src2.windows.any { it.id == srcId }
                                    }
                                    if (!stillPresent) sourceMissing = true
                                } catch (_: Exception) {}
                            }
                        }
                    }
                }

                if (sourceMissing) {
                    mainHandler.post { finishAndRemoveTask() }
                    break
                }

                if (!hostReachable && !wasHandover) {
                    consecutiveFailures++
                    if (wasRestoredFromKill && consecutiveFailures >= 2) {
                        mainHandler.post { finishAndRemoveTask() }
                        break
                    }
                    if (consecutiveFailures >= 3) {
                        mainHandler.post { statsText.text = "ホスト未応答 — USB/Wi-Fi待機中... ($consecutiveFailures)" }
                    }
                } else {
                    consecutiveFailures = 0
                }

                try {
                    Thread.sleep(if (hostReachable) 350L else 800L)
                } catch (_: InterruptedException) {
                    break
                }
            }
            netThread = null
        }.apply { isDaemon = true; start() }
    }

    private fun requestXrSpatialPixelSize(rawW: Int, rawH: Int) {
        if (rawW <= 0 || rawH <= 0) return
        var targetW = rawW.coerceAtLeast(800)
        var targetH = rawH.coerceAtLeast(480)
        val maxW = 3408
        val maxH = 2396
        if (targetW > maxW || targetH > maxH) {
            val scale = minOf(maxW.toFloat() / targetW.toFloat(), maxH.toFloat() / targetH.toFloat())
            targetW = (targetW * scale).toInt().coerceAtLeast(800)
            targetH = (targetH * scale).toInt().coerceAtLeast(480)
        }
        try {
            val extClass = try {
                Class.forName("android.extensions.xr.XrExtensions")
            } catch (_: Throwable) {
                Class.forName("com.android.extensions.xr.XrExtensions")
            }
            val ext = extClass.getDeclaredConstructor().newInstance()
            val setMethod = extClass.methods.firstOrNull {
                it.name == "setMainWindowSize" && it.parameterTypes.size == 5
            } ?: return
            val consumerIface = setMethod.parameterTypes[4]
            val consumerProxy = java.lang.reflect.Proxy.newProxyInstance(
                consumerIface.classLoader,
                arrayOf(consumerIface)
            ) { _, method, args ->
                if (method.name == "accept") {
                    android.util.Log.i("KokageDesk", "XrExtensions.setMainWindowSize($targetW x $targetH) -> ${args?.firstOrNull()}")
                }
                null
            }
            setMethod.invoke(ext, this, targetW, targetH, mainExecutor, consumerProxy)
        } catch (t: Throwable) {
            android.util.Log.w("KokageDesk", "XrExtensions.setMainWindowSize unavailable: ${t.message}")
        }
    }

    private fun selectLowLatencyDecoder(mime: String): Pair<MediaCodec, String> {
        val list = MediaCodecList(MediaCodecList.ALL_CODECS).codecInfos
        var bestInfo: MediaCodecInfo? = null
        var bestScore = -1
        for (info in list) {
            if (info.isEncoder) continue
            if (!info.supportedTypes.any { it.equals(mime, ignoreCase = true) }) continue
            val isHw = if (Build.VERSION.SDK_INT >= 29) info.isHardwareAccelerated else !info.name.startsWith("OMX.google.", true) && !info.name.startsWith("c2.android.", true)
            if (!isHw) continue
            var score = 10
            val caps = try { info.getCapabilitiesForType(mime) } catch (_: Exception) { null }
            val hasLowLat = caps?.isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_LowLatency) == true
            if (hasLowLat) score += 100
            if (info.name.startsWith("c2.qti.", true)) score += 40
            if (info.name.contains("low_latency", true)) score += 20
            if (score > bestScore) {
                bestScore = score
                bestInfo = info
            }
        }
        if (bestInfo != null) {
            val mc = MediaCodec.createByCodecName(bestInfo.name)
            android.util.Log.i("KokageDesk", "Selected decoder: ${bestInfo.name} ($mime)")
            return mc to bestInfo.name
        }
        val mc = MediaCodec.createDecoderByType(mime)
        android.util.Log.i("KokageDesk", "Selected decoder: ${mc.name} ($mime)")
        return mc to mc.name
    }

    private fun applyLowLatencyFormat(fmt: MediaFormat, decoderName: String) {
        fmt.setInteger(MediaFormat.KEY_LOW_LATENCY, 1)
        fmt.setInteger(MediaFormat.KEY_PRIORITY, 0)
        fmt.setInteger(MediaFormat.KEY_OPERATING_RATE, Short.MAX_VALUE.toInt())
        fmt.setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT709)
        if (decoderName.contains("qti", ignoreCase = true) || decoderName.contains("qcom", ignoreCase = true)) {
            fmt.setInteger("vendor.qti-ext-dec-low-latency.enable", 1)
            fmt.setInteger("vendor.qti-ext-dec-picture-order.enable", if (decoderName.startsWith("c2.", ignoreCase = true)) 1 else 0)
            fmt.setInteger("vendor.qti-ext-dec-frame-drop.enable", 1)
            fmt.setInteger("vendor.qti-ext-output-sw-fence-enable.value", 1)
            fmt.setInteger("vendor.qti-ext-output-fence.enable", 1)
            fmt.setInteger("vendor.qti-ext-output-fence.fence_type", 1)
        }
    }

    private fun configureHevcCodec(w: Int, h: Int, csd0: ByteArray, is10Bit: Boolean) {
        val surf = activeOutputSurface() ?: return
        releaseCodec()
        try {
            val (mc, decName) = selectLowLatencyDecoder("video/hevc")
            val fmt = MediaFormat.createVideoFormat("video/hevc", w, h).apply {
                setByteBuffer("csd-0", ByteBuffer.wrap(csd0))
                applyLowLatencyFormat(this, decName)
            }
            mc.configure(fmt, surf, null, 0)
            mc.start()
            try {
                mc.setParameters(Bundle().apply {
                    putInt(MediaCodec.PARAMETER_KEY_LOW_LATENCY, 1)
                    putInt("priority", 0)
                })
            } catch (_: Exception) {}
            synchronized(codecLock) {
                codec = mc
                codecWidth = w
                codecHeight = h
                codecIsHevc = true
                codecIs10Bit = is10Bit
                needKeyframe = true
                startDrainThreadLocked(mc)
            }
            onCodecConfigured(w, h)
        } catch (e: Exception) {
            android.util.Log.e("KokageDesk", "HEVC configure failed (10bit=$is10Bit): ${e.message}")
            releaseCodec()
            if (is10Bit && reqCodec == "hevc10") {
                reqCodec = "hevc"
                pendingHandover = true
                Thread { try { streamSocket?.close() } catch (_: Exception) {} }.start()
            }
        }
    }

    private fun configureAvcCodec(w: Int, h: Int, sps: ByteArray, pps: ByteArray) {
        val surf = activeOutputSurface() ?: return
        releaseCodec()
        try {
            val (mc, decName) = selectLowLatencyDecoder("video/avc")
            val fmt = MediaFormat.createVideoFormat("video/avc", w, h).apply {
                setByteBuffer("csd-0", ByteBuffer.wrap(sps))
                setByteBuffer("csd-1", ByteBuffer.wrap(pps))
                applyLowLatencyFormat(this, decName)
            }
            mc.configure(fmt, surf, null, 0)
            mc.start()
            try {
                mc.setParameters(Bundle().apply {
                    putInt(MediaCodec.PARAMETER_KEY_LOW_LATENCY, 1)
                    putInt("priority", 0)
                })
            } catch (_: Exception) {}
            synchronized(codecLock) {
                codec = mc
                codecWidth = w
                codecHeight = h
                codecIsHevc = false
                codecIs10Bit = false
                needKeyframe = true
                startDrainThreadLocked(mc)
            }
            onCodecConfigured(w, h)
        } catch (e: Exception) {
            android.util.Log.e("KokageDesk", "AVC configure failed: ${e.message}")
            releaseCodec()
        }
    }

    private fun onCodecConfigured(w: Int, h: Int) {
        mainHandler.post {
            surfaceView.holder.setFixedSize(w, h)
            updateSurfaceAspectRatio()
            if (w != lastAppliedXrW || h != lastAppliedXrH) {
                lastAppliedXrW = w
                lastAppliedXrH = h
                requestXrSpatialPixelSize(w, h)
            }
        }
    }

    private fun startDrainThreadLocked(mc: MediaCodec) {
        codecRunning.set(true)
        drainThread = Thread {
            try { Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY) } catch (_: Exception) {}
            val info = MediaCodec.BufferInfo()
            while (codecRunning.get() && !stopFlag.get()) {
                try {
                    var outIdx = mc.dequeueOutputBuffer(info, 16_000)
                    while (outIdx >= 0) {
                        val outNow = System.nanoTime()
                        val outPts = info.presentationTimeUs
                        synchronized(decTimeLock) {
                            for (k in 0 until 64) {
                                if (submitPtsUs[k] == outPts && submitNano[k] > 0L) {
                                    decAccumNs += (outNow - submitNano[k]).coerceAtLeast(0L)
                                    decCount++
                                    submitNano[k] = 0L
                                    break
                                }
                            }
                        }
                        mc.releaseOutputBuffer(outIdx, true)
                        renderedFrames.incrementAndGet()
                        outIdx = mc.dequeueOutputBuffer(info, 0)
                    }
                } catch (_: IllegalStateException) {
                    break
                } catch (_: Exception) {
                    if (!codecRunning.get() || stopFlag.get()) break
                }
            }
        }.apply {
            name = "KokageCodecDrain"
            isDaemon = true
            start()
        }
    }

    private fun feedDecoder(payload: ByteArray, length: Int, ptsUs: Long, isKey: Boolean) {
        val mc = synchronized(codecLock) { codec } ?: return
        if (needKeyframe) {
            if (!isKey) return
            needKeyframe = false
        }
        try {
            var inIdx = -1
            var tries = 0
            while (tries < 20 && !stopFlag.get() && codecRunning.get()) {
                inIdx = mc.dequeueInputBuffer(10_000)
                if (inIdx >= 0) break
                tries++
            }
            if (inIdx >= 0) {
                val buf = mc.getInputBuffer(inIdx)
                buf?.clear()
                buf?.put(payload, 0, length)
                synchronized(decTimeLock) {
                    val slot = (submitIdx++) and 63
                    submitPtsUs[slot] = ptsUs
                    submitNano[slot] = System.nanoTime()
                }
                val flags = if (isKey) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0
                mc.queueInputBuffer(inIdx, 0, length, ptsUs, flags)
            } else {
                needKeyframe = true
                enqueueKdi(KokageProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
            }
        } catch (_: Exception) {
            needKeyframe = true
            enqueueKdi(KokageProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
        }
    }

    private fun releaseCodec() {
        codecRunning.set(false)
        val dt = drainThread
        drainThread = null
        if (dt != null && dt !== Thread.currentThread()) {
            try { dt.join(200) } catch (_: Exception) {}
        }
        synchronized(codecLock) {
            try { codec?.stop() } catch (_: Exception) {}
            try { codec?.release() } catch (_: Exception) {}
            codec = null
            needKeyframe = true
        }
    }
}
