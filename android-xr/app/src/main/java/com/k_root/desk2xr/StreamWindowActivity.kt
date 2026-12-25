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

data class StreamLaunchParams(
    val launchSeq: Long,
    val uriStr: String,
    val ip: String,
    val hostId: String,
    val hostName: String,
    val port: Int,
    val token: String,
    val type: String,
    val id: String,
    val label: String,
    val isPrimary: Boolean,
    val fps: Int,
    val bitrate: Int,
    val codec: String,
    val srcWidth: Int,
    val srcHeight: Int,
    val isUsbWired: Boolean,
    val hostTopologyJson: String?,
    val showPlacementOverlay: Boolean,
    val overlayMonitorsJson: String?,
    val wasRestoredFromKill: Boolean = false,
    val isResizable: Boolean = true,
) {
    companion object {
        fun fromIntent(intent: Intent, wasRestoredFromKill: Boolean): StreamLaunchParams {
            val ip = intent.getStringExtra("ip") ?: ""
            val hostId = intent.getStringExtra("hostId") ?: ""
            val hostKey = hostId.ifEmpty { ip }
            val srcType = intent.getStringExtra("type") ?: "monitor"
            val srcId = intent.getStringExtra("id") ?: "0"
            val uriStr = intent.dataString ?: StreamWindowRegistry.buildUri(hostKey, srcType, srcId).toString()
            return StreamLaunchParams(
                launchSeq = intent.getLongExtra("launchSeq", 0L),
                uriStr = uriStr,
                ip = ip,
                hostId = hostId,
                hostName = intent.getStringExtra("hostName") ?: "",
                port = intent.getIntExtra("port", Desk2XRProtocol.DEFAULT_TCP_PORT),
                token = intent.getStringExtra("token") ?: "",
                type = srcType,
                id = srcId,
                label = intent.getStringExtra("label") ?: "$srcType:$srcId",
                isPrimary = intent.getBooleanExtra("is_primary", false),
                fps = intent.getIntExtra("fps", 72),
                bitrate = intent.getIntExtra("bitrate", 50_000_000),
                codec = intent.getStringExtra("codec") ?: "h264",
                srcWidth = intent.getIntExtra("srcWidth", 1920),
                srcHeight = intent.getIntExtra("srcHeight", 1080),
                isUsbWired = intent.getBooleanExtra("isUsbWired", ip == "127.0.0.1") || ip == "127.0.0.1",
                hostTopologyJson = intent.getStringExtra("hostTopologyJson") ?: intent.getStringExtra("overlayMonitorsJson"),
                showPlacementOverlay = intent.getBooleanExtra("showPlacementOverlay", false),
                overlayMonitorsJson = intent.getStringExtra("overlayMonitorsJson"),
                wasRestoredFromKill = wasRestoredFromKill,
                isResizable = intent.getBooleanExtra("isResizable", true),
            )
        }

        fun fromFullSpaceSpec(
            spec: FullSpaceStreamSpec,
            launchSeq: Long,
            resolvedTopology: List<MonitorItem>,
        ): StreamLaunchParams {
            val topoJson = if (resolvedTopology.isNotEmpty()) {
                FullSpaceSessionController.encodeMonitorsTopologyJson(resolvedTopology)
            } else {
                spec.overlayMonitorsJson
            }
            return StreamLaunchParams(
                launchSeq = launchSeq,
                uriStr = spec.uriStr,
                ip = spec.ip,
                hostId = spec.hostId,
                hostName = spec.hostName,
                port = spec.port,
                token = spec.token,
                type = spec.type,
                id = spec.id,
                label = spec.label,
                isPrimary = spec.isPrimary,
                fps = spec.fps,
                bitrate = spec.bitrate,
                codec = spec.codec,
                srcWidth = spec.srcWidth,
                srcHeight = spec.srcHeight,
                isUsbWired = spec.isUsbWired,
                hostTopologyJson = topoJson,
                showPlacementOverlay = spec.showPlacementOverlay,
                overlayMonitorsJson = spec.overlayMonitorsJson,
                wasRestoredFromKill = false,
                isResizable = spec.isResizable,
            )
        }
    }
}

open class StreamWindowActivity : AppCompatActivity() {
    internal var session: StreamPanelSession? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            try {
                splashScreen.setOnExitAnimationListener { it.remove() }
            } catch (_: Throwable) {}
        }
        @Suppress("DEPRECATION")
        overridePendingTransition(0, 0)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        val params = StreamLaunchParams.fromIntent(intent, wasRestoredFromKill = (savedInstanceState != null))
        val s = StreamPanelSession(
            hostActivity = this,
            isFullSpacePanel = false,
            params = params,
            ownerHomeActivity = this,
        )
        session = s
        if (!s.start()) {
            return
        }
        setContentView(s.rootView)
    }

    override fun onStart() {
        super.onStart()
        session?.onHostStart()
    }

    override fun onResume() {
        super.onResume()
        session?.onHostResume()
    }

    override fun onPause() {
        super.onPause()
        session?.onHostPause()
    }

    override fun onStop() {
        super.onStop()
        session?.onHostStop()
    }

    override fun finish() {
        super.finish()
        @Suppress("DEPRECATION")
        overridePendingTransition(0, 0)
    }

    override fun finishAndRemoveTask() {
        super.finishAndRemoveTask()
        @Suppress("DEPRECATION")
        overridePendingTransition(0, 0)
    }

    override fun onDestroy() {
        super.onDestroy()
        session?.dispose()
        session = null
    }

    @Deprecated("Deprecated in Java")
    @Suppress("DEPRECATION")
    override fun onBackPressed() {
        session?.suppressRemoteCloseOnFinish = true
        finishAndRemoveTask()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        session?.onHostWindowFocusChanged(hasFocus)
    }

    override fun onTopResumedActivityChanged(isTopResumedActivity: Boolean) {
        super.onTopResumedActivityChanged(isTopResumedActivity)
        if (isTopResumedActivity) {
            session?.onHostTopResumed()
        }
    }

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        if (ev.actionMasked == MotionEvent.ACTION_DOWN) {
            session?.onExplicitUserPointerDown()
        }
        return super.dispatchTouchEvent(ev)
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (session?.dispatchKeyEvent(event) == true) return true
        return super.dispatchKeyEvent(event)
    }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        if (session?.dispatchGenericMotionEvent(event) == true) return true
        return super.dispatchGenericMotionEvent(event)
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == StreamPanelSession.REQ_RECORD_AUDIO_VOICE_DECK &&
            grantResults.isNotEmpty() &&
            grantResults[0] == PackageManager.PERMISSION_GRANTED
        ) {
            session?.onRecordAudioPermissionGranted()
        }
    }
}

