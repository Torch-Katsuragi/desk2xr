package com.k_root.desk2xr

import android.content.ClipData
import android.content.ClipboardManager
import android.content.ComponentName
import android.content.Context
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.util.Log
import android.view.inputmethod.InputMethodManager
import android.widget.Toast
import java.io.BufferedInputStream
import java.io.OutputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean

object PcKeyboardBridge {
    private const val TAG = "Desk2XR-KB"
    private const val KDK1_MAGIC = 0x4B444B31

    const val CMD_HEARTBEAT = 1
    const val CMD_COMMIT_TEXT = 2
    const val CMD_COMPOSING_TEXT = 3
    const val CMD_KEY_ACTION = 4
    const val CMD_HOST_STOPPED = 5
    const val CMD_CLIENT_STOP = 6
    const val CMD_SET_PC_CLIPBOARD = 7
    const val CMD_EDITOR_STATE = 8
    const val CMD_BRIDGE_CAPS = 9

    const val MOD_SHIFT = 0x0100
    const val MOD_CTRL = 0x0200
    const val MOD_ALT = 0x0400

    const val ACT_BACKSPACE = 1
    const val ACT_DELETE = 2
    const val ACT_ENTER = 3
    const val ACT_TAB = 4
    const val ACT_ESCAPE = 5
    const val ACT_LEFT = 6
    const val ACT_RIGHT = 7
    const val ACT_UP = 8
    const val ACT_DOWN = 9
    const val ACT_HOME = 10
    const val ACT_END = 11
    const val ACT_PAGE_UP = 12
    const val ACT_PAGE_DOWN = 13
    const val ACT_SELECT_ALL = 20
    const val ACT_CUT = 21
    const val ACT_COPY = 22
    const val ACT_PASTE = 23
    const val ACT_UNDO = 24
    const val ACT_REDO = 25

    @Volatile
    var isRunning: Boolean = false
        private set

    @Volatile
    var mouseActive: Boolean = false
        private set

    @Volatile
    var clipboardOnly: Boolean = false
        private set

    @Volatile
    private var lastEditorActive: Boolean = false

    private val stopFlag = AtomicBoolean(true)
    private var activeSock: Socket? = null
    private var netThread: Thread? = null
    private val sendQueue = LinkedBlockingQueue<ByteArray>()
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val mainHandler = Handler(Looper.getMainLooper())

    @Volatile
    private var appCtx: Context? = null
    @Volatile
    private var currentHostId: String = ""
    @Volatile
    private var currentIp: String = ""
    @Volatile
    private var currentPort: Int = Desk2XRProtocol.DEFAULT_TCP_PORT
    @Volatile
    private var currentToken: String = ""

    fun addListener(l: () -> Unit) {
        listeners.add(l)
    }

    fun removeListener(l: () -> Unit) {
        listeners.remove(l)
    }

    private fun notifyListeners() {
        mainHandler.post {
            for (l in listeners) l.invoke()
        }
    }

    fun isImeEnabled(context: Context): Boolean {
        val imm = context.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager ?: return false
        val targetPkg = context.packageName
        val targetCls = PcKeyboardImeService::class.java.name
        return imm.enabledInputMethodList.any {
            it.packageName == targetPkg && it.serviceName == targetCls
        }
    }

    fun isImeSelected(context: Context): Boolean {
        val current = Settings.Secure.getString(context.contentResolver, Settings.Secure.DEFAULT_INPUT_METHOD) ?: return false
        val expected = ComponentName(context, PcKeyboardImeService::class.java)
        val parsed = ComponentName.unflattenFromString(current)
        return parsed == expected
    }

    @Synchronized
    fun start(
        ip: String,
        port: Int,
        token: String,
        context: Context,
        hostId: String = "",
        clipOnly: Boolean = false,
    ) {
        if (ip.isEmpty() || token.isEmpty()) return
        appCtx = context.applicationContext
        if (hostId.isNotEmpty()) currentHostId = hostId
        currentIp = ip
        currentPort = port
        currentToken = token
        clipboardOnly = clipOnly

        stopSessionLocked(sendStopPacket = true, restoreKeyboard = false)

        stopFlag.set(false)
        isRunning = true
        sendQueue.clear()
        notifyListeners()

        netThread = Thread {
            runBridgeLoop()
        }.apply {
            isDaemon = true
            start()
        }
    }

