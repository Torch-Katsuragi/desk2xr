package com.k_root.kokage_desk

import android.annotation.SuppressLint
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
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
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

class StreamWindowActivity : AppCompatActivity(), SurfaceHolder.Callback {

    private lateinit var rootFrame: FrameLayout
    private lateinit var surfaceView: SurfaceView
    private lateinit var hudBar: LinearLayout
    private lateinit var hudToggleBtn: Button
    private lateinit var titleText: TextView
    private lateinit var statsText: TextView
    private lateinit var touchToggleBtn: Button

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
    private val submitPtsUs = LongArray(64)
    private val submitNano = LongArray(64)
    private var submitIdx = 0
    private val decTimeLock = Any()
    private var decAccumNs = 0L
    private var decCount = 0
    private var codecWidth = 0
    private var codecHeight = 0
    private var codecIsHevc = false
    private var lastAppliedXrW = 0
    private var lastAppliedXrH = 0

    private var touchInputEnabled = false
    private var streamUriStr = ""
    private var hostIp = ""
    private var hostPort = KokageProtocol.DEFAULT_TCP_PORT
    private var token = ""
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
        hudBar.visibility = View.GONE
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        wasRestoredFromKill = (savedInstanceState != null)
        hostIp = intent.getStringExtra("ip") ?: ""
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
        streamUriStr = intent.dataString ?: StreamWindowRegistry.buildUri(hostIp, srcType, srcId).toString()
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

    override fun onDestroy() {
        super.onDestroy()
        stopFlag.set(true)
        StreamWindowRegistry.unregister(streamUriStr, this)
        mainHandler.removeCallbacks(hideHudRunnable)
        try { streamSocket?.close() } catch (_: Exception) {}
        releaseCodec()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        enqueueKdi(KokageProtocol.CMD_WINDOW_FOCUS, if (hasFocus) 1 else 0, 0f, 0f)
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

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
            holder.addCallback(this@StreamWindowActivity)
            setOnTouchListener { v, ev ->
                if (!touchInputEnabled) return@setOnTouchListener false
                val w = v.width.coerceAtLeast(1).toFloat()
                val h = v.height.coerceAtLeast(1).toFloat()
                val nx = (ev.x / w).coerceIn(0f, 1f)
                val ny = (ev.y / h).coerceIn(0f, 1f)
                when (ev.actionMasked) {
                    MotionEvent.ACTION_DOWN -> enqueueKdi(KokageProtocol.CMD_MOUSE_DOWN, 1, nx, ny)
                    MotionEvent.ACTION_MOVE -> enqueueKdi(KokageProtocol.CMD_MOUSE_MOVE, 0, nx, ny)
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> enqueueKdi(KokageProtocol.CMD_MOUSE_UP, 1, nx, ny)
                }
                true
            }
        }
        rootFrame.addView(surfaceView)

        hudBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setBackgroundColor(Color.parseColor("#CC0F172A"))
            setPadding(dp(12), dp(6), dp(12), dp(6))
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP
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
        touchToggleBtn = makeHudBtn("閲覧のみ", "#334155") {
            touchInputEnabled = !touchInputEnabled
            touchToggleBtn.text = if (touchInputEnabled) "タッチ操作 ON" else "閲覧のみ"
            touchToggleBtn.setBackgroundColor(
                Color.parseColor(if (touchInputEnabled) "#0284C7" else "#334155")
            )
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
        hudBar.addView(spacer(6))
        hudBar.addView(nativeSizeBtn)
        hudBar.addView(spacer(6))
        hudBar.addView(resyncBtn)
        hudBar.addView(spacer(6))
        hudBar.addView(closeBtn)
        rootFrame.addView(hudBar)

        hudToggleBtn = makeHudBtn("HUD", "#881E293B") {
            if (hudBar.visibility == View.VISIBLE) {
                hudBar.visibility = View.GONE
            } else {
                hudBar.visibility = View.VISIBLE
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
                    val req = (
                        "GET /stream?type=$srcType&id=$encId&fps=$reqFps&bitrate=$reqBitrate&codec=$reqCodec&token=$encTok HTTP/1.1\r\n" +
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
                            if ((codec == null || resChanged || w != codecWidth || h != codecHeight || isHevc != codecIsHevc) && isKey) {
                                if (isHevc) {
                                    val csd0 = KokageProtocol.extractHevcCsd0(payloadBuf, payloadLen)
                                    if (csd0 != null) {
                                        configureHevcCodec(w, h, csd0)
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
                                val codecTag = if (codecIsHevc) "HEVC" else "H264"
                                val msg = String.format("%s %dx%d | %.0f fps | %.1f Mbps | dec %.1fms", codecTag, codecWidth, codecHeight, fpsVal, mbpsVal, avgDecMs)
                                android.util.Log.i("KokageDesk", "STATS [$srcType:$srcId] $msg")
                                mainHandler.post { statsText.text = msg }
                                statBytes = 0
                                statLastMs = nowMs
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
                    }
                }

                if (sourceMissing) {
                    mainHandler.post { finishAndRemoveTask() }
                    break
                }

                if (!hostReachable) {
                    consecutiveFailures++
                    if (wasRestoredFromKill && consecutiveFailures >= 2) {
                        mainHandler.post { finishAndRemoveTask() }
                        break
                    }
                    if (consecutiveFailures > 15) {
                        mainHandler.post { statsText.text = "ホスト未応答 (再試行中...)" }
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

    private fun configureHevcCodec(w: Int, h: Int, csd0: ByteArray) {
        val surf = currentSurface ?: return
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
                needKeyframe = true
                startDrainThreadLocked(mc)
            }
            onCodecConfigured(w, h)
        } catch (e: Exception) {
            android.util.Log.e("KokageDesk", "HEVC configure failed: ${e.message}")
            releaseCodec()
        }
    }

    private fun configureAvcCodec(w: Int, h: Int, sps: ByteArray, pps: ByteArray) {
        val surf = currentSurface ?: return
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
