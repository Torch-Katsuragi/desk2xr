package com.k_root.desk2xr

import android.annotation.SuppressLint
import android.app.Activity
import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.util.Log
import java.io.BufferedInputStream
import java.lang.ref.WeakReference
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.atomic.AtomicBoolean

object AudioBridge {
    private const val KDA1_MAGIC = 0x4B444131
    private const val SAMPLE_RATE = 48000

    @Volatile var speakerOn: Boolean = false
        private set
    @Volatile var micOn: Boolean = false
        private set
    @Volatile var mutePcOn: Boolean = true
        private set
    @Volatile var volumePercent: Int = 100
        private set
    @Volatile var boostDb: Int = 6
        private set

    private var activeSock: Socket? = null
    private val stopFlag = AtomicBoolean(true)
    private var netThread: Thread? = null
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val mainHandler = Handler(Looper.getMainLooper())

    @Volatile private var appCtx: Context? = null
    @Volatile private var lastActivityRef: WeakReference<Activity>? = null
    @Volatile private var boundTrackCtxRef: WeakReference<Activity>? = null
    private val rebindTrackFlag = AtomicBoolean(false)
    @Volatile var currentHostId: String = ""
        private set
    @Volatile var currentHostName: String = ""
        private set
    @Volatile private var currentIp: String = ""
    @Volatile private var currentPort: Int = Desk2XRProtocol.DEFAULT_TCP_PORT
    @Volatile private var currentToken: String = ""

    init {
        StreamWindowRegistry.addListener { onStreamWindowsChanged() }
    }

    private fun preferredPanelActivity(): Activity? {
        return StreamWindowRegistry.firstAliveActivity()
            ?: lastActivityRef?.get()?.takeIf { !it.isFinishing && !it.isDestroyed }
    }

    private fun onStreamWindowsChanged() {
        if (!speakerOn || stopFlag.get()) return
        val preferred = preferredPanelActivity() ?: return
        if (preferred !== boundTrackCtxRef?.get()) {
            rebindTrackFlag.set(true)
        }
    }

    fun addListener(l: () -> Unit) {
        listeners.add(l)
    }

    fun removeListener(l: () -> Unit) {
        listeners.remove(l)
    }

    fun setVolumePercent(pct: Int) {
        volumePercent = pct.coerceIn(0, 200)
        notifyListeners()
    }

    fun setBoostDb(db: Int) {
        boostDb = when {
            db >= 12 -> 12
            db >= 6 -> 6
            else -> 0
        }
        volumePercent = when (boostDb) {
            12 -> 200
            6 -> 135
            else -> 100
        }
        notifyListeners()
    }

    fun setMutePcPref(mute: Boolean) {
        mutePcOn = mute
        notifyListeners()
    }

    private fun notifyListeners() {
        mainHandler.post {
            for (l in listeners) l.invoke()
        }
    }

    fun isActiveForHost(hostKey: String): Boolean =
        (speakerOn || micOn) && !stopFlag.get() &&
            (currentHostId.isEmpty() || hostKey.isEmpty() || currentHostId == hostKey)

    fun isActiveForOtherHost(hostKey: String): Boolean =
        (speakerOn || micOn) && !stopFlag.get() &&
            currentHostId.isNotEmpty() && hostKey.isNotEmpty() && currentHostId != hostKey

    @Synchronized
    fun updateConfig(
        ip: String,
        port: Int,
        token: String,
        spk: Boolean,
        mic: Boolean,
        mutePc: Boolean,
        context: Context? = null,
        hostId: String = "",
        forceRestart: Boolean = false,
        hostName: String = "",
    ) {
        if (context != null) appCtx = context.applicationContext
        if (context is Activity) lastActivityRef = WeakReference(context)
        if (hostId.isNotEmpty()) currentHostId = hostId
        if (hostName.isNotEmpty()) currentHostName = hostName
        val sameConfig = !forceRestart &&
            ip == currentIp &&
            port == currentPort &&
            token == currentToken &&
            spk == speakerOn &&
            mic == micOn &&
            mutePc == mutePcOn
        if (sameConfig && (spk || mic) && !stopFlag.get() &&
            (activeSock?.isClosed == false || netThread?.isAlive == true)
        ) {
            onStreamWindowsChanged()
            notifyListeners()
            return
        }
        currentIp = ip
        currentPort = port
        currentToken = token
        speakerOn = spk
        micOn = mic
        mutePcOn = mutePc
        stopSessionLocked()
        if ((spk || mic) && ip.isNotEmpty() && token.isNotEmpty()) {
            startSessionLocked(spk, mic, mutePc)
        } else {
            currentHostId = ""
            currentHostName = ""
        }
        notifyListeners()
    }