    @Synchronized
    fun stop(restoreKeyboard: Boolean = false) {
        val wasRunning = isRunning
        stopSessionLocked(sendStopPacket = true, restoreKeyboard = restoreKeyboard)
        if (wasRunning) {
            val ctx = appCtx
            if (ctx != null) {
                mainHandler.post {
                    Toast.makeText(ctx, AppI18n.s(ctx).pcKbStoppedToast, Toast.LENGTH_SHORT).show()
                }
            }
        }
    }

    fun notifyTransportSwitched(
        newIp: String,
        newToken: String,
        context: Context? = null,
        hostId: String = "",
    ) {
        if (context != null) appCtx = context.applicationContext
        if (hostId.isNotEmpty()) currentHostId = hostId
        if (newIp.isNotEmpty() && newIp != currentIp) {
            currentIp = newIp
            if (newToken.isNotEmpty()) currentToken = newToken
            if (isRunning) {
                Thread {
                    try { activeSock?.close() } catch (_: Exception) {}
                }.start()
            }
        }
    }

    fun sendSetPcClipboard(text: String) {
        if (!isRunning || text.isEmpty()) return
        sendQueue.offer(buildPacket(CMD_SET_PC_CLIPBOARD, 0, text.toByteArray(Charsets.UTF_8)))
    }

    fun sendEditorState(active: Boolean) {
        lastEditorActive = active
        if (!isRunning) return
        sendQueue.offer(buildPacket(CMD_EDITOR_STATE, if (active) 1 else 0, ByteArray(0)))
    }

    private fun stopSessionLocked(sendStopPacket: Boolean, restoreKeyboard: Boolean) {
        stopFlag.set(true)
        isRunning = false
        mouseActive = false
        if (sendStopPacket) {
            val s = activeSock
            if (s != null && !s.isClosed) {
                Thread {
                    try {
                        s.getOutputStream().write(buildPacket(CMD_CLIENT_STOP, 0, ByteArray(0)))
                        s.getOutputStream().flush()
                    } catch (_: Exception) {
                    } finally {
                        try { s.close() } catch (_: Exception) {}
                    }
                }.start()
            }
        } else {
            try { activeSock?.close() } catch (_: Exception) {}
        }
        activeSock = null
        sendQueue.clear()
        if (restoreKeyboard) {
            mainHandler.post {
                PcKeyboardImeService.activeInstance?.restorePreviousKeyboard()
            }
        }
        notifyListeners()
    }

