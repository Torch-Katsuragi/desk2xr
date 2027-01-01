package com.k_root.desk2xr

import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.SurfaceTexture
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.os.SystemClock
import android.text.Editable
import android.text.InputType
import android.text.TextWatcher
import android.util.TypedValue
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.PointerIcon
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.TextureView
import android.view.View
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.ln
import kotlin.math.sqrt
import com.k_root.desk2xr.StreamPanelSession.HeldDispatchKey
import com.k_root.desk2xr.StreamPanelSession.ShellViewportUpdate

internal fun StreamPanelSession.startStreamLoop() {
    netThread = Thread {
        try { Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY) } catch (_: Exception) {}
        var payloadBuf = ByteArray(524288)
        var consecutiveFailures = 0
        var consecutiveMissingCount = 0
        var hostAnnouncedShutdown = false
        while (!stopFlag.get() && (surfaceReady || ((isEphemeralFlyoutStream || isEphemeralSecureStream) && !surfaceEverCreated))) {
            val connAlive = AtomicBoolean(true)
            var sock: Socket? = null
            var localSendThread: Thread? = null
            var shouldCloseWindow = false
            var sessionDecodedFrames = 0
            try {
                val isTailscaleStream = Desk2XRNet.shouldRouteViaEmbedded(hostIp) || HostDiscovery.isTailscaleOrCgnatAddress(hostIp)
                val connectTimeoutMs = if (isTailscaleStream) 7000 else if (consecutiveFailures > 0 || hostAnnouncedShutdown) 1800 else 5000
                val s = Desk2XRNet.connectTcp(hostIp, hostPort, connectTimeoutMs) { cs ->
                    try { cs.sendBufferSize = 32768 } catch (_: Exception) {}
                    streamSocket = cs
                }
                s.tcpNoDelay = true
                s.soTimeout = 12000
                sock = s
                streamSocket = s

                val encId = URLEncoder.encode(srcId, "UTF-8")
                val encTok = URLEncoder.encode(token, "UTF-8")
                val isUsbNow = currentIsUsb || hostIp == "127.0.0.1"
                updateLowLatencyWifiLock(!isUsbNow)
                val effectiveBitrate = if (!isUsbNow && reqBitrate > 80_000_000) 80_000_000 else reqBitrate
                val reqMaxEdge = if (isUsbNow) 0 else if (reqBitrate >= 50_000_000) 4096 else 2560
                val modeSuffix = if (isEmbeddedDockSession && srcType == "shell") "&mode=systray" else ""
                val req = (
                    "GET /stream?type=$srcType&id=$encId$modeSuffix&fps=$reqFps&bitrate=$effectiveBitrate&codec=$reqCodec&max_edge=$reqMaxEdge&token=$encTok HTTP/1.1\r\n" +
                        "Host: $hostIp:$hostPort\r\n" +
                        "X-Desk2XR-Input-Enc: aes256gcm\r\n" +
                        "X-Desk2XR-Proto: 2\r\n\r\n"
                    ).toByteArray(Charsets.US_ASCII)
                val out: OutputStream = s.getOutputStream()
                out.write(req)
                out.flush()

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
                    var errBody = ""
                    var errCode = ""
                    if (headerDone) {
                        val clMatch = Regex("(?im)^Content-Length:\\s*(\\d+)").find(httpResp)
                        val clLen = (clMatch?.groupValues?.getOrNull(1)?.toIntOrNull() ?: 0).coerceIn(0, 1024)
                        if (clLen > 0) {
                            val eb = ByteArray(clLen)
                            if (Desk2XRProtocol.readExact(input, eb, clLen)) {
                                errBody = String(eb, Charsets.UTF_8).trim()
                                errCode = try {
                                    JSONObject(errBody).optString("error", "")
                                } catch (_: Exception) {
                                    ""
                                }
                            }
                        }
                    }
                    val statusLine = httpResp.lineSequence().firstOrNull()?.trim().orEmpty().ifEmpty { "<eof>" }
                    android.util.Log.w("Desk2XR", "Stream HTTP failure [$hostName $hostIp $srcType:$srcId codec=$reqCodec]: status=$statusLine body=$errBody")
                    if (httpResp.contains("401") || httpResp.contains("403")) {
                        shouldCloseWindow = true
                    } else if (httpResp.contains("404")) {
                        consecutiveMissingCount++
                        val closeLimit = AutoPopFilterPolicy.resolveMissing404CloseLimit(srcType, hasRenderedFirstFrame.get())
                        if (consecutiveMissingCount >= closeLimit) {
                            shouldCloseWindow = true
                        } else {
                            notifyStatsChanged(AppI18n.s(hostActivity).streamReconnecting)
                        }
                    } else if (errCode == "capture_start_failed") {
                        notifyStatsChanged(AppI18n.s(hostActivity).streamCaptureBlockedMsg)
                    } else if (reqCodec != "h264" && errCode != "d3d_init_failed") {
                        android.util.Log.i("Desk2XR", "Stream HTTP non-200 with codec=$reqCodec on $hostName ($srcType:$srcId); falling back to h264")
                        reqCodec = "h264"
                        pendingHandover = true
                        notifyStatsChanged(AppI18n.s(hostActivity).streamFallbackH264Msg)
                    } else {
                        val errMsg = if (errCode.isNotEmpty()) {
                            AppI18n.fmt(AppI18n.s(hostActivity).streamHostErrorFmt, errCode)
                        } else {
                            AppI18n.s(hostActivity).streamConnFailedRetry
                        }
                        notifyStatsChanged(errMsg)
                    }
                } else {
                    consecutiveFailures = 0
                    consecutiveMissingCount = 0
                    hostAnnouncedShutdown = false
                    wasRestoredFromKill = false
                    needKeyframe = true

                    val tcpInputSupported = Regex("(?im)^X-Desk2XR-Tcp-Input:\\s*1\\b").containsMatchIn(httpResp)
                    val udpMatch = Regex("(?im)^X-Desk2XR-Udp-Input:\\s*(\\d+),([0-9a-fA-F]{1,16})").find(httpResp)
                    val udpInputPort = udpMatch?.groupValues?.getOrNull(1)?.toIntOrNull()?.takeIf { it in 1..65535 } ?: 0
                    val udpInputKey = try {
                        udpMatch?.groupValues?.getOrNull(2)?.let { java.lang.Long.parseUnsignedLong(it, 16) } ?: 0L
                    } catch (_: Exception) {
                        0L
                    }
                    val nonceMatch = Regex("(?im)^X-Desk2XR-Input-Nonce:\\s*([0-9a-fA-F]{32})").find(httpResp)
                    val inputNonceHex = nonceMatch?.groupValues?.getOrNull(1)?.lowercase().orEmpty()
                    val inputAesKey = if (inputNonceHex.length == 32) {
                        Desk2XRProtocol.deriveInputAesKey(token, inputNonceHex)
                    } else {
                        null
                    }
                    val negotiatedProtoV2 = inputNonceHex.length == 32 &&
                        Regex("(?im)^X-Desk2XR-Proto:\\s*2\\b").containsMatchIn(httpResp)
                    isHostProtoV2 = negotiatedProtoV2
                    if (negotiatedProtoV2 && dynamicHostFpsCap > 0) {
                        enqueueStreamFpsCapControl(dynamicHostFpsCap)
                    }
                    val v2ChanKeys = if (negotiatedProtoV2) {
                        Desk2XRProtocol.deriveV2SessionChannelKeys(token, inputNonceHex, Desk2XRProtocol.DIR_C2H)
                    } else {
                        null
                    }
                    val v2H2cKeys = if (negotiatedProtoV2) {
                        Desk2XRProtocol.deriveV2SessionChannelKeys(token, inputNonceHex, Desk2XRProtocol.DIR_H2C)
                    } else {
                        null
                    }
                    val fbKey = v2ChanKeys?.getOrNull(Desk2XRProtocol.CHAN_FEEDBACK)
                    val deckKey = v2ChanKeys?.getOrNull(Desk2XRProtocol.CHAN_DECK)
                    val gamepadC2hKey = v2ChanKeys?.getOrNull(Desk2XRProtocol.CHAN_GAMEPAD)
                    val controlC2hKey = v2ChanKeys?.getOrNull(Desk2XRProtocol.CHAN_CONTROL)
                    val gamepadH2cKey = v2H2cKeys?.getOrNull(Desk2XRProtocol.CHAN_GAMEPAD)
                    val lastH2cSeqByChan = LongArray(Desk2XRProtocol.CHAN_COUNT) { 0L }
                    val pendingUdpFeedback = java.util.concurrent.atomic.AtomicReference<ByteArray?>(null)
                    val pendingTcpFeedback = java.util.concurrent.atomic.AtomicReference<ByteArray?>(null)
                    val v2UdpSeqByChan = IntArray(Desk2XRProtocol.CHAN_COUNT) { 1 }
                    val v2UdpGamepadSeq = AtomicInteger(1)
                    val v2TcpSeqByChan = LongArray(Desk2XRProtocol.CHAN_COUNT) { 1L }
                    val udpEndpoint = if (!isUsbNow && udpInputPort > 0 && udpInputKey != 0L) {
                        Desk2XRNet.resolveUdpEndpoint(hostIp, udpInputPort)
                    } else {
                        null
                    }
                    val udpTargetAddr = udpEndpoint?.first
                    val effectiveUdpPort = udpEndpoint?.second ?: udpInputPort
                    val udpCryptoSeq = AtomicInteger(1)
                    val udpVerified = AtomicBoolean(false)
                    if (udpTargetAddr != null && effectiveUdpPort > 0 && udpInputKey != 0L) {
                        Thread({
                            var probeSock: DatagramSocket? = null
                            try {
                                val udpProbeTimeoutMs = if (Desk2XRNet.shouldRouteViaEmbedded(hostIp) || HostDiscovery.isTailscaleOrCgnatAddress(hostIp)) 650 else 250
                                probeSock = DatagramSocket().apply { soTimeout = udpProbeTimeoutMs }
                                val pingKdi = Desk2XRProtocol.buildKdiPacket(0, 0, 0f, 0f)
                                val recvBuf = ByteArray(16)
                                for (attempt in 0 until 3) {
                                    if (stopFlag.get() || !connAlive.get() || s.isClosed) break
                                    val pingBytes = if (inputAesKey != null) {
                                        Desk2XRProtocol.buildKuePacket(
                                            inputAesKey,
                                            udpInputKey,
                                            udpCryptoSeq.getAndIncrement(),
                                            pingKdi,
                                        )
                                    } else {
                                        Desk2XRProtocol.buildKuiPacket(udpInputKey, 0, pingKdi)
                                    }
                                    probeSock.send(DatagramPacket(pingBytes, pingBytes.size, udpTargetAddr, effectiveUdpPort))
                                    val ackPkt = DatagramPacket(recvBuf, recvBuf.size)
                                    try {
                                        probeSock.receive(ackPkt)
                                        if (ackPkt.length >= 6 &&
                                            String(ackPkt.data, 0, 6, Charsets.US_ASCII) == "KUI1OK"
                                        ) {
                                            udpVerified.set(true)
                                            android.util.Log.i("Desk2XR", "UDP input fast-path verified [$hostIp:$effectiveUdpPort enc=${inputAesKey != null}]")
                                            break
                                        }
                                    } catch (_: SocketTimeoutException) {
                                    }
                                }
                            } catch (_: Exception) {
                            } finally {
                                try { probeSock?.close() } catch (_: Exception) {}
                            }
                        }, "kui-udp-probe").apply { isDaemon = true; start() }
                    }

                    localSendThread = Thread {
                        try { Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY) } catch (_: Exception) {}
                        var udpSock: DatagramSocket? = null
                        if (udpTargetAddr != null && effectiveUdpPort > 0 && udpInputKey != 0L) {
                            try { udpSock = DatagramSocket() } catch (_: Exception) {}
                        }
                        if (udpSock != null && udpTargetAddr != null && gamepadC2hKey != null) {
                            val fastSock = udpSock
                            fastUdpGamepadSender = fast@{ gpPayload ->
                                if (!udpVerified.get() || stopFlag.get() || !connAlive.get()) return@fast false
                                try {
                                    val seq = v2UdpGamepadSeq.getAndIncrement()
                                    val pkt2 = Desk2XRProtocol.buildKue2Packet(
                                        gamepadC2hKey,
                                        udpInputKey,
                                        Desk2XRProtocol.DIR_C2H,
                                        Desk2XRProtocol.CHAN_GAMEPAD,
                                        Desk2XRProtocol.TYPE_GAMEPAD_STATE,
                                        0,
                                        seq,
                                        gpPayload,
                                    )
                                    fastSock.send(DatagramPacket(pkt2, pkt2.size, udpTargetAddr, effectiveUdpPort))
                                    true
                                } catch (_: Exception) {
                                    false
                                }
                            }
                        }
                        var auxInputSock: Socket? = null
                        var c2hOut: OutputStream = out
                        var c2hAesKey = inputAesKey
                        var c2hFbKey = fbKey
                        var c2hDeckKey = deckKey
                        var c2hGamepadKey = gamepadC2hKey
                        var c2hControlKey = controlC2hKey
                        val viaEmbeddedTs = Desk2XRNet.shouldRouteViaEmbedded(hostIp)
                        val auxLaneLabel = if (isUsbNow) "USB" else "Tailscale"
                        if ((isUsbNow || viaEmbeddedTs) && tcpInputSupported && udpInputKey != 0L) {
                            try {
                                val aux = Desk2XRNet.connectTcp(hostIp, hostPort, if (isUsbNow) 800 else 3000) { cs ->
                                    try { cs.sendBufferSize = 32768 } catch (_: Exception) {}
                                }
                                aux.tcpNoDelay = true
                                aux.soTimeout = if (isUsbNow) 2000 else 4000
                                val keyHex = java.lang.Long.toUnsignedString(udpInputKey, 16).padStart(16, '0')
                                val auxReq = (
                                    "GET /input?key=$keyHex&token=$encTok HTTP/1.1\r\n" +
                                        "Host: $hostIp:$hostPort\r\n" +
                                        "X-Desk2XR-Input-Enc: aes256gcm\r\n" +
                                        "X-Desk2XR-Proto: 2\r\n\r\n"
                                    ).toByteArray(Charsets.US_ASCII)
                                val auxOs = aux.getOutputStream()
                                auxOs.write(auxReq)
                                auxOs.flush()
                                val auxIn = aux.getInputStream()
                                val auxHdrBuf = ByteArray(1024)
                                var auxHdrLen = 0
                                var auxDone = false
                                while (!auxDone && auxHdrLen < auxHdrBuf.size) {
                                    val b = auxIn.read()
                                    if (b < 0) break
                                    auxHdrBuf[auxHdrLen++] = b.toByte()
                                    if (auxHdrLen >= 4 &&
                                        auxHdrBuf[auxHdrLen - 4] == '\r'.code.toByte() &&
                                        auxHdrBuf[auxHdrLen - 3] == '\n'.code.toByte() &&
                                        auxHdrBuf[auxHdrLen - 2] == '\r'.code.toByte() &&
                                        auxHdrBuf[auxHdrLen - 1] == '\n'.code.toByte()
                                    ) {
                                        auxDone = true
                                    }
                                }
                                val auxResp = String(auxHdrBuf, 0, auxHdrLen, Charsets.US_ASCII)
                                val auxNonce = Regex("(?im)^X-Desk2XR-Input-Nonce:\\s*([0-9a-fA-F]{32})")
                                    .find(auxResp)?.groupValues?.getOrNull(1)?.lowercase().orEmpty()
                                val auxProto2 = auxNonce.length == 32 &&
                                    Regex("(?im)^X-Desk2XR-Proto:\\s*2\\b").containsMatchIn(auxResp)
                                val canAttachAux = auxDone && auxResp.contains("200 OK") &&
                                    ((inputAesKey == null && auxNonce.isEmpty()) ||
                                        (inputAesKey != null && auxNonce.length == 32 && (!negotiatedProtoV2 || auxProto2)))
                                if (canAttachAux) {
                                    aux.soTimeout = 0
                                    auxInputSock = aux
                                    c2hOut = auxOs
                                    if (auxNonce.length == 32) {
                                        c2hAesKey = Desk2XRProtocol.deriveInputAesKey(token, auxNonce)
                                        if (auxProto2) {
                                            val auxV2Keys = Desk2XRProtocol.deriveV2SessionChannelKeys(
                                                token,
                                                auxNonce,
                                                Desk2XRProtocol.DIR_C2H,
                                            )
                                            c2hFbKey = auxV2Keys.getOrNull(Desk2XRProtocol.CHAN_FEEDBACK)
                                            c2hDeckKey = auxV2Keys.getOrNull(Desk2XRProtocol.CHAN_DECK)
                                            c2hGamepadKey = auxV2Keys.getOrNull(Desk2XRProtocol.CHAN_GAMEPAD)
                                            c2hControlKey = auxV2Keys.getOrNull(Desk2XRProtocol.CHAN_CONTROL)
                                        }
                                    }
                                    android.util.Log.i("Desk2XR", "Dedicated $auxLaneLabel TCP input lane attached [$hostIp:$hostPort]")
                                } else {
                                    try { aux.close() } catch (_: Exception) {}
                                }
                            } catch (_: Exception) {
                            }
                        }
                        var udpPlainSeq = 0
                        var tcpCryptoSeq = 1L
                        var lastReliableRelBtnMask = 0
                        val rawBatch = ArrayList<ByteArray>(128)
                        var pktSize = if (c2hAesKey != null) 40 else 16
                        val tcpBatchBuf = ByteArray(128 * 40)
                        val tcpEncTmp = ByteArray(40)
                        val udpRelScratch = ByteArray(16)
                        val kuiBuf = ByteArray(if (inputAesKey != null) 44 else 32)
                        fun writeC2h(buf: ByteArray, off: Int = 0, len: Int = buf.size, flushNow: Boolean = false) {
                            try {
                                c2hOut.write(buf, off, len)
                                if (flushNow) c2hOut.flush()
                            } catch (ioe: Exception) {
                                val failedAux = auxInputSock
                                if (failedAux != null && c2hOut !== out) {
                                    android.util.Log.w("Desk2XR", "Dedicated $auxLaneLabel input lane failed (${ioe.message}); falling back to primary stream socket")
                                    auxInputSock = null
                                    try { failedAux.close() } catch (_: Exception) {}
                                    c2hOut = out
                                    c2hAesKey = inputAesKey
                                    c2hFbKey = fbKey
                                    c2hDeckKey = deckKey
                                    c2hGamepadKey = gamepadC2hKey
                                    c2hControlKey = controlC2hKey
                                    pktSize = if (c2hAesKey != null) 40 else 16
                                    tcpCryptoSeq = 1L
                                    v2TcpSeqByChan.fill(1L)
                                    if (isEffectiveWindowFocused) {
                                        enqueueKdi(Desk2XRProtocol.CMD_WINDOW_FOCUS, 1, 0f, 0f)
                                    }
                                    return
                                }
                                throw ioe
                            }
                        }
                        fun flushC2h() {
                            try {
                                c2hOut.flush()
                            } catch (ioe: Exception) {
                                val failedAux = auxInputSock
                                if (failedAux != null && c2hOut !== out) {
                                    auxInputSock = null
                                    try { failedAux.close() } catch (_: Exception) {}
                                    c2hOut = out
                                    c2hAesKey = inputAesKey
                                    c2hFbKey = fbKey
                                    c2hDeckKey = deckKey
                                    c2hGamepadKey = gamepadC2hKey
                                    c2hControlKey = controlC2hKey
                                    pktSize = if (c2hAesKey != null) 40 else 16
                                    tcpCryptoSeq = 1L
                                    v2TcpSeqByChan.fill(1L)
                                    return
                                }
                                throw ioe
                            }
                        }
                        fun flushPendingGamepad() {
                            val gpTcpKey = c2hGamepadKey ?: return
                            var flushedTcp = false
                            for (gpSlot in 0 until 4) {
                                val gpPayload = pendingGamepadBySlot[gpSlot].getAndSet(null) ?: continue
                                if (gamepadC2hKey != null && udpVerified.get() && udpSock != null && udpTargetAddr != null) {
                                    try {
                                        val seq = v2UdpGamepadSeq.getAndIncrement()
                                        val pkt2 = Desk2XRProtocol.buildKue2Packet(
                                            gamepadC2hKey,
                                            udpInputKey,
                                            Desk2XRProtocol.DIR_C2H,
                                            Desk2XRProtocol.CHAN_GAMEPAD,
                                            Desk2XRProtocol.TYPE_GAMEPAD_STATE,
                                            0,
                                            seq,
                                            gpPayload,
                                        )
                                        udpSock.send(DatagramPacket(pkt2, pkt2.size, udpTargetAddr, effectiveUdpPort))
                                        continue
                                    } catch (_: Exception) {
                                    }
                                }
                                val seq = v2TcpSeqByChan[Desk2XRProtocol.CHAN_GAMEPAD]++
                                val pkt2 = Desk2XRProtocol.buildKde2Packet(
                                    gpTcpKey,
                                    Desk2XRProtocol.DIR_C2H,
                                    Desk2XRProtocol.CHAN_GAMEPAD,
                                    Desk2XRProtocol.TYPE_GAMEPAD_STATE,
                                    0,
                                    seq,
                                    gpPayload,
                                )
                                writeC2h(pkt2)
                                flushedTcp = true
                            }
                            if (flushedTcp) flushC2h()
                        }
                        try {
                            while (!stopFlag.get() && connAlive.get() && !s.isClosed) {
                                flushPendingGamepad()
                                val fbUdp = pendingUdpFeedback.getAndSet(null)
                                if (fbUdp != null && fbKey != null && udpVerified.get() && udpSock != null && udpTargetAddr != null) {
                                    try {
                                        val seq = v2UdpSeqByChan[Desk2XRProtocol.CHAN_FEEDBACK]++
                                        val pkt2 = Desk2XRProtocol.buildKue2Packet(
                                            fbKey,
                                            udpInputKey,
                                            Desk2XRProtocol.DIR_C2H,
                                            Desk2XRProtocol.CHAN_FEEDBACK,
                                            Desk2XRProtocol.TYPE_FEEDBACK_METRICS,
                                            0,
                                            seq,
                                            fbUdp,
                                        )
                                        udpSock.send(DatagramPacket(pkt2, pkt2.size, udpTargetAddr, effectiveUdpPort))
                                    } catch (_: Exception) {
                                    }
                                }
                                val fbTcp = pendingTcpFeedback.getAndSet(null)
                                val curFbKey = c2hFbKey
                                if (fbTcp != null && curFbKey != null) {
                                    val seq = v2TcpSeqByChan[Desk2XRProtocol.CHAN_FEEDBACK]++
                                    val pkt2 = Desk2XRProtocol.buildKde2Packet(
                                        curFbKey,
                                        Desk2XRProtocol.DIR_C2H,
                                        Desk2XRProtocol.CHAN_FEEDBACK,
                                        Desk2XRProtocol.TYPE_FEEDBACK_METRICS,
                                        0,
                                        seq,
                                        fbTcp,
                                    )
                                    writeC2h(pkt2, flushNow = true)
                                }
                                var flushedDeck = false
                                while (true) {
                                    val item = deckPacketQueue.poll() ?: break
                                    val curDeckKey = c2hDeckKey
                                    if (curDeckKey != null) {
                                        val seq = v2TcpSeqByChan[Desk2XRProtocol.CHAN_DECK]++
                                        val pkt2 = Desk2XRProtocol.buildKde2Packet(
                                            curDeckKey,
                                            Desk2XRProtocol.DIR_C2H,
                                            Desk2XRProtocol.CHAN_DECK,
                                            item.first,
                                            0,
                                            seq,
                                            item.second,
                                        )
                                        writeC2h(pkt2)
                                        flushedDeck = true
                                    }
                                }
                                if (flushedDeck) flushC2h()
                                var flushedCtrl = false
                                while (true) {
                                    val cItem = controlPacketQueue.poll() ?: break
                                    val curCtrlKey = c2hControlKey
                                    if (curCtrlKey != null) {
                                        val seq = v2TcpSeqByChan[Desk2XRProtocol.CHAN_CONTROL]++
                                        val pkt2 = Desk2XRProtocol.buildKde2Packet(
                                            curCtrlKey,
                                            Desk2XRProtocol.DIR_C2H,
                                            Desk2XRProtocol.CHAN_CONTROL,
                                            cItem.first,
                                            0,
                                            seq,
                                            cItem.second,
                                        )
                                        writeC2h(pkt2)
                                        flushedCtrl = true
                                    }
                                }
                                if (flushedCtrl) flushC2h()
                                flushPendingGamepad()
                                val first = sendQueue.poll(100, TimeUnit.MILLISECONDS) ?: continue
                                flushPendingGamepad()
                                rawBatch.clear()
                                rawBatch.add(first)
                                while (rawBatch.size < 128) {
                                    val more = sendQueue.poll() ?: break
                                    rawBatch.add(more)
                                }
                                var tcpLen = 0
                                val count = rawBatch.size
                                for (i in 0 until count) {
                                    val pkt = rawBatch[i]
                                    if (pkt.size < 16) continue
                                    val cmd = Desk2XRProtocol.peekKdiCmd(pkt)
                                    if (cmd == Desk2XRProtocol.CMD_MOUSE_MOVE &&
                                        i + 1 < count &&
                                        Desk2XRProtocol.peekKdiCmd(rawBatch[i + 1]) == Desk2XRProtocol.CMD_MOUSE_MOVE
                                    ) {
                                        continue
                                    }
                                    if (cmd == Desk2XRProtocol.CMD_MOUSE_REL &&
                                        i + 1 < count &&
                                        Desk2XRProtocol.peekKdiCmd(rawBatch[i + 1]) == Desk2XRProtocol.CMD_MOUSE_REL
                                    ) {
                                        val b0 = Desk2XRProtocol.peekKdiBtnOrDelta(pkt)
                                        val b1 = Desk2XRProtocol.peekKdiBtnOrDelta(rawBatch[i + 1])
                                        if (b0 == b1 && (b0 ushr 8) == 0) {
                                            StreamWireCodec.addKdiFloatsInPlace(rawBatch[i + 1], pkt)
                                            continue
                                        }
                                    }
                                    var allowUdpKdi = (cmd == Desk2XRProtocol.CMD_MOUSE_MOVE)
                                    if (cmd == Desk2XRProtocol.CMD_MOUSE_REL) {
                                        val bd = Desk2XRProtocol.peekKdiBtnOrDelta(pkt)
                                        val hasBtn = (bd and Desk2XRProtocol.REL_MOUSE_HAS_BTN_MASK) != 0
                                        val btnMask = bd and Desk2XRProtocol.REL_MOUSE_BTN_MASK
                                        val hasWheel = (bd ushr 8) != 0
                                        val btnChanged = hasBtn && (btnMask != lastReliableRelBtnMask)
                                        if (btnChanged) {
                                            lastReliableRelBtnMask = btnMask
                                        }
                                        allowUdpKdi = !btnChanged && !hasWheel
                                    }
                                    if (allowUdpKdi && udpVerified.get() && udpSock != null && udpTargetAddr != null) {
                                        try {
                                            val udpPkt = if (cmd == Desk2XRProtocol.CMD_MOUSE_REL) {
                                                System.arraycopy(pkt, 0, udpRelScratch, 0, 16)
                                                val cleanBd = Desk2XRProtocol.peekKdiBtnOrDelta(udpRelScratch) and
                                                    (Desk2XRProtocol.REL_MOUSE_HAS_BTN_MASK or Desk2XRProtocol.REL_MOUSE_BTN_MASK).inv()
                                                udpRelScratch[6] = (cleanBd and 0xFF).toByte()
                                                udpRelScratch[7] = ((cleanBd ushr 8) and 0xFF).toByte()
                                                udpRelScratch
                                            } else {
                                                pkt
                                            }
                                            val udpBytes = if (inputAesKey != null) {
                                                Desk2XRProtocol.buildKuePacket(
                                                    inputAesKey,
                                                    udpInputKey,
                                                    udpCryptoSeq.getAndIncrement(),
                                                    udpPkt,
                                                    kuiBuf,
                                                )
                                            } else {
                                                udpPlainSeq++
                                                Desk2XRProtocol.buildKuiPacket(udpInputKey, udpPlainSeq, udpPkt, kuiBuf)
                                            }
                                            udpSock.send(DatagramPacket(udpBytes, udpBytes.size, udpTargetAddr, effectiveUdpPort))
                                            continue
                                        } catch (_: Exception) {
                                        }
                                    }
                                    if (tcpLen + pktSize > tcpBatchBuf.size) {
                                        writeC2h(tcpBatchBuf, 0, tcpLen)
                                        tcpLen = 0
                                    }
                                    val curAes = c2hAesKey
                                    if (curAes != null) {
                                        Desk2XRProtocol.buildKdePacket(curAes, tcpCryptoSeq++, pkt, tcpEncTmp)
                                        System.arraycopy(tcpEncTmp, 0, tcpBatchBuf, tcpLen, 40)
                                    } else {
                                        System.arraycopy(pkt, 0, tcpBatchBuf, tcpLen, 16)
                                    }
                                    tcpLen += pktSize
                                }
                                if (tcpLen > 0) {
                                    writeC2h(tcpBatchBuf, 0, tcpLen, flushNow = true)
                                }
                            }
                        } catch (_: Exception) {
                        } finally {
                            fastUdpGamepadSender = null
                            try { auxInputSock?.close() } catch (_: Exception) {}
                            try { udpSock?.close() } catch (_: Exception) {}
                            if (!stopFlag.get() && connAlive.get() && !s.isClosed) {
                                try { s.close() } catch (_: Exception) {}
                            }
                        }
                    }.apply { isDaemon = true; start() }
                    sendThread = localSendThread

                    enqueueKdi(Desk2XRProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
                    pushWindowFocusState()
                    if (negotiatedProtoV2) {
                        enqueueWinHInterceptControl(AuraVoiceTypingController.isInterceptWinHEnabled(hostActivity))
                    }

                    android.util.Log.i("Desk2XR", "Stream HTTP 200 OK [$hostName $hostIp $srcType:$srcId codec=$reqCodec]")
                    mainHandler.post { onStreamReconnected?.invoke() }
                    var sessionDecoderReady = false
                    var sessionPackets = 0
                    val sessionStartMs = System.currentTimeMillis()
                    val magicBytes = ByteArray(4)
                    val hdrBytesV1 = ByteArray(20)
                    val hdrBytesV2 = ByteArray(32)
                    var statBytes = 0L
                    var statLastMs = System.currentTimeMillis()
                    var lastAbrTier = if (isUsbNow) Desk2XRProtocol.ABR_TIER_USB else Desk2XRProtocol.ABR_TIER_LAN
                    var fbAccumBytes = 0
                    var fbAccumFrames = 0
                    var fbHighestFrameId = 0
                    var fbLastSentMs = System.currentTimeMillis()
                    var fbEverSent = false
                    val owdRingT = DoubleArray(32)
                    val owdRingY = DoubleArray(32)
                    var owdRingCount = 0
                    var owdRingHead = 0
                    var owdT0Us = 0L
                    var owdBaselineUs = 0L
                    var hasOwdBase = false
                    var encAccumUs = 0L
                    var encSampleCount = 0

                    fun refreshIdleStatsIfDue() {
                        val nowMs = System.currentTimeMillis()
                        if (nowMs - statLastMs < 1000L) return
                        val elapsedMs = (nowMs - statLastMs).coerceAtLeast(1L)
                        val rendered = renderedFrames.getAndSet(0)
                        sessionDecodedFrames += rendered
                        val fpsVal = rendered * 1000.0 / elapsedMs
                        val mbpsVal = (statBytes * 8.0) / (elapsedMs * 1000.0)
                        val avgDecMs: Double
                        synchronized(decTimeLock) {
                            avgDecMs = if (decCount > 0) (decAccumNs / 1_000_000.0) / decCount else 0.0
                            decAccumNs = 0L
                            decCount = 0
                        }
                        encAccumUs = 0L
                        encSampleCount = 0
                        val codecTag = when {
                            codecIsAv1 -> "AV1"
                            codecIsHevc && codecIs10Bit -> "HEVC10"
                            codecIsHevc -> "HEVC"
                            else -> "H264"
                        }
                        val linkTag = when {
                            currentIsUsb || hostIp == "127.0.0.1" -> "USB"
                            negotiatedProtoV2 && lastAbrTier == Desk2XRProtocol.ABR_TIER_WAN_RELAY -> "Relay"
                            (negotiatedProtoV2 && lastAbrTier == Desk2XRProtocol.ABR_TIER_TAILSCALE_DIRECT) ||
                                HostDiscovery.isTailscaleOrCgnatAddress(hostIp) -> "Tailscale"
                            else -> "Wi-Fi"
                        }
                        val msg = String.format("[%s] %s %dx%d | %.0f fps | %.1f Mbps | dec %.1fms", linkTag, codecTag, codecWidth, codecHeight, fpsVal, mbpsVal, avgDecMs)
                        notifyStatsChanged(msg)
                        statBytes = 0
                        statLastMs = nowMs
                    }

                    val hdrBytesKde2 = ByteArray(16)
                    while (!stopFlag.get() && (surfaceReady || ((isEphemeralFlyoutStream || isEphemeralSecureStream) && !surfaceEverCreated))) {
                        if (!Desk2XRProtocol.readExact(input, magicBytes, 4)) break
                        val magic = ByteBuffer.wrap(magicBytes).order(ByteOrder.LITTLE_ENDIAN).getInt()
                        if (magic == Desk2XRProtocol.KDE2_MAGIC && negotiatedProtoV2) {
                            if (!Desk2XRProtocol.readExact(input, hdrBytesKde2, 16)) break
                            val bb2 = ByteBuffer.wrap(hdrBytesKde2).order(ByteOrder.LITTLE_ENDIAN)
                            val ver = bb2.get().toInt() and 0xFF
                            val chan = bb2.get().toInt() and 0xFF
                            val msgType = bb2.getShort().toInt() and 0xFFFF
                            val k2Len = bb2.getShort().toInt() and 0xFFFF
                            bb2.getShort() // flags
                            val k2Seq = bb2.getLong()
                            if (ver != Desk2XRProtocol.PROTO_VER_2 || k2Len > 256) break
                            val ctTag = ByteArray(k2Len + 16)
                            if (!Desk2XRProtocol.readExact(input, ctTag, ctTag.size)) break
                            val chKey = if (chan in 0 until Desk2XRProtocol.CHAN_COUNT) v2H2cKeys?.getOrNull(chan) else null
                            if (chKey != null && k2Seq > lastH2cSeqByChan[chan]) {
                                val plain = Desk2XRProtocol.decryptKde2Packet(
                                    chKey,
                                    Desk2XRProtocol.DIR_H2C,
                                    chan,
                                    hdrBytesKde2,
                                    k2Seq,
                                    ctTag,
                                )
                                if (plain != null) {
                                    lastH2cSeqByChan[chan] = k2Seq
                                    if (chan == Desk2XRProtocol.CHAN_GAMEPAD &&
                                        msgType == Desk2XRProtocol.TYPE_GAMEPAD_FEEDBACK &&
                                        plain.size == 8
                                    ) {
                                        GamepadRouter.onHostFeedback(applicationContext, hostKeyForRegistry(), plain)
                                    } else if (chan == Desk2XRProtocol.CHAN_CONTROL &&
                                        msgType == Desk2XRProtocol.TYPE_CTRL_OPEN_AURA_VOICE
                                    ) {
                                        mainHandler.post {
                                            if (!stopFlag.get() && !isFinishing && !isDestroyed) {
                                                AuraVoiceTypingController.launch(
                                                    context = hostActivity,
                                                    hostIp = hostIp,
                                                    hostPort = hostPort,
                                                    hostToken = token,
                                                    hostKey = hostKeyForRegistry(),
                                                )
                                            }
                                        }
                                    } else if (chan == Desk2XRProtocol.CHAN_CONTROL &&
                                        msgType == Desk2XRProtocol.TYPE_CTRL_SHELL_VIEWPORT &&
                                        plain.size == 20
                                    ) {
                                        val vpb = ByteBuffer.wrap(plain).order(ByteOrder.LITTLE_ENDIAN)
                                        val vp = ShellViewportUpdate(
                                            monW = vpb.short.toInt() and 0xFFFF,
                                            monH = vpb.short.toInt() and 0xFFFF,
                                            systrayL = vpb.short.toInt() and 0xFFFF,
                                            systrayT = vpb.short.toInt() and 0xFFFF,
                                            systrayR = vpb.short.toInt() and 0xFFFF,
                                            systrayB = vpb.short.toInt() and 0xFFFF,
                                            flyoutL = vpb.short.toInt() and 0xFFFF,
                                            flyoutT = vpb.short.toInt() and 0xFFFF,
                                            flyoutR = vpb.short.toInt() and 0xFFFF,
                                            flyoutB = vpb.short.toInt() and 0xFFFF,
                                        )
                                        mainHandler.post {
                                            if (!isDisposed) {
                                                onShellViewportChanged?.invoke(vp)
                                            }
                                        }
                                    } else if (chan == Desk2XRProtocol.CHAN_CONTROL &&
                                        msgType == Desk2XRProtocol.TYPE_CTRL_SECURE_DESKTOP &&
                                        plain.size >= 1
                                    ) {
                                        val activeNow = (plain[0].toInt() and 0xFF) != 0
                                        var secW = if (srcType == "monitor" && initSrcW > 0) initSrcW else 1920
                                        var secH = if (srcType == "monitor" && initSrcH > 0) initSrcH else 1080
                                        if (plain.size >= 5) {
                                            val sb = ByteBuffer.wrap(plain).order(ByteOrder.LITTLE_ENDIAN)
                                            sb.get() // active
                                            val pw = sb.short.toInt() and 0xFFFF
                                            val ph = sb.short.toInt() and 0xFFFF
                                            if (pw >= 640 && ph >= 480) {
                                                secW = pw
                                                secH = ph
                                            }
                                        }
                                        val changed = (activeNow != secureDesktopActiveState.getAndSet(activeNow))
                                        val needReopen = activeNow && !StreamWindowRegistry.isOpen(
                                            applicationContext,
                                            StreamWindowRegistry.buildUri(hostKeyForRegistry(), "secure", "desktop"),
                                        )
                                        if (changed || needReopen) {
                                            mainHandler.post {
                                                if (!isDisposed) {
                                                    onSecureDesktopActiveChanged?.invoke(activeNow)
                                                }
                                            }
                                            StreamWindowRegistry.notifyHostSecureDesktopState(
                                                context = applicationContext,
                                                hostKey = hostKeyForRegistry(),
                                                hostId = hostId,
                                                hostName = hostName,
                                                hostIp = hostIp,
                                                hostPort = hostPort,
                                                token = token,
                                                isUsbWired = currentIsUsb,
                                                codec = reqCodec,
                                                bitrateMbps = (reqBitrate / 1_000_000).coerceIn(10, 80),
                                                secureActive = activeNow,
                                                primaryW = secW,
                                                primaryH = secH,
                                                fromLivePush = true,
                                            )
                                        }
                                    } else if (chan == Desk2XRProtocol.CHAN_CONTROL &&
                                        msgType == Desk2XRProtocol.TYPE_CTRL_WINDOWS_EPOCH &&
                                        plain.size >= 4
                                    ) {
                                        val epoch = ByteBuffer.wrap(plain).order(ByteOrder.LITTLE_ENDIAN)
                                            .int.toLong() and 0xFFFFFFFFL
                                        StreamWindowRegistry.notifyRemoteWindowsEpoch(hostKeyForRegistry(), epoch)
                                    } else if (chan == Desk2XRProtocol.CHAN_CONTROL &&
                                        msgType == Desk2XRProtocol.TYPE_CTRL_STEREO_HINT &&
                                        plain.size >= 8
                                    ) {
                                        val sb = ByteBuffer.wrap(plain).order(ByteOrder.LITTLE_ENDIAN)
                                        val sMode = sb.get().toInt() and 0xFF
                                        val sConf = sb.get().toInt() and 0xFF
                                        val sFlags = sb.short.toInt() and 0xFFFF
                                        mainHandler.post {
                                            if (!isDisposed) {
                                                onStereo3dHintChanged?.invoke(sMode, sConf, sFlags)
                                            }
                                        }
                                    } else if (chan == Desk2XRProtocol.CHAN_CONTROL &&
                                        msgType == Desk2XRProtocol.TYPE_CTRL_IDLE_KEEPALIVE
                                    ) {
                                        refreshIdleStatsIfDue()
                                        if (negotiatedProtoV2 && fbKey != null && sessionDecoderReady) {
                                            val kaNowMs = System.currentTimeMillis()
                                            val qDepth = inFlightDecFrames.get().coerceAtLeast(0)
                                            val cFlags = (if (qDepth >= 4) Desk2XRProtocol.FB_FLAG_DECODER_BACKLOG else 0) or
                                                Desk2XRProtocol.FB_FLAG_IDLE_KEEPALIVE_ACK
                                            val fbBytes = Desk2XRProtocol.buildFeedbackPayload(
                                                highestFrameId = fbHighestFrameId,
                                                rxBytesDelta = fbAccumBytes,
                                                rxFramesDelta = fbAccumFrames,
                                                decodeAvgUsDiv10 = 0,
                                                owdSlopeUsPerS = 0,
                                                decodeQueueDepth = qDepth,
                                                clientFlags = cFlags,
                                                intervalMs = (kaNowMs - fbLastSentMs).coerceIn(1L, 60_000L).toInt(),
                                            )
                                            pendingTcpFeedback.set(fbBytes)
                                            if (sendQueue.isEmpty()) {
                                                sendQueue.offer(ByteArray(0))
                                            }
                                            fbAccumBytes = 0
                                            fbAccumFrames = 0
                                            fbLastSentMs = kaNowMs
                                            fbEverSent = true
                                        }
                                    }
                                }
                            }
                            continue
                        }
                        val flags: Int
                        val w: Int
                        val h: Int
                        val ptsUs: Long
                        val payloadLen: Int
                        var frameId = 0
                        var hostSendTsUs = 0L
                        if (magic == Desk2XRProtocol.KDV2_MAGIC && negotiatedProtoV2) {
                            if (!Desk2XRProtocol.readExact(input, hdrBytesV2, 32)) break
                            val bb = ByteBuffer.wrap(hdrBytesV2).order(ByteOrder.LITTLE_ENDIAN)
                            flags = bb.getShort().toInt() and 0xFFFF
                            w = bb.getShort().toInt() and 0xFFFF
                            h = bb.getShort().toInt() and 0xFFFF
                            bb.get() // codec_id
                            lastAbrTier = bb.get().toInt() and 0xFF
                            frameId = bb.getInt()
                            ptsUs = bb.getLong()
                            hostSendTsUs = bb.getLong()
                            payloadLen = bb.getInt()
                        } else if (magic == Desk2XRProtocol.KDV1_MAGIC) {
                            if (!Desk2XRProtocol.readExact(input, hdrBytesV1, 20)) break
                            val bb = ByteBuffer.wrap(hdrBytesV1).order(ByteOrder.LITTLE_ENDIAN)
                            flags = bb.getShort().toInt() and 0xFFFF
                            w = bb.getShort().toInt() and 0xFFFF
                            h = bb.getShort().toInt() and 0xFFFF
                            bb.getShort() // reserved
                            ptsUs = bb.getLong()
                            payloadLen = bb.getInt()
                        } else {
                            break
                        }
                        if ((flags and Desk2XRProtocol.FLAG_HOST_SHUTDOWN) != 0 && payloadLen == 0) {
                            hostAnnouncedShutdown = true
                            android.util.Log.i("Desk2XR", "Host announced shutdown [$hostName $srcType:$srcId]")
                            continue
                        }
                        if ((flags and Desk2XRProtocol.FLAG_HOST_SHUTDOWN_CANCELLED) != 0 && payloadLen == 0) {
                            hostAnnouncedShutdown = false
                            android.util.Log.i("Desk2XR", "Host cancelled shutdown [$hostName $srcType:$srcId]")
                            continue
                        }
                        if ((flags and Desk2XRProtocol.FLAG_EPHEMERAL_STREAM_CLOSE) != 0 && payloadLen == 0) {
                            android.util.Log.i("Desk2XR", "Host closed ephemeral stream [$hostName $srcType:$srcId]")
                            ephemeralClosedRemotely = true
                            shouldCloseWindow = true
                            break
                        }
                        if ((flags and Desk2XRProtocol.FLAG_IDLE_KEEPALIVE) != 0 && payloadLen == 0) {
                            refreshIdleStatsIfDue()
                            continue
                        }
                        if (payloadLen <= 0 || payloadLen > 16 * 1024 * 1024) break

                        if (payloadLen > payloadBuf.size) {
                            var nextSz = payloadBuf.size
                            while (nextSz < payloadLen) nextSz *= 2
                            payloadBuf = ByteArray(nextSz)
                        }
                        if (!Desk2XRProtocol.readExact(input, payloadBuf, payloadLen)) break

                        if (sessionPackets == 0) {
                            try { s.soTimeout = 4000 } catch (_: Exception) {}
                            android.util.Log.i("Desk2XR", "Stream first KDV1 [$hostName $srcType:$srcId]: ${w}x${h} len=$payloadLen flags=0x${flags.toString(16)}")
                        }
                        sessionPackets++

                        val cursorLockedNow = (flags and Desk2XRProtocol.FLAG_CURSOR_LOCKED) != 0
                        if (cursorLockedNow != isHostCursorLocked) {
                            isHostCursorLocked = cursorLockedNow
                            PcKeyboardBridge.refreshRemoteStreamFocusState()
                            mainHandler.post {
                                refreshSurfacePointerIcon()
                                syncLocalPointerCaptureState()
                            }
                        }
                        val secureActiveNow = (flags and Desk2XRProtocol.FLAG_SECURE_DESKTOP_ACTIVE) != 0
                        if (secureActiveNow != secureDesktopActiveState.getAndSet(secureActiveNow)) {
                            mainHandler.post {
                                if (!isDisposed) {
                                    onSecureDesktopActiveChanged?.invoke(secureActiveNow)
                                }
                            }
                            StreamWindowRegistry.notifyHostSecureDesktopState(
                                context = applicationContext,
                                hostKey = hostKeyForRegistry(),
                                hostId = hostId,
                                hostName = hostName,
                                hostIp = hostIp,
                                hostPort = hostPort,
                                token = token,
                                isUsbWired = currentIsUsb,
                                codec = reqCodec,
                                bitrateMbps = (reqBitrate / 1_000_000).coerceIn(10, 80),
                                secureActive = secureActiveNow,
                                primaryW = if (srcType == "monitor" && initSrcW > 0) initSrcW else 1920,
                                primaryH = if (srcType == "monitor" && initSrcH > 0) initSrcH else 1080,
                            )
                        }
                        val secureBlockedNow = (flags and Desk2XRProtocol.FLAG_SECURE_DESKTOP_BLOCKED) != 0
                        if (secureBlockedNow != secureDesktopBlockedOverlay.getAndSet(secureBlockedNow)) {
                            if (secureBlockedNow && !isEmbeddedDockSession) {
                                notifyStatsChanged(AppI18n.s(hostActivity).streamSecureDesktopBlockedMsg)
                            } else {
                                mainHandler.post {
                                    if (!isEmbeddedDockSession && !streamDisconnectedOverlay.get() && hasRenderedFirstFrame.get()) {
                                        streamWaitBanner?.visibility = View.GONE
                                    }
                                    if (isVideoViewInitialized()) {
                                        videoView.visibility = if (externalVideoSurface != null) View.INVISIBLE else View.VISIBLE
                                        videoView.alpha = if (groupPlacementVisualActive) 0.58f else if (streamDisconnectedOverlay.get()) 0.45f else 1.0f
                                    }
                                }
                            }
                        }
                        if (srcType == "shell") {
                            val flyoutNow = (flags and Desk2XRProtocol.FLAG_SHELL_FLYOUT_OPEN) != 0
                            if (!flyoutNow && isEphemeralFlyoutStream) {
                                ephemeralClosedRemotely = true
                            }
                            if (!shellFlyoutStateInitialized || flyoutNow != shellFlyoutOpenState.get()) {
                                shellFlyoutStateInitialized = true
                                shellFlyoutOpenState.set(flyoutNow)
                                mainHandler.post {
                                    if (!isDisposed) {
                                        onShellFlyoutOpenChanged?.invoke(flyoutNow)
                                    }
                                }
                            }
                        }
                        val isKey = (flags and Desk2XRProtocol.FLAG_KEYFRAME) != 0
                        val resChanged = (flags and Desk2XRProtocol.FLAG_RES_CHANGED) != 0
                        val isHevc = (flags and Desk2XRProtocol.FLAG_HEVC) != 0
                        val is10Bit = (flags and Desk2XRProtocol.FLAG_10BIT) != 0
                        val isAv1 = (flags and Desk2XRProtocol.FLAG_AV1) != 0
                        val deliveredCodec = when {
                            isAv1 -> "av1"
                            isHevc && is10Bit -> "hevc10"
                            isHevc -> "hevc"
                            else -> "h264"
                        }
                        if (isKey && deliveredCodec != reqCodec) {
                            android.util.Log.i("Desk2XR", "Host delivered fallback codec=$deliveredCodec (requested=$reqCodec) [$hostName $srcType:$srcId]")
                            persistHostCodecFallback(deliveredCodec)
                        }
                        val needReconfigForSurface = pendingSurfaceSwitch.get()
                        if ((codec == null || needReconfigForSurface || resChanged || w != codecWidth || h != codecHeight || isAv1 != codecIsAv1 || isHevc != codecIsHevc || is10Bit != codecIs10Bit) && isKey) {
                            if (!surfaceReady && externalVideoSurface == null && (isEphemeralFlyoutStream || isEphemeralSecureStream) && !surfaceEverCreated) {
                                val waitDeadline = SystemClock.uptimeMillis() + 1500L
                                while (!surfaceReady && externalVideoSurface == null && !stopFlag.get() && SystemClock.uptimeMillis() < waitDeadline) {
                                    Thread.sleep(2L)
                                }
                            }
                            val activeSurf = resolveActiveDecodeSurface()
                            if ((!surfaceReady && externalVideoSurface == null) || activeSurf == null || !activeSurf.isValid) {
                                if (isEphemeralFlyoutStream || isEphemeralSecureStream) {
                                    break
                                }
                            } else if (isAv1) {
                                pendingSurfaceSwitch.set(false)
                                configureAv1Codec(w, h)
                            } else if (isHevc) {
                                val csd0 = Desk2XRProtocol.extractHevcCsd0(payloadBuf, payloadLen)
                                if (csd0 != null) {
                                    pendingSurfaceSwitch.set(false)
                                    configureHevcCodec(w, h, csd0, is10Bit)
                                }
                            } else {
                                val (sps, pps) = Desk2XRProtocol.extractSpsPps(payloadBuf, payloadLen)
                                if (sps != null && pps != null) {
                                    pendingSurfaceSwitch.set(false)
                                    configureAvcCodec(w, h, sps, pps)
                                }
                            }
                        }
                        if (codec != null && codecIsAv1 == isAv1 && codecIsHevc == isHevc && codecIs10Bit == is10Bit) {
                            sessionDecoderReady = true
                        }

                        feedDecoder(payloadBuf, payloadLen, ptsUs, isKey)

                        statBytes += payloadLen
                        val nowMs = System.currentTimeMillis()
                        if (negotiatedProtoV2 && fbKey != null && frameId != 0) {
                            fbHighestFrameId = frameId
                            fbAccumBytes += payloadLen
                            fbAccumFrames++
                            if (hostSendTsUs >= ptsUs && (hostSendTsUs - ptsUs) < 500_000L) {
                                encAccumUs += (hostSendTsUs - ptsUs)
                                encSampleCount++
                            }
                            val arrUs = SystemClock.elapsedRealtimeNanos() / 1000L
                            val rawDiffUs = arrUs - hostSendTsUs
                            if (!hasOwdBase) {
                                owdT0Us = arrUs
                                owdBaselineUs = rawDiffUs
                                hasOwdBase = true
                            } else if (rawDiffUs < owdBaselineUs) {
                                owdBaselineUs = rawDiffUs
                            }
                            owdRingT[owdRingHead] = (arrUs - owdT0Us) / 1_000_000.0
                            owdRingY[owdRingHead] = (rawDiffUs - owdBaselineUs).toDouble()
                            owdRingHead = (owdRingHead + 1) and 31
                            if (owdRingCount < 32) owdRingCount++

                            val fbDtMs = nowMs - fbLastSentMs
                            if (!fbEverSent || fbDtMs >= 120L) {
                                var slopeUsPerS = 0
                                if (owdRingCount >= 6) {
                                    var sumT = 0.0
                                    var sumY = 0.0
                                    for (k in 0 until owdRingCount) {
                                        sumT += owdRingT[k]
                                        sumY += owdRingY[k]
                                    }
                                    val meanT = sumT / owdRingCount
                                    val meanY = sumY / owdRingCount
                                    var num = 0.0
                                    var den = 0.0
                                    for (k in 0 until owdRingCount) {
                                        val dt = owdRingT[k] - meanT
                                        num += dt * (owdRingY[k] - meanY)
                                        den += dt * dt
                                    }
                                    if (den > 1e-4) {
                                        slopeUsPerS = (num / den).toInt().coerceIn(-500_000, 500_000)
                                    }
                                }
                                val decUsAvg = synchronized(decTimeLock) {
                                    if (decCount > 0) (decAccumNs / 1000L) / decCount else 0L
                                }
                                val qDepth = inFlightDecFrames.get().coerceAtLeast(0)
                                val cFlags = if (qDepth >= 4) Desk2XRProtocol.FB_FLAG_DECODER_BACKLOG else 0
                                val fbBytes = Desk2XRProtocol.buildFeedbackPayload(
                                    highestFrameId = fbHighestFrameId,
                                    rxBytesDelta = fbAccumBytes,
                                    rxFramesDelta = fbAccumFrames,
                                    decodeAvgUsDiv10 = (decUsAvg / 10L).toInt().coerceIn(0, 65535),
                                    owdSlopeUsPerS = slopeUsPerS,
                                    decodeQueueDepth = qDepth,
                                    clientFlags = cFlags,
                                    intervalMs = fbDtMs.toInt().coerceAtLeast(1),
                                )
                                if (udpVerified.get() && udpTargetAddr != null) {
                                    pendingUdpFeedback.set(fbBytes)
                                } else {
                                    pendingTcpFeedback.set(fbBytes)
                                }
                                if (sendQueue.isEmpty()) {
                                    sendQueue.offer(ByteArray(0))
                                }
                                fbAccumBytes = 0
                                fbAccumFrames = 0
                                fbLastSentMs = nowMs
                                fbEverSent = true
                            }
                        }
                        if (nowMs - statLastMs >= 1000) {
                            val elapsedMs = (nowMs - statLastMs).coerceAtLeast(1L)
                            val rendered = renderedFrames.getAndSet(0)
                            sessionDecodedFrames += rendered
                            val fpsVal = rendered * 1000.0 / elapsedMs
                            val mbpsVal = (statBytes * 8.0) / (elapsedMs * 1000.0)
                            val avgDecMs: Double
                            synchronized(decTimeLock) {
                                avgDecMs = if (decCount > 0) (decAccumNs / 1_000_000.0) / decCount else 0.0
                                decAccumNs = 0L
                                decCount = 0
                            }
                            val avgEncMs = if (encSampleCount > 0) (encAccumUs / 1000.0) / encSampleCount else 0.0
                            encAccumUs = 0L
                            encSampleCount = 0
                            val codecTag = when {
                                codecIsAv1 -> "AV1"
                                codecIsHevc && codecIs10Bit -> "HEVC10"
                                codecIsHevc -> "HEVC"
                                else -> "H264"
                            }
                            val linkTag = when {
                                currentIsUsb || hostIp == "127.0.0.1" -> "USB"
                                negotiatedProtoV2 && lastAbrTier == Desk2XRProtocol.ABR_TIER_WAN_RELAY -> "Relay"
                                (negotiatedProtoV2 && lastAbrTier == Desk2XRProtocol.ABR_TIER_TAILSCALE_DIRECT) ||
                                    HostDiscovery.isTailscaleOrCgnatAddress(hostIp) -> "Tailscale"
                                else -> "Wi-Fi"
                            }
                            val msg = if (negotiatedProtoV2 && avgEncMs > 0.05) {
                                String.format("[%s] %s %dx%d | %.0f fps | %.1f Mbps | enc %.1fms dec %.1fms", linkTag, codecTag, codecWidth, codecHeight, fpsVal, mbpsVal, avgEncMs, avgDecMs)
                            } else {
                                String.format("[%s] %s %dx%d | %.0f fps | %.1f Mbps | dec %.1fms", linkTag, codecTag, codecWidth, codecHeight, fpsVal, mbpsVal, avgDecMs)
                            }
                            android.util.Log.i("Desk2XR", "STATS [$srcType:$srcId] $msg")
                            AuraPerfMonitor.report2dStreamStats(
                                "$hostId:$srcType:$srcId",
                                fpsVal.toFloat(),
                                mbpsVal.toFloat(),
                                avgDecMs.toFloat(),
                            )
                            notifyStatsChanged(msg)
                            statBytes = 0
                            statLastMs = nowMs

                            if (sessionPackets > 0 && !sessionDecoderReady && reqCodec != "h264" && (nowMs - sessionStartMs) >= 2200L) {
                                val nextFallback = if (reqCodec == "av1") "hevc" else "h264"
                                android.util.Log.w("Desk2XR", "Stream received $sessionPackets packets over ${nowMs - sessionStartMs}ms on $hostName ($srcType:$srcId) without configuring $reqCodec decoder; falling back to $nextFallback")
                                persistHostCodecFallback(nextFallback)
                                pendingHandover = true
                                notifyStatsChanged(AppI18n.s(hostActivity).streamFallbackH264Msg)
                                break
                            }

                            statsTickCount++
                            if (!(currentIsUsb || hostIp == "127.0.0.1") &&
                                hostId.isNotEmpty() && !hostId.startsWith("ip:") &&
                                (statsTickCount % 4 == 0) &&
                                !pendingHandover &&
                                usbUpgradeProbing.compareAndSet(false, true)
                            ) {
                                Thread({
                                    try {
                                        val usbHost = Desk2XRProtocol.fetchHostInfo("127.0.0.1", hostPort, 200, "usb")
                                        if (usbHost != null && usbHost.hostId == hostId && !stopFlag.get() && !(currentIsUsb || hostIp == "127.0.0.1")) {
                                            val prefs = getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                                            val usbTok = HostStore.findToken(prefs, usbHost) ?: token
                                            android.util.Log.i("Desk2XR", "USB bridge matched hostId=$hostId while streaming on Wi-Fi, upgrading to 127.0.0.1")
                                            AudioBridge.notifyTransportSwitched("127.0.0.1", usbTok, applicationContext, usbHost.hostId)
                                            PcKeyboardBridge.notifyTransportSwitched("127.0.0.1", usbTok, applicationContext, usbHost.hostId)
                                            onTransportUpdated("127.0.0.1", usbTok, true)
                                        }
                                    } catch (_: Exception) {
                                    } finally {
                                        usbUpgradeProbing.set(false)
                                    }
                                }, "usb-upgrade-probe").apply { isDaemon = true }.start()
                            }
                        }
                    }
                    val canContinue = (surfaceReady || ((isEphemeralFlyoutStream || isEphemeralSecureStream) && !surfaceEverCreated))
                    if (!stopFlag.get() && canContinue && !shouldCloseWindow && !pendingHandover &&
                        sessionPackets > 0 && sessionDecodedFrames == 0 && !sessionDecoderReady && reqCodec != "h264"
                    ) {
                        val nextFallback = if (reqCodec == "av1") "hevc" else "h264"
                        android.util.Log.w("Desk2XR", "Stream ended with 0 rendered frames (packets=$sessionPackets) using codec=$reqCodec on $hostName ($srcType:$srcId); falling back to $nextFallback")
                        persistHostCodecFallback(nextFallback)
                        pendingHandover = true
                        notifyStatsChanged(AppI18n.s(hostActivity).streamFallbackH264Msg)
                    } else if (!stopFlag.get() && canContinue && !shouldCloseWindow) {
                        val s = AppI18n.s(hostActivity)
                        notifyStatsChanged(if (pendingHandover) s.streamSwitchingRoute else s.streamDisconnectedRetry)
                    }
                }
            } catch (e: Exception) {
                if (!stopFlag.get() && !pendingHandover) {
                    android.util.Log.w("Desk2XR", "Stream socket exception [$hostName $hostIp $srcType:$srcId codec=$reqCodec]: ${e.javaClass.simpleName}: ${e.message}")
                }
                if (!stopFlag.get()) {
                    if (sessionDecodedFrames == 0 && reqCodec != "h264" && e is SocketTimeoutException) {
                        persistHostCodecFallback("h264")
                        pendingHandover = true
                        notifyStatsChanged(AppI18n.s(hostActivity).streamFallbackH264Msg)
                    } else {
                        notifyStatsChanged(AppI18n.s(hostActivity).streamReconnecting)
                    }
                }
            } finally {
                connAlive.set(false)
                secureDesktopBlockedOverlay.set(false)
                fastUdpGamepadSender = null
                if (isHostCursorLocked) {
                    isHostCursorLocked = false
                    PcKeyboardBridge.refreshRemoteStreamFocusState()
                    mainHandler.post {
                        refreshSurfacePointerIcon()
                        syncLocalPointerCaptureState()
                    }
                }
                try { sock?.close() } catch (_: Exception) {}
                if (streamSocket === sock) {
                    streamSocket = null
                }
                try { localSendThread?.join(300) } catch (_: Exception) {}
            }

            if (stopFlag.get() || (!surfaceReady && !((isEphemeralFlyoutStream || isEphemeralSecureStream) && !surfaceEverCreated))) break
            if (shouldCloseWindow) {
                StreamWindowRegistry.notifySourceInvalidated(hostKeyForRegistry())
                mainHandler.post { closeSelfWindow() }
                break
            }
            if ((isEphemeralFlyoutStream || isEphemeralSecureStream) && !pendingHandover) {
                android.util.Log.i("Desk2XR", "Ephemeral stream ended [$hostName $srcType:$srcId frames=$sessionDecodedFrames]; closing without retry")
                ephemeralClosedRemotely = true
                StreamWindowRegistry.notifySourceInvalidated(hostKeyForRegistry())
                mainHandler.post { closeSelfWindow() }
                break
            }
            if (hostAnnouncedShutdown && !pendingHandover) {
                val stillUp = Desk2XRProtocol.fetchHostInfo(hostIp, hostPort, 450) != null
                if (!stillUp) {
                    android.util.Log.i("Desk2XR", "Host shutdown confirmed by signal loss [$hostName $srcType:$srcId]; closing immediately")
                    StreamWindowRegistry.notifySourceInvalidated(hostKeyForRegistry())
                    mainHandler.post { closeSelfWindow() }
                    break
                }
            }
            if (!pendingHandover) {
                streamDisconnectedOverlay.set(true)
                notifyStatsChanged(AppI18n.s(hostActivity).streamReconnecting)
            }

            var sourceMissing = false
            var hostReachable = false
            val wasHandover = pendingHandover
            pendingHandover = false
            if (token.isNotEmpty() && hostIp.isNotEmpty() && !wasHandover) {
                try {
                    val src = Desk2XRProtocol.fetchSources(hostIp, hostPort, token)
                    hostReachable = true
                    val stillPresent = when (srcType) {
                        "monitor" -> src.monitors.any { it.id == srcId || it.device == srcId }
                        "shell" -> if (srcId == "flyout") src.shellTaskbar?.flyoutOpen == true else src.shellTaskbar?.available == true
                        "secure" -> src.secureDesktopActive
                        else -> src.windows.any { it.id == srcId }
                    }
                    if (!stillPresent) {
                        sourceMissing = true
                    } else {
                        consecutiveMissingCount = 0
                    }
                } catch (_: Exception) {
                    if (hostId.isNotEmpty()) {
                        val prefs = getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                        val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == hostId }
                        val probeList = (listOf("127.0.0.1") + (saved?.addresses ?: emptyList()))
                            .filter { it.isNotEmpty() }
                            .distinct()
                        val matches = java.util.Collections.synchronizedList(ArrayList<DiscoveredHost>())
                        val probeThreads = probeList.map { candIp ->
                            Thread {
                                val tmo = if (candIp == "127.0.0.1") 280 else 900
                                val info = Desk2XRProtocol.fetchHostInfo(candIp, hostPort, tmo)
                                val matchesHost = if (hostId.startsWith("ip:")) {
                                    candIp == hostId.removePrefix("ip:")
                                } else {
                                    info?.hostId == hostId
                                }
                                if (info != null && matchesHost) {
                                    matches.add(info)
                                }
                            }.apply { isDaemon = true; start() }
                        }
                        for (t in probeThreads) {
                            try { t.join(1050) } catch (_: InterruptedException) {}
                        }
                        val best = synchronized(matches) {
                            matches.minByOrNull { HostDiscovery.transportRank(it) }
                        }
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
                                val src2 = Desk2XRProtocol.fetchSources(hostIp, hostPort, token)
                                hostReachable = true
                                val stillPresent = when (srcType) {
                                    "monitor" -> src2.monitors.any { it.id == srcId || it.device == srcId }
                                    "shell" -> if (srcId == "flyout") src2.shellTaskbar?.flyoutOpen == true else src2.shellTaskbar?.available == true
                                    "secure" -> src2.secureDesktopActive
                                    else -> src2.windows.any { it.id == srcId }
                                }
                                if (!stillPresent) {
                                    sourceMissing = true
                                } else {
                                    consecutiveMissingCount = 0
                                }
                            } catch (_: Exception) {}
                        }
                    }
                }
            }

            if (sourceMissing) {
                consecutiveMissingCount++
                val closeLimit = if (srcType == "monitor") 3 else 2
                if (consecutiveMissingCount >= closeLimit) {
                    if (srcType == "secure" || srcType == "shell") {
                        ephemeralClosedRemotely = true
                    }
                    StreamWindowRegistry.notifySourceInvalidated(hostKey)
                    mainHandler.post { closeSelfWindow() }
                    break
                }
            }

            if (wasHandover) {
                hostReachable = true
            }
            if (!hostReachable && !wasHandover) {
                consecutiveFailures++
                if (hostAnnouncedShutdown || (wasRestoredFromKill && consecutiveFailures >= 2) || consecutiveFailures >= 5) {
                    StreamWindowRegistry.notifySourceInvalidated(hostKey)
                    mainHandler.post { closeSelfWindow() }
                    break
                }
                if (consecutiveFailures >= 2) {
                    notifyStatsChanged(AppI18n.fmt(AppI18n.s(hostActivity).streamHostUnresponsiveFmt, consecutiveFailures))
                }
            } else {
                consecutiveFailures = 0
            }

            try {
                Thread.sleep(if (wasHandover) 25L else if (hostReachable) 350L else 800L)
            } catch (_: InterruptedException) {
                break
            }
        }
        AuraPerfMonitor.clear2dStreamStats("$hostId:$srcType:$srcId")
        netThread = null
    }.apply { isDaemon = true; start() }
}


