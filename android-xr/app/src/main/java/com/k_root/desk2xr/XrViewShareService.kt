package com.k_root.desk2xr

import android.Manifest
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioPlaybackCaptureConfiguration
import android.media.AudioRecord
import android.media.AudioTimestamp
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.Process
import android.os.SystemClock
import android.util.Log
import android.view.Surface
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread

/**
 * Foreground MediaProjection service streaming AURA's view to a paired PC host over HTTP KDV1.
 * Each session owns an isolated [SessionResources] object released strictly by its own worker thread.
 */
class XrViewShareService : Service() {
    companion object {
        private const val TAG = "Desk2XR-XrViewSvc"
        private const val CHANNEL_ID = "desk2xr_xr_view"
        private const val NOTIF_ID = 4102
        private const val KDV1_MAGIC = 0x4B445631
        private const val KDV_FLAG_KEYFRAME = 0x0001
        private const val KDV_FLAG_STOP = 0x0010
        private const val KDV_FLAG_XRVIEW_EXCL_CAPTURE = 0x0040
        private const val KDV_FLAG_XRVIEW_EXCL_VALID = 0x0080
        private const val KDV_FLAG_XRVIEW_AUDIO_PCM = 0x0400
        private const val KDV_FLAG_XRVIEW_LANG_UTF8 = 0x0800
        private const val AUDIO_SRC_PLAYBACK = 0x0001
        private const val AUDIO_SRC_MIC = 0x0002

        const val ACTION_START = "com.k_root.desk2xr.action.START_XR_VIEW"
        const val ACTION_STOP = "com.k_root.desk2xr.action.STOP_XR_VIEW"
        const val EXTRA_RESULT_CODE = "result_code"
        const val EXTRA_RESULT_DATA = "result_data"
        const val EXTRA_HOST_IP = "host_ip"
        const val EXTRA_HOST_PORT = "host_port"
        const val EXTRA_HOST_TOKEN = "host_token"
        const val EXTRA_HOST_ID = "host_id"
        const val EXTRA_HOST_NAME = "host_name"
        const val EXTRA_WIDTH = "stream_width"
        const val EXTRA_HEIGHT = "stream_height"
        const val EXTRA_DENSITY_DPI = "stream_density_dpi"
        const val EXTRA_FPS = "stream_fps"
        const val EXTRA_BITRATE_BPS = "stream_bitrate_bps"
        const val EXTRA_EXCLUDE_CAPTURE = "exclude_capture"
        const val EXTRA_SESSION_GEN = "session_gen"
    }

    private class SessionResources(
        val gen: Long,
        val projection: MediaProjection,
        val cbThread: HandlerThread,
    ) {
        val stopping = AtomicBoolean(false)
        @Volatile var socket: Socket? = null
        @Volatile var readerThread: Thread? = null
        @Volatile var audioThread: Thread? = null
        @Volatile var audioRecord: AudioRecord? = null
        @Volatile var virtualDisplay: VirtualDisplay? = null
        @Volatile var mediaCodec: MediaCodec? = null
        @Volatile var inputSurface: Surface? = null
        @Volatile var projectionCallback: MediaProjection.Callback? = null

        fun requestStop() {
            stopping.set(true)
            try {
                socket?.close()
            } catch (_: Throwable) {
            }
        }

        fun releaseAll() {
            stopping.set(true)
            AudioBridge.setXrViewMicTapListener(null)
            AudioBridge.setXrViewOtherSpeakerTap(null)
            try {
                audioRecord?.stop()
            } catch (_: Throwable) {
            }
            try {
                audioRecord?.release()
            } catch (_: Throwable) {
            }
            audioRecord = null
            try {
                virtualDisplay?.release()
            } catch (_: Throwable) {
            }
            virtualDisplay = null

            try {
                mediaCodec?.stop()
            } catch (_: Throwable) {
            }
            try {
                mediaCodec?.release()
            } catch (_: Throwable) {
            }
            mediaCodec = null

            try {
                inputSurface?.release()
            } catch (_: Throwable) {
            }
            inputSurface = null

            val cb = projectionCallback
            projectionCallback = null
            try {
                if (cb != null) projection.unregisterCallback(cb)
            } catch (_: Throwable) {
            }
            try {
                projection.stop()
            } catch (_: Throwable) {
            }

            try {
                socket?.close()
            } catch (_: Throwable) {
            }
            socket = null

            try {
                cbThread.quitSafely()
            } catch (_: Throwable) {
            }
        }
    }

