package com.k_root.desk2xr

import android.annotation.SuppressLint
import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.util.Log
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.EOFException
import java.lang.ref.WeakReference
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread
import kotlin.math.abs

object AudioBridge {
    private const val TAG = "Desk2XRAudio"
    private const val KDA1_MAGIC = 0x4B444131
    private const val TYPE_SPEAKER = 1
    private const val TYPE_MIC = 2
    private const val SAMPLE_RATE = 48000
    private const val MIC_CHUNK_BYTES = 1920 // 20ms of 48kHz mono PCM16 (960 samples * 2 bytes)

    private val sessions = ConcurrentHashMap<String, HostAudioSession>()
    private val volumeByHost = ConcurrentHashMap<String, Int>()
    private val primaryMonitorByHost = ConcurrentHashMap<String, String>()
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val mainHandler = Handler(Looper.getMainLooper())

    @Volatile
    var defaultVolumePercent: Int = 100
        private set

    @Volatile
    var mutePcOn: Boolean = true
        private set

    @Volatile
    var lastSelectedHostId: String = ""
        private set

    val speakerOn: Boolean
        get() = sessions.values.any { it.speakerOn }

    val micOn: Boolean
        get() = sessions.values.any { it.micOn }

    val volumePercent: Int
        get() = getVolumePercent(lastSelectedHostId)

    val currentHostId: String
        get() = sessions.keys.firstOrNull() ?: ""

    val currentHostName: String
        get() = sessions.values.firstOrNull { it.speakerOn || it.micOn }?.hostName ?: ""

    init {
        StreamWindowRegistry.addListener { onStreamWindowsChanged() }
    }

    private fun onStreamWindowsChanged() {
        for (s in sessions.values) {
            s.checkPanelAnchorChanged()
        }
    }

    fun addListener(l: () -> Unit) {
        listeners.add(l)
    }

    fun removeListener(l: () -> Unit) {
        listeners.remove(l)
    }