internal fun StreamPanelSession.selectLowLatencyDecoder(mime: String): Pair<MediaCodec, String> {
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
        android.util.Log.i("Desk2XR", "Selected decoder: ${bestInfo.name} ($mime)")
        return mc to bestInfo.name
    }
    val mc = MediaCodec.createDecoderByType(mime)
    android.util.Log.i("Desk2XR", "Selected decoder: ${mc.name} ($mime)")
    return mc to mc.name
}

internal fun StreamPanelSession.applyLowLatencyFormat(fmt: MediaFormat, decoderName: String) {
    fmt.setInteger(MediaFormat.KEY_LOW_LATENCY, 1)
    fmt.setInteger(MediaFormat.KEY_PRIORITY, 0)
    val normFps = reqFps.coerceIn(30, 120)
    fmt.setInteger(MediaFormat.KEY_FRAME_RATE, normFps)
    fmt.setInteger(MediaFormat.KEY_OPERATING_RATE, maxOf(normFps, 90))
    fmt.setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT709)
    fmt.setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_LIMITED)
    fmt.setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO)
    if (decoderName.contains("qti", ignoreCase = true) || decoderName.contains("qcom", ignoreCase = true)) {
        fmt.setInteger("vendor.qti-ext-dec-low-latency.enable", 1)
        fmt.setInteger("vendor.qti-ext-dec-picture-order.enable", if (decoderName.startsWith("c2.", ignoreCase = true)) 1 else 0)
        fmt.setInteger("vendor.qti-ext-dec-frame-drop.enable", 1)
    }
}

