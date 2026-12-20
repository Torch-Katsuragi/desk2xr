package com.k_root.desk2xr

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.SystemClock
import android.util.Log
import android.view.Surface
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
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

            val os = BufferedOutputStream(sock.getOutputStream(), 65536)
            val req = buildString {
                append("GET /xr_view?mode=push")
                append("&w=").append(width)
                append("&h=").append(height)
                append("&fps=").append(fps)
                append("&bitrate=").append(bitrateBps)
                append("&excl=").append(if (initialExclude) "1" else "0")
                append(" HTTP/1.1\r\n")
                append("Host: ").append(hostIp).append(":").append(hostPort).append("\r\n")
                append("Authorization: Bearer ").append(token).append("\r\n")
                append("Connection: keep-alive\r\n\r\n")
            }
            os.write(req.toByteArray(Charsets.UTF_8))
            os.flush()

            val bis = BufferedInputStream(sock.getInputStream())
            val statusLine = readLineAscii(bis)
            skipHeaders(bis)
            if (!statusLine.contains(" 200 ")) {
                errorDetail = statusLine.ifEmpty { "http_error" }
                return
            }

            sock.soTimeout = 0
            res.readerThread = thread(start = true, name = "Desk2XR-XrView-Rx-$gen") {
                val buf = ByteArray(64)
                var stopTail = ""
                while (!res.stopping.get() && XrViewShareController.isCurrentGeneration(gen)) {
                    val n = try {
                        bis.read(buf)
                    } catch (_: Throwable) {
                        -1
                    }
                    if (n <= 0) break
                    stopTail += String(buf, 0, n, Charsets.US_ASCII)
                    if (stopTail.contains("STOP")) break
                    if (stopTail.length > 3) {
                        stopTail = stopTail.takeLast(3)
                    }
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

            val bufInfo = MediaCodec.BufferInfo()
            val hdrBuf = ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN)
            var lastTxMs = SystemClock.elapsedRealtime()
            var lastSentExcl = initialExclude

            while (!res.stopping.get() && XrViewShareController.isCurrentGeneration(gen)) {
                val idx = codec.dequeueOutputBuffer(bufInfo, 50_000L)
                if (idx == MediaCodec.INFO_TRY_AGAIN_LATER || idx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    val nowMs = SystemClock.elapsedRealtime()
                    val curExcl = XrViewShareController.liveExcludeFromPcCapture
                    val exclChanged = (curExcl != lastSentExcl)
                    if (exclChanged || nowMs - lastTxMs >= 1000L) {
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
                            lastTxMs = SystemClock.elapsedRealtime()
                            lastSentExcl = curExcl
                        }
                    }
                } finally {
                    codec.releaseOutputBuffer(idx, false)
                }
            }

            try {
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