    private fun notifyListeners() {
        val dispatch = Runnable {
            for (l in listeners) {
                try {
                    l.invoke()
                } catch (_: Throwable) {
                }
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            dispatch.run()
        } else {
            mainHandler.post(dispatch)
        }
    }

    fun updatePrimaryMonitorForHost(hostKey: String, primaryMonitorId: String?) {
        if (hostKey.isEmpty()) return
        val next = primaryMonitorId ?: ""
        val prev = primaryMonitorByHost.put(hostKey, next) ?: ""
        if (prev != next) {
            sessions[hostKey]?.checkPanelAnchorChanged()
        }
    }

    fun getVolumePercent(hostKey: String = ""): Int {
        if (hostKey.isNotEmpty()) {
            volumeByHost[hostKey]?.let { return it }
        }
        return defaultVolumePercent
    }

    fun setVolumePercent(pct: Int, hostKey: String = "", notify: Boolean = true) {
        val clamped = pct.coerceIn(0, 200)
        if (hostKey.isNotEmpty()) {
            volumeByHost[hostKey] = clamped
            lastSelectedHostId = hostKey
        } else {
            defaultVolumePercent = clamped
        }
        if (notify) {
            notifyListeners()
        }
    }

    fun setMutePcPref(mute: Boolean) {
        mutePcOn = mute
        notifyListeners()
    }

    fun isSpeakerOn(hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        return sessions[hostKey]?.speakerOn == true
    }

    fun isMicOn(hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        return sessions[hostKey]?.micOn == true
    }

    fun isActiveForHost(hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        val s = sessions[hostKey] ?: return false
        return s.speakerOn || s.micOn
    }

    fun isActiveForOtherHost(hostKey: String): Boolean {
        return sessions.entries.any { (k, s) -> k != hostKey && (s.speakerOn || s.micOn) }
    }

    fun isMicActiveOnOtherHost(hostKey: String): Boolean {
        return sessions.entries.any { (k, s) -> k != hostKey && s.micOn }
    }

    fun activeMicHostName(): String {
        val entry = sessions.entries.firstOrNull { it.value.micOn } ?: return ""
        return entry.value.hostName.ifEmpty { entry.key }
    }

    fun otherActiveAudioHostNames(excludeHostKey: String): List<String> {
        return sessions.entries
            .filter { (k, s) -> k != excludeHostKey && (s.speakerOn || s.micOn) }
            .map { (k, s) -> s.hostName.ifEmpty { k } }
    }

    fun updateConfig(
        ip: String,
        port: Int,
        token: String,
        spk: Boolean,
        mic: Boolean,
        mutePc: Boolean,
        context: Context? = null,
        hostId: String = "",
        hostName: String = ""
    ) {
        val key = hostId.ifEmpty { ip }
        if (key.isEmpty()) return
        lastSelectedHostId = key
        mutePcOn = mutePc

        // Microphone capture stays exclusive to a single target PC so speech is never
        // unknowingly broadcast to multiple computers simultaneously.
        if (mic) {
            for ((otherKey, other) in sessions.entries) {
                if (otherKey != key && other.micOn) {
                    if (other.speakerOn) {
                        other.reconfigure(other.ip, other.port, other.token, true, false, other.mutePc, other.hostName)
                    } else {
                        sessions.remove(otherKey, other)
                        other.stop()
                    }
                }
            }
        }

        if (!spk && !mic) {
            stopHost(key)
            return
        }

        val existing = sessions[key]
        if (existing != null) {
            existing.reconfigure(ip, port, token, spk, mic, mutePc, hostName)
        } else {
            val session = HostAudioSession(
                hostKey = key,
                ip = ip,
                port = port,
                token = token,
                hostName = hostName,
                speakerOn = spk,
                micOn = mic,
                mutePc = mutePc
            )
            sessions[key] = session
            session.start()
        }
        notifyListeners()
    }

    fun notifyTransportSwitched(
        newIp: String,
        newToken: String,
        context: Context? = null,
        hostId: String = ""
    ) {
        if (newIp.isEmpty()) return
        if (hostId.isNotEmpty()) {
            sessions[hostId]?.onTransportSwitched(newIp, newToken)
        } else {
            for (s in sessions.values) {
                s.onTransportSwitched(newIp, newToken)
            }
        }
    }

    fun stopHost(hostKey: String) {
        if (hostKey.isEmpty()) return
        val removed = sessions.remove(hostKey)
        removed?.stop()
        notifyListeners()
    }

    fun stopAll() {
        val keys = sessions.keys.toList()
        for (k in keys) {
            val removed = sessions.remove(k)
            removed?.stop()
        }
        notifyListeners()
    }

    private class HostAudioSession(
        val hostKey: String,
        @Volatile var ip: String,
        @Volatile var port: Int,
        @Volatile var token: String,
        @Volatile var hostName: String,
        @Volatile var speakerOn: Boolean,
        @Volatile var micOn: Boolean,
        @Volatile var mutePc: Boolean
    ) {
        private val running = AtomicBoolean(false)
        private val rebindTrackFlag = AtomicBoolean(false)
        private val reconnectRequested = AtomicBoolean(false)
        private val writeLock = Any()
        private var workerThread: Thread? = null

        @Volatile
        private var activeSocket: Socket? = null

        @Volatile
        private var boundTrackCtxRef: WeakReference<Context>? = null

        private val envState = FloatArray(1) { 1.0f }

        private fun preferredPanelActivity(): Context? {
            val primaryId = primaryMonitorByHost[hostKey].orEmpty()
            return StreamWindowRegistry.preferredAudioActivityForHost(hostKey, primaryId)
        }

        fun checkPanelAnchorChanged() {
            val desired = preferredPanelActivity()
            val current = boundTrackCtxRef?.get()
            if (desired !== current) {
                rebindTrackFlag.set(true)
            }
        }

        fun start() {
            if (!running.compareAndSet(false, true)) return
            workerThread = thread(name = "Desk2XR-Audio-$hostKey", isDaemon = true) {
                runLoop()
            }
        }

        fun reconfigure(
            newIp: String,
            newPort: Int,
            newToken: String,
            newSpk: Boolean,
            newMic: Boolean,
            newMutePc: Boolean,
            newHostName: String
        ) {
            val changed = ip != newIp ||
                port != newPort ||
                token != newToken ||
                speakerOn != newSpk ||
                micOn != newMic ||
                mutePc != newMutePc
            ip = newIp
            port = newPort
            token = newToken
            speakerOn = newSpk
            micOn = newMic
            mutePc = newMutePc
            if (newHostName.isNotEmpty()) hostName = newHostName
            if (changed) {
                reconnectRequested.set(true)
                closeActiveSocket()
            }
        }

        fun onTransportSwitched(newIp: String, newToken: String) {
            val effTok = if (newToken.isNotEmpty()) newToken else token
            if (ip != newIp || token != effTok) {
                ip = newIp
                token = effTok
                reconnectRequested.set(true)
                closeActiveSocket()
            }
        }

        fun stop() {
            running.set(false)
            closeActiveSocket()
            try {
                workerThread?.interrupt()
            } catch (_: Throwable) {
            }
            workerThread = null
        }

        private fun closeActiveSocket() {
            val sock = activeSocket
            activeSocket = null
            if (sock != null) {
                try {
                    sock.close()
                } catch (_: Throwable) {
                }
            }
        }

        private fun createAudioTrack(): AudioTrack? {
            val minBuf = AudioTrack.getMinBufferSize(
                SAMPLE_RATE,
                AudioFormat.CHANNEL_OUT_STEREO,
                AudioFormat.ENCODING_PCM_16BIT
            ).coerceAtLeast(SAMPLE_RATE / 10 * 4)
            val attrs = AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                .build()
            val fmt = AudioFormat.Builder()
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setSampleRate(SAMPLE_RATE)
                .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                .build()
            val panelCtx = preferredPanelActivity()
            boundTrackCtxRef = panelCtx?.let { WeakReference(it) }
            rebindTrackFlag.set(false)
            return try {
                val tb = AudioTrack.Builder()
                    .setAudioAttributes(attrs)
                    .setAudioFormat(fmt)
                    .setBufferSizeInBytes(minBuf)
                    .setTransferMode(AudioTrack.MODE_STREAM)
                    .setSessionId(AudioManager.AUDIO_SESSION_ID_GENERATE)
                // Spatial audio anchor: only attach an open monitor panel (never LauncherActivity Home).
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S && panelCtx != null) {
                    tb.setContext(panelCtx)
                }
                val track = tb.build()
                track.play()
                track
            } catch (t: Throwable) {
                Log.w(TAG, "AudioTrack init failed for $hostKey: ${t.message}")
                null
            }
        }

        private fun runLoop() {
            var backoffMs = 400L
            while (running.get() && (speakerOn || micOn)) {
                val curIp = ip
                val curPort = port
                val curTok = token
                val curSpk = speakerOn
                val curMic = micOn
                val curMutePc = mutePc
                if (curIp.isEmpty() || (!curSpk && !curMic)) {
                    break
                }
                reconnectRequested.set(false)

                var sock: Socket? = null
                var track: AudioTrack? = null
                val micStop = AtomicBoolean(false)
                var micThread: Thread? = null

                try {
                    val s = Socket()
                    s.tcpNoDelay = true
                    s.connect(InetSocketAddress(curIp, curPort), 4000)
                    s.soTimeout = 15000
                    sock = s
                    activeSocket = s

                    val out = BufferedOutputStream(s.getOutputStream(), 8192)
                    val encTok = URLEncoder.encode(curTok, "UTF-8")
                    val req = "GET /audio?spk=${if (curSpk) 1 else 0}&mic=${if (curMic) 1 else 0}&mute_pc=${if (curMutePc) 1 else 0}&token=$encTok HTTP/1.1\r\n" +
                        "Host: $curIp:$curPort\r\n" +
                        "Connection: keep-alive\r\n\r\n"
                    out.write(req.toByteArray(Charsets.US_ASCII))
                    out.flush()

                    val inStream = BufferedInputStream(s.getInputStream(), 16384)
                    val statusLine = readAsciiLine(inStream) ?: throw EOFException("Empty HTTP response")
                    if (!statusLine.contains(" 200 ")) {
                        throw IllegalStateException("Audio HTTP status: $statusLine")
                    }
                    while (true) {
                        val hdrLine = readAsciiLine(inStream) ?: throw EOFException("Truncated HTTP headers")
                        if (hdrLine.isEmpty()) break
                    }

                    backoffMs = 400L
                    Log.i(TAG, "Connected audio stream host=$hostKey ($curIp:$curPort) spk=$curSpk mic=$curMic")

                    if (curMic) {
                        micThread = startMicThread(out, micStop)
                    }

                    val hdrBytes = ByteArray(8)
                    val hdrBuf = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)
                    var payloadBuf = ByteArray(16384)

                    while (running.get() && !reconnectRequested.get() && (speakerOn || micOn)) {
                        try {
                            readFully(inStream, hdrBytes, 8)
                        } catch (_: SocketTimeoutException) {
                            if (!speakerOn) {
                                continue
                            }
                            throw SocketTimeoutException("Speaker stream timeout")
                        }
                        val magic = hdrBuf.getInt(0)
                        if (magic != KDA1_MAGIC) {
                            throw IllegalStateException("Invalid KDA magic: 0x${Integer.toHexString(magic)}")
                        }
                        val type = hdrBuf.getShort(4).toInt() and 0xFFFF
                        val plen = hdrBuf.getShort(6).toInt() and 0xFFFF
                        if (plen > payloadBuf.size) {
                            payloadBuf = ByteArray(plen)
                        }
                        if (plen > 0) {
                            readFully(inStream, payloadBuf, plen)
                        }
                        if (type == TYPE_SPEAKER && speakerOn && plen >= 4) {
                            if (track == null || rebindTrackFlag.getAndSet(false)) {
                                try {
                                    track?.stop()
                                    track?.release()
                                } catch (_: Throwable) {
                                }
                                track = createAudioTrack()
                            }
                            val vol = getVolumePercent(hostKey)
                            applyStereoVolumeAndLimit(payloadBuf, plen, vol, envState)
                            track?.write(payloadBuf, 0, plen)
                        }
                    }
                } catch (t: Throwable) {
                    if (running.get() && !reconnectRequested.get()) {
                        Log.w(TAG, "Audio loop error for $hostKey: ${t.message}")
                    }
                } finally {
                    micStop.set(true)
                    try {
                        micThread?.join(400)
                    } catch (_: Throwable) {
                    }
                    try {
                        track?.stop()
                        track?.release()
                    } catch (_: Throwable) {
                    }
                    if (activeSocket === sock) activeSocket = null
                    try {
                        sock?.close()
                    } catch (_: Throwable) {
                    }
                }

                if (running.get() && !reconnectRequested.get() && (speakerOn || micOn)) {
                    try {
                        Thread.sleep(backoffMs)
                    } catch (_: InterruptedException) {
                        break
                    }
                    backoffMs = (backoffMs * 2).coerceAtMost(4000L)
                }
            }
            boundTrackCtxRef = null
        }