    fun notifyTransportSwitched(
        newIp: String,
        newToken: String,
        context: Context? = null,
        hostId: String = "",
    ) {
        if (currentHostId.isNotEmpty() && hostId.isNotEmpty() && currentHostId != hostId) return
        if (context != null) appCtx = context.applicationContext
        if (context is Activity) lastActivityRef = WeakReference(context)
        if (hostId.isNotEmpty()) currentHostId = hostId
        if (newIp.isNotEmpty() && newIp != currentIp) {
            currentIp = newIp
            if (newToken.isNotEmpty()) {
                currentToken = newToken
            }
            Thread {
                try { activeSock?.close() } catch (_: Exception) {}
            }.start()
        }
    }

    @Synchronized
    fun stopAll() {
        speakerOn = false
        micOn = false
        currentHostId = ""
        currentHostName = ""
        currentIp = ""
        stopSessionLocked()
        notifyListeners()
    }

    private fun stopSessionLocked() {
        stopFlag.set(true)
        try { activeSock?.close() } catch (_: Exception) {}
        activeSock = null
        val t = netThread
        netThread = null
        if (t != null && t !== Thread.currentThread()) {
            try { t.join(300) } catch (_: Exception) {}
        }
    }

    private fun startSessionLocked(
        spk: Boolean,
        mic: Boolean,
        mutePc: Boolean
    ) {
        stopFlag.set(false)
        netThread = Thread {
            var pcmBuf = ByteArray(8192)
            while (!stopFlag.get()) {
                var track: AudioTrack? = null
                var rec: AudioRecord? = null
                var micThread: Thread? = null
                var sessionSucceeded = false
                val ip = currentIp
                val port = currentPort
                val token = currentToken
                if (ip.isEmpty() || token.isEmpty()) {
                    try { Thread.sleep(500) } catch (_: InterruptedException) { break }
                    continue
                }
                try {
                    val sock = Socket()
                    sock.connect(InetSocketAddress(ip, port), 3500)
                    sock.tcpNoDelay = true
                    sock.soTimeout = 4000
                    activeSock = sock

                    val encTok = URLEncoder.encode(token, "UTF-8")
                    val req = (
                        "GET /audio?spk=${if (spk) 1 else 0}&mic=${if (mic) 1 else 0}&mute_pc=${if (mutePc) 1 else 0}&token=$encTok HTTP/1.1\r\n" +
                            "Host: $ip:$port\r\n\r\n"
                        ).toByteArray(Charsets.US_ASCII)
                    val out = sock.getOutputStream()
                    out.write(req)
                    out.flush()

                    val input = BufferedInputStream(sock.getInputStream(), 16384)
                    val httpBuf = ByteArray(2048)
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
                    if (headerDone && httpResp.contains("200 OK")) {
                        sessionSucceeded = true
                        if (spk) {
                            rebindTrackFlag.set(false)
                            track = buildAndPlayTrack()
                        }

                        if (mic) {
                            @SuppressLint("MissingPermission")
                            fun createRec(): AudioRecord? {
                                val minRec = AudioRecord.getMinBufferSize(
                                    SAMPLE_RATE,
                                    AudioFormat.CHANNEL_IN_MONO,
                                    AudioFormat.ENCODING_PCM_16BIT
                                ).coerceAtLeast(1920 * 3)
                                val r = AudioRecord(
                                    MediaRecorder.AudioSource.VOICE_COMMUNICATION,
                                    SAMPLE_RATE,
                                    AudioFormat.CHANNEL_IN_MONO,
                                    AudioFormat.ENCODING_PCM_16BIT,
                                    minRec
                                )
                                return if (r.state == AudioRecord.STATE_INITIALIZED) r else {
                                    r.release()
                                    null
                                }
                            }
                            rec = createRec()
                            if (rec != null) {
                                rec.startRecording()
                                val recRef = rec
                                micThread = Thread {
                                    val pcm = ByteArray(1920) // 20ms @ 48kHz mono 16-bit
                                    val hdr = ByteArray(8)
                                    val hb = ByteBuffer.wrap(hdr).order(ByteOrder.LITTLE_ENDIAN)
                                    try {
                                        while (!stopFlag.get() && !sock.isClosed) {
                                            var off = 0
                                            while (off < pcm.size && !stopFlag.get()) {
                                                val n = recRef.read(pcm, off, pcm.size - off)
                                                if (n <= 0) break
                                                off += n
                                            }
                                            if (off <= 0 || stopFlag.get()) break
                                            hb.clear()
                                            hb.putInt(KDA1_MAGIC)
                                            hb.putShort(2)
                                            hb.putShort(off.toShort())
                                            synchronized(out) {
                                                out.write(hdr)
                                                out.write(pcm, 0, off)
                                                out.flush()
                                            }
                                        }
                                    } catch (_: Exception) {
                                    }
                                }.apply { name = "Desk2XRMicUp"; isDaemon = true; start() }
                            }
                        }

                        val hdrBytes = ByteArray(8)
                        val limiterEnv = floatArrayOf(1.0f)
                        while (!stopFlag.get() && !sock.isClosed) {
                            if (!Desk2XRProtocol.readExact(input, hdrBytes, 8)) break
                            val bb = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)
                            val magic = bb.getInt()
                            val type = bb.getShort().toInt() and 0xFFFF
                            val plen = bb.getShort().toInt() and 0xFFFF
                            if (magic != KDA1_MAGIC || plen > 32768) break
                            if (plen > pcmBuf.size) {
                                pcmBuf = ByteArray(plen)
                            }
                            if (plen > 0 && !Desk2XRProtocol.readExact(input, pcmBuf, plen)) break
                            if (type == 1 && plen > 0) {
                                if (spk && (track == null || rebindTrackFlag.compareAndSet(true, false))) {
                                    try { track?.stop() } catch (_: Exception) {}
                                    try { track?.release() } catch (_: Exception) {}
                                    track = buildAndPlayTrack()
                                }
                                val curTrack = track
                                if (curTrack != null) {
                                    applyStereoVolumeAndLimit(pcmBuf, plen, volumePercent, limiterEnv)
                                    curTrack.write(pcmBuf, 0, plen)
                                }
                            }
                        }
                    } else {
                        Log.w("Desk2XR", "Audio HTTP connect failed: $httpResp")
                    }
                } catch (e: Exception) {
                    Log.i("Desk2XR", "AudioBridge reconnecting: ${e.message}")
                } finally {
                    try { activeSock?.close() } catch (_: Exception) {}
                    activeSock = null
                    try { micThread?.join(200) } catch (_: Exception) {}
                    try { rec?.stop() } catch (_: Exception) {}
                    try { rec?.release() } catch (_: Exception) {}
                    try { track?.stop() } catch (_: Exception) {}
                    try { track?.release() } catch (_: Exception) {}
                }
                if (!stopFlag.get()) {
                    var fastSwitched = false
                    val ctx = appCtx
                    val hid = currentHostId
                    if (ctx != null && hid.isNotEmpty()) {
                        try {
                            val prefs = ctx.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                            val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == hid }
                            val cands = (listOf("127.0.0.1") + (saved?.addresses ?: emptyList()))
                                .filter { it.isNotEmpty() }
                                .distinct()
                            val matches = ArrayList<DiscoveredHost>()
                            for (cand in cands) {
                                val info = Desk2XRProtocol.fetchHostInfo(cand, currentPort, 400)
                                val matchesHost = if (hid.startsWith("ip:")) {
                                    cand == hid.removePrefix("ip:")
                                } else {
                                    info?.hostId == hid
                                }
                                if (info != null && matchesHost) {
                                    matches.add(info)
                                }
                            }
                            val best = matches.minByOrNull { HostDiscovery.transportRank(it) }
                            if (best != null) {
                                val switched = (best.ip != currentIp)
                                currentIp = best.ip
                                currentToken = HostStore.findTokenByIdOrIp(
                                    prefs, hid, best.ip, saved?.addresses ?: emptyList()
                                ) ?: currentToken
                                if (switched || !sessionSucceeded) {
                                    fastSwitched = true
                                }
                            }
                        } catch (_: Exception) {
                        }
                    }
                    try {
                        Thread.sleep(if (fastSwitched) 150L else 1000L)
                    } catch (_: InterruptedException) {
                        break
                    }
                }
            }
        }.apply {
            name = "Desk2XRAudioBridge"
            isDaemon = true
            start()
        }
    }

    private fun buildAndPlayTrack(): AudioTrack {
        val minBuf = AudioTrack.getMinBufferSize(
            SAMPLE_RATE,
            AudioFormat.CHANNEL_OUT_STEREO,
            AudioFormat.ENCODING_PCM_16BIT
        ).coerceAtLeast(3840 * 3)
        val tb = AudioTrack.Builder()
            .setAudioAttributes(
                AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                    .build()
            )
            .setAudioFormat(
                AudioFormat.Builder()
                    .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .setSampleRate(SAMPLE_RATE)
                    .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                    .build()
            )
            .setTransferMode(AudioTrack.MODE_STREAM)
            .setBufferSizeInBytes(minBuf)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            val panelCtx = preferredPanelActivity()
            if (panelCtx != null) {
                tb.setContext(panelCtx)
                boundTrackCtxRef = WeakReference(panelCtx)
            } else {
                boundTrackCtxRef = null
            }
        }
        return tb.build().also { it.play() }
    }

    private fun applyStereoVolumeAndLimit(buf: ByteArray, byteLen: Int, volPct: Int, envState: FloatArray) {
        val pct = volPct.coerceIn(0, 200)
        if (pct == 0) {
            java.util.Arrays.fill(buf, 0, byteLen, 0.toByte())
            envState[0] = 1.0f
            return
        }
        if (pct == 100) {
            envState[0] = 1.0f
            return
        }
        if (pct < 100) {
            val norm = pct / 100f
            val linearGain = norm * norm
            envState[0] = 1.0f
            var i = 0
            while (i + 3 < byteLen) {
                val sL = ((buf[i + 1].toInt() shl 8) or (buf[i].toInt() and 0xFF)).toShort().toInt()
                val sR = ((buf[i + 3].toInt() shl 8) or (buf[i + 2].toInt() and 0xFF)).toShort().toInt()
                val outL = (sL * linearGain).toInt().coerceIn(-32767, 32767)
                val outR = (sR * linearGain).toInt().coerceIn(-32767, 32767)
                buf[i] = (outL and 0xFF).toByte()
                buf[i + 1] = ((outL shr 8) and 0xFF).toByte()
                buf[i + 2] = (outR and 0xFF).toByte()
                buf[i + 3] = ((outR shr 8) and 0xFF).toByte()
                i += 4
            }
            return
        }
        val linearGain = 1.0f + ((pct - 100) / 100f) * 3.0f
        var env = envState[0]
        val thresh = 27850f
        val ceiling = 32700f
        val headroom = ceiling - thresh
        var i = 0
        while (i + 3 < byteLen) {
            val sL = ((buf[i + 1].toInt() shl 8) or (buf[i].toInt() and 0xFF)).toShort().toInt()
            val sR = ((buf[i + 3].toInt() shl 8) or (buf[i + 2].toInt() and 0xFF)).toShort().toInt()
            val xL = sL * linearGain
            val xR = sR * linearGain
            val peak = maxOf(kotlin.math.abs(xL), kotlin.math.abs(xR))
            val targetAtten = if (peak > thresh) {
                val over = peak - thresh
                (thresh + headroom * (over / (over + headroom))) / peak
            } else {
                1.0f
            }
            if (targetAtten < env) {
                env = targetAtten
            } else {
                env += (targetAtten - env) * 0.00035f
            }
            val outL = (xL * env).toInt().coerceIn(-32767, 32767)
            val outR = (xR * env).toInt().coerceIn(-32767, 32767)
            buf[i] = (outL and 0xFF).toByte()
            buf[i + 1] = ((outL shr 8) and 0xFF).toByte()
            buf[i + 2] = (outR and 0xFF).toByte()
            buf[i + 3] = ((outR shr 8) and 0xFF).toByte()
            i += 4
        }
        envState[0] = env
    }
}