    private fun runBridgeLoop() {
        val hdrBuf = ByteArray(12)
        while (!stopFlag.get()) {
            var sock: Socket? = null
            var hbThread: Thread? = null
            var wrThread: Thread? = null
            try {
                val s = Socket()
                s.connect(InetSocketAddress(currentIp, currentPort), 5000)
                s.tcpNoDelay = true
                s.soTimeout = 7000
                sock = s
                activeSock = s

                val encTok = URLEncoder.encode(currentToken, "UTF-8")
                val req = (
                    "GET /kb_bridge?token=$encTok HTTP/1.1\r\n" +
                        "Host: $currentIp:$currentPort\r\n\r\n"
                    ).toByteArray(Charsets.US_ASCII)
                val out: OutputStream = s.getOutputStream()
                out.write(req)
                out.flush()

                val input = BufferedInputStream(s.getInputStream(), 8192)
                val httpBuf = ByteArray(2048)
                var httpLen = 0
                var hdrDone = false
                while (!hdrDone && httpLen < httpBuf.size) {
                    val b = input.read()
                    if (b < 0) break
                    httpBuf[httpLen++] = b.toByte()
                    if (httpLen >= 4 &&
                        httpBuf[httpLen - 4] == '\r'.code.toByte() &&
                        httpBuf[httpLen - 3] == '\n'.code.toByte() &&
                        httpBuf[httpLen - 2] == '\r'.code.toByte() &&
                        httpBuf[httpLen - 1] == '\n'.code.toByte()
                    ) {
                        hdrDone = true
                    }
                }
                val httpResp = String(httpBuf, 0, httpLen, Charsets.US_ASCII)
                if (!hdrDone || !httpResp.contains("200 OK")) {
                    break
                }

                wrThread = Thread {
                    try {
                        while (!stopFlag.get() && !s.isClosed) {
                            val pkt = sendQueue.poll(300, TimeUnit.MILLISECONDS) ?: continue
                            out.write(pkt)
                            out.flush()
                        }
                    } catch (_: Exception) {}
                }.apply { isDaemon = true; start() }

                hbThread = Thread {
                    try {
                        while (!stopFlag.get() && !s.isClosed) {
                            sendQueue.offer(buildPacket(CMD_HEARTBEAT, 0, ByteArray(0)))
                            Thread.sleep(1500)
                        }
                    } catch (_: Exception) {}
                }.apply { isDaemon = true; start() }

                sendQueue.offer(buildPacket(CMD_EDITOR_STATE, if (lastEditorActive) 1 else 0, ByteArray(0)))

                while (!stopFlag.get()) {
                    if (!Desk2XRProtocol.readExact(input, hdrBuf, 12)) break
                    val bb = ByteBuffer.wrap(hdrBuf).order(ByteOrder.LITTLE_ENDIAN)
                    val magic = bb.getInt()
                    if (magic != KDK1_MAGIC) break
                    val cmd = bb.getShort().toInt() and 0xFFFF
                    val arg1 = bb.getShort().toInt() and 0xFFFF
                    val payloadLen = bb.getInt()
                    if (payloadLen < 0 || payloadLen > 65536) break
                    val payloadBytes = if (payloadLen > 0) {
                        ByteArray(payloadLen).also {
                            if (!Desk2XRProtocol.readExact(input, it, payloadLen)) throw IllegalStateException("eof")
                        }
                    } else {
                        ByteArray(0)
                    }

                    if (cmd == CMD_HOST_STOPPED) {
                        stopFlag.set(true)
                        isRunning = false
                        mouseActive = false
                        mainHandler.post {
                            val ctx = appCtx
                            if (ctx != null) {
                                Toast.makeText(ctx, AppI18n.s(ctx).pcKbStoppedToast, Toast.LENGTH_SHORT).show()
                            }
                            PcKeyboardImeService.activeInstance?.restorePreviousKeyboard()
                        }
                        notifyListeners()
                        return
                    }

                    if (cmd == CMD_BRIDGE_CAPS) {
                        mouseActive = (arg1 and 0x02) != 0
                        notifyListeners()
                        continue
                    }

                    handleIncomingCommand(cmd, arg1, payloadBytes)
                }
            } catch (e: Exception) {
                Log.w(TAG, "Bridge loop error: ${e.message}")
            } finally {
                try { hbThread?.interrupt() } catch (_: Exception) {}
                try { wrThread?.interrupt() } catch (_: Exception) {}
                try { sock?.close() } catch (_: Exception) {}
                if (activeSock == sock) activeSock = null
            }

            if (!stopFlag.get()) {
                try { Thread.sleep(1000) } catch (_: InterruptedException) { break }
            }
        }

        if (isRunning || mouseActive) {
            isRunning = false
            mouseActive = false
            notifyListeners()
        }
    }

    private fun handleIncomingCommand(cmd: Int, arg1: Int, payloadBytes: ByteArray) {
        val text = if (payloadBytes.isNotEmpty()) String(payloadBytes, Charsets.UTF_8) else ""
        when (cmd) {
            CMD_COMMIT_TEXT -> {
                mainHandler.post {
                    val ime = PcKeyboardImeService.activeInstance
                    if (!clipboardOnly && ime != null && ime.commitFromPc(text)) {
                        return@post
                    }
                    copyToXrClipboard(text)
                }
            }
            CMD_COMPOSING_TEXT -> {
                if (!clipboardOnly) {
                    mainHandler.post {
                        PcKeyboardImeService.activeInstance?.setComposingFromPc(text)
                    }
                }
            }
            CMD_KEY_ACTION -> {
                mainHandler.post {
                    val ime = PcKeyboardImeService.activeInstance
                    if (!clipboardOnly && ime != null) {
                        ime.handleKeyActionFromPc(arg1, text)
                    } else if ((arg1 and 0xFF) == ACT_PASTE && text.isNotEmpty()) {
                        copyToXrClipboard(text)
                    }
                }
            }
        }
    }

    private fun copyToXrClipboard(text: String) {
        if (text.isEmpty()) return
        val ctx = appCtx ?: return
        val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return
        cm.setPrimaryClip(ClipData.newPlainText("Desk2XR PC Keyboard", text))
    }

    private fun buildPacket(cmd: Int, arg1: Int, payload: ByteArray): ByteArray {
        val bb = ByteBuffer.allocate(12 + payload.size).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(KDK1_MAGIC)
        bb.putShort(cmd.toShort())
        bb.putShort(arg1.toShort())
        bb.putInt(payload.size)
        if (payload.isNotEmpty()) bb.put(payload)
        return bb.array()
    }
}