internal fun StreamPanelSession.configureAv1Codec(w: Int, h: Int) {
    val surf = resolveActiveDecodeSurface() ?: return
    releaseCodec()
    try {
        val (mc, decName) = selectLowLatencyDecoder("video/av01")
        val fmt = MediaFormat.createVideoFormat("video/av01", w, h).apply {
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
            codecIsAv1 = true
            codecIsHevc = false
            codecIs10Bit = false
            needKeyframe = true
            startDrainThreadLocked(mc)
        }
        onCodecConfigured(w, h)
    } catch (e: Exception) {
        android.util.Log.e("Desk2XR", "AV1 configure failed: ${e.message}")
        releaseCodec()
        if (reqCodec == "av1") {
            persistHostCodecFallback("hevc")
            pendingHandover = true
            Thread { try { streamSocket?.close() } catch (_: Exception) {} }.start()
        }
    }
}

internal fun StreamPanelSession.configureHevcCodec(w: Int, h: Int, csd0: ByteArray, is10Bit: Boolean) {
    val surf = resolveActiveDecodeSurface() ?: return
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
            codecIsAv1 = false
            codecIsHevc = true
            codecIs10Bit = is10Bit
            needKeyframe = true
            startDrainThreadLocked(mc)
        }
        onCodecConfigured(w, h)
    } catch (e: Exception) {
        android.util.Log.e("Desk2XR", "HEVC configure failed (10bit=$is10Bit): ${e.message}")
        releaseCodec()
        if (is10Bit && reqCodec == "hevc10") {
            persistHostCodecFallback("hevc")
            pendingHandover = true
            Thread { try { streamSocket?.close() } catch (_: Exception) {} }.start()
        }
    }
}