    private val lifecycleLock = Any()
    @Volatile
    private var activeGen: Long = 0L
    @Volatile
    private var activeSession: SessionResources? = null
    @Volatile
    private var workerThread: Thread? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent == null || intent.action == ACTION_STOP) {
            XrViewShareController.stop(this)
            stopSelf()
            return START_NOT_STICKY
        }

        val hostIp = intent.getStringExtra(EXTRA_HOST_IP) ?: ""
        val hostPort = intent.getIntExtra(EXTRA_HOST_PORT, Desk2XRProtocol.DEFAULT_TCP_PORT)
        val token = intent.getStringExtra(EXTRA_HOST_TOKEN) ?: ""
        val hostId = intent.getStringExtra(EXTRA_HOST_ID) ?: ""
        val hostName = intent.getStringExtra(EXTRA_HOST_NAME) ?: hostIp
        val width = (intent.getIntExtra(EXTRA_WIDTH, XrViewShareController.DEFAULT_WIDTH).coerceIn(640, 3840) and 1.inv())
        val height = (intent.getIntExtra(EXTRA_HEIGHT, XrViewShareController.DEFAULT_HEIGHT).coerceIn(360, 2400) and 1.inv())
        val densityDpi = intent.getIntExtra(EXTRA_DENSITY_DPI, XrViewShareController.DEFAULT_DENSITY_DPI).coerceIn(120, 480)
        val fps = intent.getIntExtra(EXTRA_FPS, XrViewShareController.DEFAULT_FPS).coerceIn(15, 72)
        val bitrateBps = intent.getIntExtra(EXTRA_BITRATE_BPS, XrViewShareController.DEFAULT_BITRATE_BPS)
            .coerceIn(2_000_000, 40_000_000)
        val initialExclude = intent.getBooleanExtra(EXTRA_EXCLUDE_CAPTURE, false)
        val resultCode = intent.getIntExtra(EXTRA_RESULT_CODE, Int.MIN_VALUE)
        val gen = intent.getLongExtra(EXTRA_SESSION_GEN, 0L)

        @Suppress("DEPRECATION")
        val resultData: Intent? = if (Build.VERSION.SDK_INT >= 33) {
            intent.getParcelableExtra(EXTRA_RESULT_DATA, Intent::class.java)
        } else {
            intent.getParcelableExtra(EXTRA_RESULT_DATA)
        }

        val notif = buildForegroundNotification(hostName)
        ServiceCompat.startForeground(
            this,
            NOTIF_ID,
            notif,
            ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
        )

        if (hostIp.isEmpty() || token.isEmpty() || resultData == null || resultCode == Int.MIN_VALUE) {
            XrViewShareController.onPushServiceStopped(gen, "invalid_params")
            stopForeground(STOP_FOREGROUND_REMOVE)
            stopSelf()
            return START_NOT_STICKY
        }

        stopAndJoinPreviousWorker()

        val mpm = getSystemService(MEDIA_PROJECTION_SERVICE) as? MediaProjectionManager
        val mp = mpm?.getMediaProjection(resultCode, resultData)
        if (mp == null) {
            XrViewShareController.onPushServiceStopped(gen, "projection_denied")
            stopForeground(STOP_FOREGROUND_REMOVE)
            stopSelf()
            return START_NOT_STICKY
        }

        val cbThread = HandlerThread("Desk2XR-XrView-CB").apply { start() }
        val res = SessionResources(gen, mp, cbThread)
        val cbHandler = Handler(cbThread.looper)
        val cb = object : MediaProjection.Callback() {
            override fun onStop() {
                Log.i(TAG, "MediaProjection stopped by system")
                res.requestStop()
            }
        }
        res.projectionCallback = cb
        mp.registerCallback(cb, cbHandler)

        synchronized(lifecycleLock) {
            activeGen = gen
            activeSession = res
            workerThread = thread(start = true, name = "Desk2XR-XrView-Push-$gen") {
                runPushLoop(
                    res = res,
                    cbHandler = cbHandler,
                    hostIp = hostIp,
                    hostPort = hostPort,
                    token = token,
                    hostId = hostId,
                    hostName = hostName,
                    width = width,
                    height = height,
                    densityDpi = densityDpi,
                    fps = fps,
                    bitrateBps = bitrateBps,
                    initialExclude = initialExclude,
                )
            }
        }

        return START_NOT_STICKY
    }

    private fun stopAndJoinPreviousWorker() {
        val prevSession: SessionResources?
        val prevWorker: Thread?
        synchronized(lifecycleLock) {
            prevSession = activeSession
            prevWorker = workerThread
        }
        prevSession?.requestStop()
        if (prevWorker != null && prevWorker !== Thread.currentThread()) {
            try {
                prevWorker.join(1000L)
            } catch (_: Throwable) {
            }
        }
    }

    private fun configureAvcEncoder(
        width: Int,
        height: Int,
        fps: Int,
        bitrateBps: Int,
        useLowLatencyHints: Boolean,
    ): MediaCodec {
        val fmt = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height).apply {
            setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)
            setInteger(MediaFormat.KEY_BIT_RATE, bitrateBps)
            setInteger(MediaFormat.KEY_FRAME_RATE, fps)
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1)
            setLong(MediaFormat.KEY_REPEAT_PREVIOUS_FRAME_AFTER, 100_000L)
            if (useLowLatencyHints) {
                setInteger(MediaFormat.KEY_PRIORITY, 0)
                setInteger(MediaFormat.KEY_PROFILE, MediaCodecInfo.CodecProfileLevel.AVCProfileHigh)
                val level = if (width.toLong() * height.toLong() > 1920L * 1088L) {
                    MediaCodecInfo.CodecProfileLevel.AVCLevel5
                } else {
                    MediaCodecInfo.CodecProfileLevel.AVCLevel42
                }
                setInteger(MediaFormat.KEY_LEVEL, level)
                setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT709)
                setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO)
                setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_LIMITED)
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    setInteger(MediaFormat.KEY_LOW_LATENCY, 1)
                }
            }
        }
        val codec = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_VIDEO_AVC)
        try {
            codec.configure(fmt, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            return codec
        } catch (t: Throwable) {
            try {
                codec.release()
            } catch (_: Throwable) {
            }
            throw t
        }
    }

    private fun currentExcludeFlags(): Int {
        val excl = XrViewShareController.liveExcludeFromPcCapture
        return KDV_FLAG_XRVIEW_EXCL_VALID or (if (excl) KDV_FLAG_XRVIEW_EXCL_CAPTURE else 0)
    }

    private fun runPushLoop(
        res: SessionResources,
        cbHandler: Handler,
        hostIp: String,
        hostPort: Int,
        token: String,
        hostId: String,
        hostName: String,
        width: Int,
        height: Int,
        densityDpi: Int,
        fps: Int,
        bitrateBps: Int,
        initialExclude: Boolean,
    ) {
        var errorDetail: String? = null
        var csdBytes: ByteArray? = null
        val gen = res.gen

        try {
            val sock = Socket()
            sock.tcpNoDelay = true
            sock.connect(InetSocketAddress(hostIp, hostPort), 3000)
            sock.soTimeout = 5000
            res.socket = sock

            var lastSentLang = AppI18n.resolvedCode(this)
            val encodedLang = java.net.URLEncoder.encode(lastSentLang, "UTF-8")
            val os = BufferedOutputStream(sock.getOutputStream(), 65536)
            val txLock = Any()
            val req = buildString {
                append("GET /xr_view?mode=push")
                append("&w=").append(width)
                append("&h=").append(height)
                append("&fps=").append(fps)
                append("&bitrate=").append(bitrateBps)
                append("&excl=").append(if (initialExclude) "1" else "0")
                append("&lang=").append(encodedLang)
                append(" HTTP/1.1\r\n")
                append("Host: ").append(hostIp).append(":").append(hostPort).append("\r\n")
                append("Authorization: Bearer ").append(token).append("\r\n")
                append("X-Desk2XR-XrView-Client-Caps: audio1,stat1,idr1,lang1\r\n")
                append("Connection: keep-alive\r\n\r\n")
            }
            os.write(req.toByteArray(Charsets.UTF_8))
            os.flush()

            val bis = BufferedInputStream(sock.getInputStream())
            val statusLine = readLineAscii(bis)
            val respHeaders = readHeadersMap(bis)
            if (!statusLine.contains(" 200 ")) {
                errorDetail = statusLine.ifEmpty { "http_error" }
                return
            }
            val hostCaps = respHeaders["x-desk2xr-xrview-caps"].orEmpty().lowercase()
            val hostHasAudio1 = hostCaps.contains("audio1")
            val hostHasLang1 = hostCaps.contains("lang1")

            sock.soTimeout = 0
            res.readerThread = thread(start = true, name = "Desk2XR-XrView-Rx-$gen") {
                val buf = ByteArray(128)
                var lineAcc = ""
                var stopTail = ""
                while (!res.stopping.get() && XrViewShareController.isCurrentGeneration(gen)) {
                    val n = try {
                        bis.read(buf)
                    } catch (_: Throwable) {
                        -1
                    }
                    if (n <= 0) break
                    val chunkStr = String(buf, 0, n, Charsets.US_ASCII)
                    stopTail += chunkStr
                    if (stopTail.contains("STOP")) break
                    if (stopTail.length > 3) {
                        stopTail = stopTail.takeLast(3)
                    }
                    lineAcc += chunkStr
                    var nlIdx = lineAcc.indexOf('\n')
                    while (nlIdx >= 0) {
                        val line = lineAcc.substring(0, nlIdx).trim()
                        lineAcc = lineAcc.substring(nlIdx + 1)
                        when {
                            line == "STOP" -> {
                                res.requestStop()
                                break
                            }
                            line == "IDR" -> {
                                try {
                                    res.mediaCodec?.setParameters(Bundle().apply {
                                        putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0)
                                    })
                                } catch (_: Throwable) {
                                }
                            }
                            line.startsWith("STAT ") -> {
                                updateNotificationForRemoteStat(hostName, line)
                            }
                        }
                        nlIdx = lineAcc.indexOf('\n')
                    }
                    if (lineAcc.length > 256) lineAcc = ""
                }
                res.requestStop()
            }

            val codec = try {
                configureAvcEncoder(width, height, fps, bitrateBps, useLowLatencyHints = true)
            } catch (t: Throwable) {
                Log.w(TAG, "Low-latency encoder config rejected (${t.message}), retrying standard config")
                configureAvcEncoder(width, height, fps, bitrateBps, useLowLatencyHints = false)
            }
            res.mediaCodec = codec
            val surf = codec.createInputSurface()
            res.inputSurface = surf
            codec.start()

            val vd = res.projection.createVirtualDisplay(
                "Desk2XR-XrView",
                width,
                height,
                densityDpi,
                DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,
                surf,
                null,
                cbHandler
            )
            res.virtualDisplay = vd

            XrViewShareController.onPushServiceRunning(gen, hostName)

            // Phase P3: Unified AudioPlaybackCapture (excluding our own UID) + other connected hosts' speaker tap + shared AudioBridge mic tap
            if (hostHasAudio1 &&
                Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q &&
                ContextCompat.checkSelfPermission(this, Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
            ) {
                startUnifiedAudioThread(res, gen, os, txLock, hostId, hostIp, token)
            }

            val bufInfo = MediaCodec.BufferInfo()
            val hdrBuf = ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN)
            var lastTxMs = SystemClock.elapsedRealtime()
            var lastSentExcl = initialExclude

            fun sendLangIfChanged() {
                if (!hostHasLang1) return
                val curLang = AppI18n.resolvedCode(this)
                if (curLang.isNotEmpty() && curLang != lastSentLang) {
                    val langBytes = curLang.toByteArray(Charsets.UTF_8)
                    if (langBytes.size in 1..32) {
                        synchronized(txLock) {
                            hdrBuf.clear()
                            hdrBuf.putInt(KDV1_MAGIC)
                            hdrBuf.putShort(KDV_FLAG_XRVIEW_LANG_UTF8.toShort())
                            hdrBuf.putShort(0)
                            hdrBuf.putShort(0)
                            hdrBuf.putShort(0)
                            hdrBuf.putLong(0L)
                            hdrBuf.putInt(langBytes.size)
                            os.write(hdrBuf.array())
                            os.write(langBytes)
                            os.flush()
                        }
                        lastSentLang = curLang
                        lastTxMs = SystemClock.elapsedRealtime()
                    }
                }
            }

            while (!res.stopping.get() && XrViewShareController.isCurrentGeneration(gen)) {
                sendLangIfChanged()
                val idx = codec.dequeueOutputBuffer(bufInfo, 50_000L)
                if (idx == MediaCodec.INFO_TRY_AGAIN_LATER || idx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    sendLangIfChanged()
                    val nowMs = SystemClock.elapsedRealtime()
                    val curExcl = XrViewShareController.liveExcludeFromPcCapture
                    val exclChanged = (curExcl != lastSentExcl)
                    if (exclChanged || nowMs - lastTxMs >= 1000L) {
                        synchronized(txLock) {
                            hdrBuf.clear()
                            hdrBuf.putInt(KDV1_MAGIC)
                            hdrBuf.putShort(currentExcludeFlags().toShort())
                            hdrBuf.putShort(width.toShort())
                            hdrBuf.putShort(height.toShort())
                            hdrBuf.putShort(0)
                            hdrBuf.putLong(0L)
                            hdrBuf.putInt(0)
                            os.write(hdrBuf.array())
                            os.flush()
                        }
                        lastTxMs = nowMs
                        lastSentExcl = curExcl
                    }
                    continue
                }
                if (idx < 0) continue
                try {
                    val outBuf = codec.getOutputBuffer(idx)
                    if (outBuf != null && bufInfo.size > 0) {
                        outBuf.position(bufInfo.offset)
                        outBuf.limit(bufInfo.offset + bufInfo.size)
                        val chunk = ByteArray(bufInfo.size)
                        outBuf.get(chunk)

                        if ((bufInfo.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) {
                            csdBytes = chunk
                        } else {
                            val isKey = (bufInfo.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0
                            val payload = if (isKey && csdBytes != null && !startsWithSps(chunk)) {
                                ByteArray(csdBytes!!.size + chunk.size).also { dst ->
                                    System.arraycopy(csdBytes!!, 0, dst, 0, csdBytes!!.size)
                                    System.arraycopy(chunk, 0, dst, csdBytes!!.size, chunk.size)
                                }
                            } else {
                                chunk
                            }

                            val curExcl = XrViewShareController.liveExcludeFromPcCapture
                            val flags = (if (isKey) KDV_FLAG_KEYFRAME else 0) or currentExcludeFlags()
                            synchronized(txLock) {
                                hdrBuf.clear()
                                hdrBuf.putInt(KDV1_MAGIC)
                                hdrBuf.putShort(flags.toShort())
                                hdrBuf.putShort(width.toShort())
                                hdrBuf.putShort(height.toShort())
                                hdrBuf.putShort(0)
                                hdrBuf.putLong(bufInfo.presentationTimeUs)
                                hdrBuf.putInt(payload.size)
                                os.write(hdrBuf.array())
                                os.write(payload)
                                os.flush()
                            }
                            lastTxMs = SystemClock.elapsedRealtime()
                            lastSentExcl = curExcl
                        }
                    }
                } finally {
                    codec.releaseOutputBuffer(idx, false)
                }
            }

            try {
                synchronized(txLock) {
                    hdrBuf.clear()
                    hdrBuf.putInt(KDV1_MAGIC)
                    hdrBuf.putShort(KDV_FLAG_STOP.toShort())
                    hdrBuf.putShort(0)
                    hdrBuf.putShort(0)
                    hdrBuf.putShort(0)
                    hdrBuf.putLong(0L)
                    hdrBuf.putInt(0)
                    os.write(hdrBuf.array())
                    os.flush()
                }
            } catch (_: Throwable) {
            }
        } catch (t: Throwable) {
            if (!res.stopping.get() && XrViewShareController.isCurrentGeneration(gen)) {
                Log.w(TAG, "Push loop error: ${t.message}")
                errorDetail = t.javaClass.simpleName
            }
        } finally {
            res.releaseAll()
            try {
                res.audioThread?.join(250L)
            } catch (_: Throwable) {
            }
            try {
                res.readerThread?.join(250L)
            } catch (_: Throwable) {
            }
            val isLatest = synchronized(lifecycleLock) {
                val match = (activeSession === res)
                if (match) {
                    activeSession = null
                    workerThread = null
                }
                match && activeGen == gen
            }
            XrViewShareController.onPushServiceStopped(gen, errorDetail)
            if (isLatest) {
                stopForeground(STOP_FOREGROUND_REMOVE)
                stopSelf()
            }
        }
    }

    private class OtherHostStereoRing(private val capacityFrames: Int = 9600) {
        private val lock = Any()
        private val buf = ShortArray(capacityFrames * 2)
        private var wrFrame = 0
        private var rdFrame = 0
        private var availFrames = 0
        private var primed = false
        private var lastL = 0
        private var lastR = 0
        @Volatile
        var lastWriteUptimeMs: Long = 0L

        fun pushPcm16LeStereo(bytes: ByteArray, byteLen: Int) {
            val frames = byteLen / 4
            if (frames <= 0) return
            val nowMs = SystemClock.uptimeMillis()
            synchronized(lock) {
                if (lastWriteUptimeMs > 0L && (nowMs - lastWriteUptimeMs) > 250L) {
                    wrFrame = 0
                    rdFrame = 0
                    availFrames = 0
                    primed = false
                    lastL = 0
                    lastR = 0
                }
                lastWriteUptimeMs = nowMs
                var b = 0
                for (i in 0 until frames) {
                    if (b + 3 >= byteLen) break
                    val l = ((bytes[b].toInt() and 0xFF) or (bytes[b + 1].toInt() shl 8)).toShort()
                    val r = ((bytes[b + 2].toInt() and 0xFF) or (bytes[b + 3].toInt() shl 8)).toShort()
                    b += 4
                    val wOff = wrFrame * 2
                    buf[wOff] = l
                    buf[wOff + 1] = r
                    wrFrame = (wrFrame + 1) % capacityFrames
                    if (availFrames < capacityFrames) {
                        availFrames++
                    } else {
                        rdFrame = (rdFrame + 1) % capacityFrames
                    }
                }
                // Cap accumulated drift backlog: >100ms -> trim down to 50ms cushion
                if (availFrames > 4800) {
                    val drop = availFrames - 2400
                    rdFrame = (rdFrame + drop) % capacityFrames
                    availFrames = 2400
                }
            }
        }

        fun mixInto(accumFloat: FloatArray, frames: Int): Boolean {
            synchronized(lock) {
                if (!primed) {
                    if (availFrames < 1440) return false // 30ms jitter cushion
                    primed = true
                }
                var mixedAny = false
                for (f in 0 until frames) {
                    val dstIdx = f * 2
                    if (availFrames > 0) {
                        val rOff = rdFrame * 2
                        val l = buf[rOff].toInt()
                        val r = buf[rOff + 1].toInt()
                        rdFrame = (rdFrame + 1) % capacityFrames
                        availFrames--
                        accumFloat[dstIdx] += l.toFloat()
                        accumFloat[dstIdx + 1] += r.toFloat()
                        lastL = l
                        lastR = r
                        mixedAny = true
                    } else {
                        // Fade out smoothly over 16 frames on underrun to avoid clicks
                        val remain = frames - f
                        val fadeLen = minOf(16, remain)
                        for (k in 0 until fadeLen) {
                            val g = 1.0f - (k.toFloat() / fadeLen.toFloat())
                            val fi = (f + k) * 2
                            accumFloat[fi] += lastL.toFloat() * g
                            accumFloat[fi + 1] += lastR.toFloat() * g
                        }
                        lastL = 0
                        lastR = 0
                        primed = false
                        break
                    }
                }
                return mixedAny
            }
        }
    }

    private fun startUnifiedAudioThread(
        res: SessionResources,
        gen: Long,
        os: BufferedOutputStream,
        txLock: Any,
        targetHostId: String,
        targetHostIp: String,
        targetToken: String,
    ) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return
        res.audioThread = thread(start = true, name = "Desk2XR-XrView-Audio-$gen") {
            val sampleRate = 48000
            val framesPerChunk = 960 // 20ms stereo @ 48kHz
            val stereoBytes = framesPerChunk * 2 * 2
            val minBuf = AudioRecord.getMinBufferSize(
                sampleRate,
                AudioFormat.CHANNEL_IN_STEREO,
                AudioFormat.ENCODING_PCM_16BIT
            ).coerceAtLeast(stereoBytes * 4)

            val micLock = Any()
            val micRing = ShortArray(sampleRate / 2) // 500ms mono ring
            var micWr = 0
            var micRd = 0
            var micAvail = 0
            val micLastUptimeMs = java.util.concurrent.atomic.AtomicLong(0L)

            val otherRings = java.util.concurrent.ConcurrentHashMap<String, OtherHostStereoRing>()

            AudioBridge.setXrViewOtherSpeakerTap { sHostKey, sIp, sTok, routeId, pcmBytes, byteLen ->
                if (res.stopping.get() || byteLen < 4) return@setXrViewOtherSpeakerTap
                // Strictly exclude the receiving PC so its own audio is never echoed back via AURA
                val isSelf = (targetHostId.isNotEmpty() && sHostKey == targetHostId) ||
                    (targetToken.isNotEmpty() && sTok == targetToken) ||
                    (targetHostId.isEmpty() && targetHostIp.isNotEmpty() && sIp == targetHostIp)
                if (isSelf) return@setXrViewOtherSpeakerTap
                val ringKey = "$sHostKey#$routeId"
                val ring = otherRings[ringKey] ?: run {
                    if (otherRings.size >= 24) return@setXrViewOtherSpeakerTap
                    otherRings.computeIfAbsent(ringKey) { OtherHostStereoRing() }
                }
                ring.pushPcm16LeStereo(pcmBytes, byteLen)
            }

            AudioBridge.setXrViewMicTapListener { frameBytes, offset, monoSamples ->
                if (res.stopping.get() || monoSamples <= 0) return@setXrViewMicTapListener
                synchronized(micLock) {
                    var idx = offset
                    for (i in 0 until monoSamples) {
                        if (idx + 1 >= frameBytes.size) break
                        val lo = frameBytes[idx].toInt() and 0xFF
                        val hi = frameBytes[idx + 1].toInt() shl 8
                        val s = (hi or lo).toShort()
                        micRing[micWr] = s
                        micWr = (micWr + 1) % micRing.size
                        if (micAvail < micRing.size) {
                            micAvail++
                        } else {
                            micRd = (micRd + 1) % micRing.size
                        }
                        idx += 2
                    }
                    micLastUptimeMs.set(SystemClock.uptimeMillis())
                }
            }

            var rec: AudioRecord? = null
            try {
                // Critical: exclude our own UID so Desk2XR's receiving PC speaker AudioTrack is never echoed back!
                val capCfg = AudioPlaybackCaptureConfiguration.Builder(res.projection)
                    .addMatchingUsage(AudioAttributes.USAGE_MEDIA)
                    .addMatchingUsage(AudioAttributes.USAGE_GAME)
                    .addMatchingUsage(AudioAttributes.USAGE_UNKNOWN)
                    .excludeUid(Process.myUid())
                    .build()

                val audioFmt = AudioFormat.Builder()
                    .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .setSampleRate(sampleRate)
                    .setChannelMask(AudioFormat.CHANNEL_IN_STEREO)
                    .build()

                rec = AudioRecord.Builder()
                    .setAudioPlaybackCaptureConfig(capCfg)
                    .setAudioFormat(audioFmt)
                    .setBufferSizeInBytes(minBuf)
                    .build()
                res.audioRecord = rec
                rec.startRecording()

                val pcmShorts = ShortArray(framesPerChunk * 2)
                val mixAcc = FloatArray(framesPerChunk * 2)
                val outPayload = ByteArray(stereoBytes)
                val micOutPayload = ByteArray(framesPerChunk * 2 * 2)
                val hdrBuf = ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN)
                val ts = AudioTimestamp()

                while (!res.stopping.get() && XrViewShareController.isCurrentGeneration(gen)) {
                    val readShorts = rec.read(pcmShorts, 0, pcmShorts.size, AudioRecord.READ_BLOCKING)
                    if (readShorts <= 0) continue
                    val gotFrames = readShorts / 2
                    if (gotFrames <= 0) continue

                    // Mix audio from other connected Desk2XR hosts (excluding the receiving PC) into AURA App playback
                    if (otherRings.isNotEmpty()) {
                        val sampleCount = gotFrames * 2
                        for (i in 0 until sampleCount) {
                            mixAcc[i] = pcmShorts[i].toFloat()
                        }
                        val nowUptime = SystemClock.uptimeMillis()
                        var mixedAnyOther = false
                        val it = otherRings.entries.iterator()
                        while (it.hasNext()) {
                            val entry = it.next()
                            val ring = entry.value
                            val ageMs = nowUptime - ring.lastWriteUptimeMs
                            if (ageMs <= 400L) {
                                if (ring.mixInto(mixAcc, gotFrames)) {
                                    mixedAnyOther = true
                                }
                            } else if (ageMs > 5000L) {
                                it.remove()
                            }
                        }
                        if (mixedAnyOther) {
                            for (i in 0 until sampleCount) {
                                var v = mixAcc[i]
                                val av = kotlin.math.abs(v)
                                if (av > 26000.0f) {
                                    val sgn = if (v >= 0.0f) 1.0f else -1.0f
                                    v = sgn * (26000.0f + 6767.0f * kotlin.math.tanh((av - 26000.0f) / 6767.0f))
                                }
                                pcmShorts[i] = v.toInt().coerceIn(-32768, 32767).toShort()
                            }
                        }
                    }

                    val ptsUs = try {
                        if (rec.getTimestamp(ts, AudioTimestamp.TIMEBASE_MONOTONIC) == AudioRecord.SUCCESS && ts.nanoTime > 0L) {
                            ts.nanoTime / 1000L
                        } else {
                            SystemClock.elapsedRealtimeNanos() / 1000L
                        }
                    } catch (_: Throwable) {
                        SystemClock.elapsedRealtimeNanos() / 1000L
                    }

                    // 1. Send AURA app playback + other connected hosts (stereo, AUDIO_SRC_PLAYBACK = 0x0001)
                    val payloadBytes = gotFrames * 4
                    var b = 0
                    for (i in 0 until gotFrames * 2) {
                        val s = pcmShorts[i].toInt()
                        outPayload[b++] = (s and 0xFF).toByte()
                        outPayload[b++] = ((s ushr 8) and 0xFF).toByte()
                    }

                    // 2. Drain pure AURA mic tap (mono, AUDIO_SRC_MIC = 0x0002) separately for independent PC mixer control
                    var micCount = 0
                    synchronized(micLock) {
                        val maxMic = framesPerChunk * 2
                        while (micAvail > 0 && micCount < maxMic) {
                            val ms = micRing[micRd].toInt()
                            micRd = (micRd + 1) % micRing.size
                            micAvail--
                            val mb = micCount * 2
                            micOutPayload[mb] = (ms and 0xFF).toByte()
                            micOutPayload[mb + 1] = ((ms ushr 8) and 0xFF).toByte()
                            micCount++
                        }
                    }
                    val micBytes = micCount * 2

                    synchronized(txLock) {
                        hdrBuf.clear()
                        hdrBuf.putInt(KDV1_MAGIC)
                        hdrBuf.putShort(KDV_FLAG_XRVIEW_AUDIO_PCM.toShort())
                        hdrBuf.putShort(sampleRate.toShort())
                        hdrBuf.putShort(2) // stereo
                        hdrBuf.putShort(AUDIO_SRC_PLAYBACK.toShort())
                        hdrBuf.putLong(ptsUs)
                        hdrBuf.putInt(payloadBytes)
                        os.write(hdrBuf.array())
                        os.write(outPayload, 0, payloadBytes)

                        if (micBytes > 0) {
                            hdrBuf.clear()
                            hdrBuf.putInt(KDV1_MAGIC)
                            hdrBuf.putShort(KDV_FLAG_XRVIEW_AUDIO_PCM.toShort())
                            hdrBuf.putShort(sampleRate.toShort())
                            hdrBuf.putShort(1) // mono
                            hdrBuf.putShort(AUDIO_SRC_MIC.toShort())
                            hdrBuf.putLong(ptsUs)
                            hdrBuf.putInt(micBytes)
                            os.write(hdrBuf.array())
                            os.write(micOutPayload, 0, micBytes)
                        }
                        os.flush()
                    }
                }
            } catch (t: Throwable) {
                if (!res.stopping.get()) {
                    Log.w(TAG, "Unified audio capture unavailable: ${t.message}")
                }
            } finally {
                AudioBridge.setXrViewOtherSpeakerTap(null)
                AudioBridge.setXrViewMicTapListener(null)
                try {
                    rec?.stop()
                } catch (_: Throwable) {
                }
                try {
                    rec?.release()
                } catch (_: Throwable) {
                }
                if (res.audioRecord === rec) res.audioRecord = null
            }
        }
    }

    private fun updateNotificationForRemoteStat(hostName: String, statLine: String) {
        try {
            val isRec = statLine.contains("REC=1")
            val isLive = statLine.contains("LIVE=1")
            val isAi = statLine.contains("AI=1")
            val badges = buildList {
                if (isLive) add("LIVE")
                if (isRec) add("REC")
                if (isAi) add("AI")
            }
            val nm = getSystemService(NOTIFICATION_SERVICE) as NotificationManager
            val st = AppI18n.s(this)
            val title = if (badges.isNotEmpty()) {
                "[${badges.joinToString(" · ")}] ${st.xrViewNotifTitle}"
            } else {
                st.xrViewNotifTitle
            }
            val stopIntent = Intent(this, XrViewShareService::class.java).apply { action = ACTION_STOP }
            val stopPending = PendingIntent.getService(
                this, 0, stopIntent, PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
            )
            val notif = NotificationCompat.Builder(this, CHANNEL_ID)
                .setSmallIcon(android.R.drawable.presence_video_online)
                .setContentTitle(title)
                .setContentText(AppI18n.fmt(st.xrViewNotifTextFmt, hostName))
                .setOngoing(true)
                .addAction(0, st.xrViewStopBtn, stopPending)
                .build()
            nm.notify(NOTIF_ID, notif)
        } catch (_: Throwable) {
        }
    }

    private fun readHeadersMap(bis: BufferedInputStream): Map<String, String> {
        val map = mutableMapOf<String, String>()
        while (true) {
            val line = readLineAscii(bis)
            if (line.isEmpty()) break
            val colon = line.indexOf(':')
            if (colon > 0) {
                val k = line.substring(0, colon).trim().lowercase()
                val v = line.substring(colon + 1).trim()
                map[k] = v
            }
        }
        return map
    }

    private fun startsWithSps(data: ByteArray): Boolean {
        if (data.size < 5) return false
        return data[0] == 0.toByte() && data[1] == 0.toByte() &&
            ((data[2] == 0.toByte() && data[3] == 1.toByte() && (data[4].toInt() and 0x1F) == 7) ||
                (data[2] == 1.toByte() && (data[3].toInt() and 0x1F) == 7))
    }

    override fun onDestroy() {
        stopAndJoinPreviousWorker()
        super.onDestroy()
    }

    private fun buildForegroundNotification(hostName: String): Notification {
        val nm = getSystemService(NOTIFICATION_SERVICE) as NotificationManager
        val ch = NotificationChannel(
            CHANNEL_ID,
            "Desk2XR AURA View",
            NotificationManager.IMPORTANCE_LOW
        )
        nm.createNotificationChannel(ch)

        val stopIntent = Intent(this, XrViewShareService::class.java).apply {
            action = ACTION_STOP
        }
        val stopPending = PendingIntent.getService(
            this,
            0,
            stopIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )

        val st = AppI18n.s(this)
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(android.R.drawable.presence_video_online)
            .setContentTitle(st.xrViewNotifTitle)
            .setContentText(AppI18n.fmt(st.xrViewNotifTextFmt, hostName))
            .setOngoing(true)
            .addAction(0, st.xrViewStopBtn, stopPending)
            .build()
    }

    private fun readLineAscii(bis: BufferedInputStream): String {
        val sb = StringBuilder()
        while (sb.length < 1024) {
            val b = bis.read()
            if (b < 0) break
            if (b == '\n'.code) break
            if (b != '\r'.code) sb.append(b.toChar())
        }
        return sb.toString()
    }

    private fun skipHeaders(bis: BufferedInputStream) {
        val line = StringBuilder()
        while (true) {
            line.clear()
            while (line.length < 4096) {
                val b = bis.read()
                if (b < 0) return
                if (b == '\n'.code) break
                if (b != '\r'.code) line.append(b.toChar())
            }
            if (line.isEmpty()) return
        }
    }
}