        @SuppressLint("MissingPermission")
        private fun startMicThread(out: BufferedOutputStream, stopFlag: AtomicBoolean): Thread {
            return thread(name = "Desk2XR-Mic-$hostKey", isDaemon = true) {
                var rec: AudioRecord? = null
                try {
                    val minBuf = AudioRecord.getMinBufferSize(
                        SAMPLE_RATE,
                        AudioFormat.CHANNEL_IN_MONO,
                        AudioFormat.ENCODING_PCM_16BIT
                    ).coerceAtLeast(MIC_CHUNK_BYTES * 4)
                    rec = AudioRecord(
                        MediaRecorder.AudioSource.VOICE_COMMUNICATION,
                        SAMPLE_RATE,
                        AudioFormat.CHANNEL_IN_MONO,
                        AudioFormat.ENCODING_PCM_16BIT,
                        minBuf
                    )
                    if (rec.state != AudioRecord.STATE_INITIALIZED) {
                        rec.release()
                        rec = AudioRecord(
                            MediaRecorder.AudioSource.MIC,
                            SAMPLE_RATE,
                            AudioFormat.CHANNEL_IN_MONO,
                            AudioFormat.ENCODING_PCM_16BIT,
                            minBuf
                        )
                    }
                    if (rec.state != AudioRecord.STATE_INITIALIZED) {
                        Log.w(TAG, "AudioRecord init failed for $hostKey")
                        return@thread
                    }
                    rec.startRecording()
                    val frame = ByteArray(8 + MIC_CHUNK_BYTES)
                    val hdrBuf = ByteBuffer.wrap(frame, 0, 8).order(ByteOrder.LITTLE_ENDIAN)
                    while (!stopFlag.get() && running.get() && micOn && !reconnectRequested.get()) {
                        var off = 0
                        while (off < MIC_CHUNK_BYTES && !stopFlag.get() && running.get() && micOn) {
                            val r = rec.read(frame, 8 + off, MIC_CHUNK_BYTES - off)
                            if (r <= 0) break
                            off += r
                        }
                        if (off <= 0) continue
                        hdrBuf.putInt(0, KDA1_MAGIC)
                        hdrBuf.putShort(4, TYPE_MIC.toShort())
                        hdrBuf.putShort(6, off.toShort())
                        synchronized(writeLock) {
                            out.write(frame, 0, 8 + off)
                            out.flush()
                        }
                    }
                } catch (t: Throwable) {
                    if (!stopFlag.get() && running.get()) {
                        Log.w(TAG, "Mic send loop ended for $hostKey: ${t.message}")
                    }
                } finally {
                    try {
                        rec?.stop()
                    } catch (_: Throwable) {
                    }
                    try {
                        rec?.release()
                    } catch (_: Throwable) {
                    }
                }
            }
        }
    }

    private fun readAsciiLine(inStream: BufferedInputStream): String? {
        val sb = StringBuilder(64)
        while (true) {
            val b = inStream.read()
            if (b < 0) return if (sb.isEmpty()) null else sb.toString()
            if (b == '\n'.code) {
                if (sb.isNotEmpty() && sb[sb.length - 1] == '\r') {
                    sb.deleteCharAt(sb.length - 1)
                }
                return sb.toString()
            }
            sb.append(b.toChar())
            if (sb.length > 4096) return sb.toString()
        }
    }

    private fun readFully(inStream: BufferedInputStream, dst: ByteArray, len: Int) {
        var off = 0
        while (off < len) {
            val n = inStream.read(dst, off, len - off)
            if (n < 0) throw EOFException("Unexpected EOF at $off/$len")
            off += n
        }
    }

    /**
     * Scales stereo PCM16 samples by [volPct] (0..200) and applies a smooth peak limiter
     * above 100% so boosted quiet sources stay loud without hard clipping.
     */
    private fun applyStereoVolumeAndLimit(
        buf: ByteArray,
        byteLen: Int,
        volPct: Int,
        envState: FloatArray
    ) {
        if (volPct == 100) return
        val gain = volPct.coerceIn(0, 200) / 100f
        if (volPct == 0) {
            java.util.Arrays.fill(buf, 0, byteLen, 0.toByte())
            return
        }
        val samples = byteLen / 2
        var env = envState[0]
        for (i in 0 until samples) {
            val lo = buf[i * 2].toInt() and 0xFF
            val hi = buf[i * 2 + 1].toInt()
            var sample = ((hi shl 8) or lo).toFloat() * gain
            if (gain > 1.0f) {
                val peak = abs(sample)
                val targetGain = if (peak > 30000f) 30000f / peak else 1.0f
                env = if (targetGain < env) {
                    env * 0.7f + targetGain * 0.3f
                } else {
                    env * 0.998f + targetGain * 0.002f
                }
                sample *= env
            }
            val clamped = sample.toInt().coerceIn(-32768, 32767)
            buf[i * 2] = (clamped and 0xFF).toByte()
            buf[i * 2 + 1] = ((clamped ushr 8) and 0xFF).toByte()
        }
        envState[0] = env
    }
}