internal fun StreamPanelSession.configureAvcCodec(w: Int, h: Int, sps: ByteArray, pps: ByteArray) {
    val surf = resolveActiveDecodeSurface() ?: return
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
            codecIsAv1 = false
            codecIsHevc = false
            codecIs10Bit = false
            needKeyframe = true
            startDrainThreadLocked(mc)
        }
        onCodecConfigured(w, h)
    } catch (e: Exception) {
        android.util.Log.e("Desk2XR", "AVC configure failed: ${e.message}")
        releaseCodec()
    }
}


internal fun StreamPanelSession.onCodecConfigured(w: Int, h: Int) {
    mainHandler.post {
        applyTargetSurfaceFrameRate(resolveActiveDecodeSurface())
        if (externalVideoSurface == null) {
            surfaceView?.holder?.setFixedSize(w, h)
            textureView?.surfaceTexture?.setDefaultBufferSize(w, h)
            updateSurfaceAspectRatio()
        }
        onDecodedSizeChanged?.invoke(w, h)
        if (pendingQualitySwitchToast) {
            pendingQualitySwitchToast = false
            val codecLabel = when {
                codecIsAv1 -> "AV1 8bit"
                codecIsHevc && codecIs10Bit -> "HEVC 10bit"
                codecIsHevc -> "HEVC 8bit"
                else -> "H264"
            }
            Toast.makeText(
                hostActivity,
                AppI18n.fmt(AppI18n.s(hostActivity).streamSwitchedToastFmt, codecLabel, w, h),
                Toast.LENGTH_SHORT
            ).show()
        }
        if (w != lastAppliedXrW || h != lastAppliedXrH) {
            val prevW = lastAppliedXrW
            val prevH = lastAppliedXrH
            val hadPrevSize = (prevW > 0 && prevH > 0)
            lastAppliedXrW = w
            lastAppliedXrH = h
            if (hadPrevSize) {
                StreamWindowRegistry.notifySourceInvalidated(hostKey)
            }
            mainHandler.removeCallbacks(aspectAdaptRunnable)
            val nowMs = SystemClock.uptimeMillis()
            if (isEmbeddedInFullSpacePanel && !hadPrevSize) {
                if (pendingUserResizeAfterFirstFrame) {
                    pendingUserResizeAfterFirstFrame = false
                    mainHandler.removeCallbacks(aspectAdaptRunnable)
                    mainHandler.postDelayed(aspectAdaptRunnable, 80L)
                } else if (!fullSpaceUserResizeInProgress && (abs(w - initSrcW) > 16 || abs(h - initSrcH) > 16)) {
                    suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, nowMs + 600L)
                    FullSpaceSessionController.onEmbeddedStreamSizeOrAspectChanged(
                        streamUriStr, w, h, aspectRatioLocked, snapSize = true
                    )
                }
                return@post
            }
            val isRecentXrWinResize = (srcType == "window" && (nowMs - lastXrInitiatedWindowResizeMs) < 2200L)
            if (isEmbeddedInFullSpacePanel && srcType == "window" && hadPrevSize && !isRecentXrWinResize) {
                if (fullSpaceUserResizeInProgress) return@post
                suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, nowMs + 1600L)
                FullSpaceSessionController.onEmbeddedStreamSizeOrAspectChanged(
                    streamUriStr,
                    w,
                    h,
                    aspectRatioLocked,
                    snapSize = true,
                    prevRawW = prevW,
                    prevRawH = prevH,
                )
                return@post
            }
            if (isRecentXrWinResize) {
                if (fullSpaceUserResizeInProgress) return@post
                val curNw = rootFrame.width
                val curNh = rootFrame.height
                if (curNw >= 320 && curNh >= 240) {
                    val userDraggedFurther = lastUserDragW > 0 && lastUserDragH > 0 &&
                        (abs(curNw - lastUserDragW) >= 24 || abs(curNh - lastUserDragH) >= 24)
                    if (userDraggedFurther) {
                        if (!aspectAdaptInFlight.get()) {
                            mainHandler.postDelayed(aspectAdaptRunnable, 120L)
                        }
                    } else {
                        val curVidH = (curNh - deckBarHeightForWidth(curNw)).coerceAtLeast(160)
                        val curRatio = curNw.toDouble() / curVidH.toDouble()
                        val codecRatio = w.toDouble() / h.toDouble()
                        if (abs(ln(curRatio / codecRatio)) > 0.015) {
                            suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, nowMs + 1600L)
                            if (isEmbeddedInFullSpacePanel) {
                                FullSpaceSessionController.onEmbeddedStreamSizeOrAspectChanged(
                                    streamUriStr, w, h, aspectRatioLocked, snapSize = true
                                )
                            } else {
                                applyXrPreferredAspectRatio(w, h, aspectRatioLocked, snapNowIfUnlocked = true, snapHsmSize = true)
                            }
                        } else if (isEmbeddedInFullSpacePanel) {
                            val targetPxW = FullSpaceGeometry.clampPanelPixels(w, h).first
                            if (abs(curNw - targetPxW) > 16) {
                                suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, nowMs + 1600L)
                                FullSpaceSessionController.onEmbeddedStreamSizeOrAspectChanged(
                                    streamUriStr, w, h, aspectRatioLocked, snapSize = true
                                )
                            }
                        }
                    }
                }
                return@post
            }
            suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, nowMs + 2600L)
            val wasUserAreaDrag = pendingSnapToUserArea && lastUserDragW > 0 && lastUserDragH > 0
            val (reqW, reqH) = if (wasUserAreaDrag) {
                pendingSnapToUserArea = false
                val dragVidH = (lastUserDragH - deckBarHeightForWidth(lastUserDragW)).coerceAtLeast(160)
                val userArea = lastUserDragW.toDouble() * dragVidH.toDouble()
                val newRatio = w.toDouble() / h.toDouble()
                val snapH = sqrt(userArea / newRatio).toInt().coerceAtLeast(480)
                val snapW = (snapH * newRatio).toInt().coerceAtLeast(480)
                snapW to snapH
            } else {
                w to h
            }
            val doSnapHsm = (hadPrevSize || isEphemeralFlyoutStream) && !wasUserAreaDrag
            applyXrPreferredAspectRatio(
                w,
                h,
                aspectRatioLocked,
                snapNowIfUnlocked = true,
                snapHsmSize = doSnapHsm,
            ) {
                if (!doSnapHsm || (reqW > 3408 && aspectRatioLocked && !stopFlag.get() && !isFinishing && !isDestroyed)) {
                    requestXrSpatialPixelSize(reqW, reqH)
                }
            }
            if (!doSnapHsm) {
                requestXrSpatialPixelSize(reqW, reqH)
            }
        }
    }
}

internal fun StreamPanelSession.startDrainThreadLocked(mc: MediaCodec) {
    codecRunning.set(true)
    drainThread = Thread {
        try { Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY) } catch (_: Exception) {}
        val info = MediaCodec.BufferInfo()
        val nextInfo = MediaCodec.BufferInfo()
        while (codecRunning.get() && !stopFlag.get()) {
            try {
                var outIdx = mc.dequeueOutputBuffer(info, 16_000)
                if (outIdx >= 0) {
                    var nextIdx = mc.dequeueOutputBuffer(nextInfo, 0)
                    while (nextIdx >= 0) {
                        val staleNow = System.nanoTime()
                        val stalePts = info.presentationTimeUs
                        synchronized(decTimeLock) {
                            for (k in 0 until 64) {
                                if (submitPtsUs[k] == stalePts && submitNano[k] > 0L) {
                                    decAccumNs += (staleNow - submitNano[k]).coerceAtLeast(0L)
                                    decCount++
                                    submitNano[k] = 0L
                                    break
                                }
                            }
                        }
                        mc.releaseOutputBuffer(outIdx, false)
                        inFlightDecFrames.updateAndGet { v -> if (v > 0) v - 1 else 0 }
                        info.set(nextInfo.offset, nextInfo.size, nextInfo.presentationTimeUs, nextInfo.flags)
                        outIdx = nextIdx
                        nextIdx = mc.dequeueOutputBuffer(nextInfo, 0)
                    }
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
                    inFlightDecFrames.updateAndGet { v -> if (v > 0) v - 1 else 0 }
                    renderedFrames.incrementAndGet()
                    val firstNow = hasRenderedFirstFrame.compareAndSet(false, true)
                    val reconnectedNow = streamDisconnectedOverlay.compareAndSet(true, false)
                    if (firstNow || reconnectedNow) {
                        mainHandler.post {
                            if (!isEmbeddedDockSession && !secureDesktopBlockedOverlay.get()) {
                                streamWaitBanner?.visibility = View.GONE
                            }
                            if (isVideoViewInitialized()) {
                                videoView.visibility = if (externalVideoSurface != null) View.INVISIBLE else View.VISIBLE
                                videoView.alpha = if (groupPlacementVisualActive) 0.58f else if (secureDesktopBlockedOverlay.get()) 0.45f else 1.0f
                            }
                            refreshSurfacePointerIcon()
                        }
                    }
                } else if (outIdx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED && isEmbeddedDockSession) {
                    val outFmt = mc.outputFormat
                    val visW = if (outFmt.containsKey("crop-left") && outFmt.containsKey("crop-right")) {
                        outFmt.getInteger("crop-right") - outFmt.getInteger("crop-left") + 1
                    } else if (outFmt.containsKey(MediaFormat.KEY_WIDTH)) {
                        outFmt.getInteger(MediaFormat.KEY_WIDTH)
                    } else {
                        0
                    }
                    val visH = if (outFmt.containsKey("crop-top") && outFmt.containsKey("crop-bottom")) {
                        outFmt.getInteger("crop-bottom") - outFmt.getInteger("crop-top") + 1
                    } else if (outFmt.containsKey(MediaFormat.KEY_HEIGHT)) {
                        outFmt.getInteger(MediaFormat.KEY_HEIGHT)
                    } else {
                        0
                    }
                    if (visW > 0 && visH > 0) {
                        mainHandler.post { onDecodedSizeChanged?.invoke(visW, visH) }
                    }
                }
            } catch (_: IllegalStateException) {
                break
            } catch (_: Exception) {
                if (!codecRunning.get() || stopFlag.get()) break
            }
        }
    }.apply {
        name = "Desk2XRCodecDrain"
        isDaemon = true
        start()
    }
}

internal fun StreamPanelSession.feedDecoder(payload: ByteArray, length: Int, ptsUs: Long, isKey: Boolean) {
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
            inFlightDecFrames.incrementAndGet()
            mc.queueInputBuffer(inIdx, 0, length, ptsUs, flags)
        } else {
            needKeyframe = true
            enqueueKdi(Desk2XRProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
        }
    } catch (_: Exception) {
        needKeyframe = true
        enqueueKdi(Desk2XRProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
    }
}

internal fun StreamPanelSession.releaseCodec() {
    codecRunning.set(false)
    val dt = drainThread
    drainThread = null
    if (dt != null && dt !== Thread.currentThread()) {
        try { dt.join(200) } catch (_: Exception) {}
    }
    synchronized(codecLock) {
        try { codec?.flush() } catch (_: Exception) {}
        try { codec?.stop() } catch (_: Exception) {}
        try { codec?.release() } catch (_: Exception) {}
        codec = null
        needKeyframe = true
        inFlightDecFrames.set(0)
    }
}
