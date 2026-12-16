package com.k_root.desk2xr

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ImageFormat
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.SurfaceTexture
import android.graphics.drawable.GradientDrawable
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.media.ImageReader
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.util.Range
import android.util.Size
import android.util.TypedValue
import android.view.Gravity
import android.view.Surface
import android.view.TextureView
import android.view.View
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import androidx.appcompat.app.AlertDialog
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import com.google.zxing.BarcodeFormat
import com.google.zxing.BinaryBitmap
import com.google.zxing.DecodeHintType
import com.google.zxing.PlanarYUVLuminanceSource
import com.google.zxing.common.GlobalHistogramBinarizer
import com.google.zxing.common.HybridBinarizer
import com.google.zxing.qrcode.QRCodeReader
import java.util.EnumMap
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.abs

class QrScannerDialog(
    private val context: Context,
    private val onManualIpRequested: (() -> Unit)? = null,
    private val onQrDecoded: (QrPairPayload) -> Unit
) {
    private var dialog: AlertDialog? = null
    private var cameraDevice: CameraDevice? = null
    private var captureSession: CameraCaptureSession? = null
    private var imageReader: ImageReader? = null
    private var bgThread: HandlerThread? = null
    private var bgHandler: Handler? = null
    private var previewSurface: Surface? = null
    private val mainHandler = Handler(Looper.getMainLooper())
    private val closed = AtomicBoolean(false)
    private val decoding = AtomicBoolean(false)
    private val matched = AtomicBoolean(false)
    private var yBuf = ByteArray(0)
    private var roiBuf = ByteArray(0)
    private var stretchedBuf = ByteArray(0)
    private val hist = IntArray(256)
    private var previewSize = Size(1280, 720)
    private var chosenFpsRange: Range<Int>? = null
    private lateinit var hintText: TextView

    private val qrReader = QRCodeReader()
    private val decodeHints = EnumMap<DecodeHintType, Any>(DecodeHintType::class.java).apply {
        put(DecodeHintType.POSSIBLE_FORMATS, listOf(BarcodeFormat.QR_CODE))
        put(DecodeHintType.TRY_HARDER, true)
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), context.resources.displayMetrics
    ).toInt()

    fun show() {
        val root = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor("#161920"))
            setPadding(dp(18), dp(12), dp(18), dp(14))
        }

        hintText = TextView(context).apply {
            text = AppI18n.s(context).qrAlignHint
            textSize = 13f
            setTextColor(Color.parseColor("#CBD5E1"))
            setPadding(0, 0, 0, dp(10))
        }
        root.addView(hintText)

        val previewFrame = FrameLayout(context).apply {
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#0B0D11"))
                cornerRadius = dp(12).toFloat()
                setStroke(dp(1), Color.parseColor("#2A2F3A"))
            }
            clipToOutline = true
            setPadding(dp(1), dp(1), dp(1), dp(1))
            layoutParams = LinearLayout.LayoutParams(dp(460), dp(300)).apply {
                gravity = Gravity.CENTER_HORIZONTAL
            }
        }

        val textureView = TextureView(context).apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
        }
        val reticleView = object : View(context) {
            private val haloPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor("#99000000")
                style = Paint.Style.STROKE
                strokeWidth = dp(4).toFloat()
            }
            private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
                style = Paint.Style.STROKE
                strokeWidth = dp(2).toFloat()
            }
            private val rectF = RectF()
            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                val rw = width * 0.50f
                val rh = height * 0.50f
                val l = (width - rw) * 0.5f
                val t = (height - rh) * 0.5f
                val rad = dp(10).toFloat()
                rectF.set(l, t, l + rw, t + rh)
                canvas.drawRoundRect(rectF, rad, rad, haloPaint)
                canvas.drawRoundRect(rectF, rad, rad, borderPaint)
            }
        }.apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
        }
        previewFrame.addView(textureView)
        previewFrame.addView(reticleView)
        root.addView(previewFrame)

        val s = AppI18n.s(context)
        val builder = MaterialAlertDialogBuilder(context)
            .setTitle(s.qrDialogTitle)
            .setView(root)
            .setNegativeButton(s.cancelBtn) { _, _ -> dismiss() }
        if (onManualIpRequested != null) {
            builder.setNeutralButton(s.manualIpBtn) { _, _ ->
                dismiss()
                onManualIpRequested.invoke()
            }
        }
        val dlg = builder.create()
        dialog = dlg
        dlg.setOnDismissListener { closeCamera() }

        textureView.surfaceTextureListener = object : TextureView.SurfaceTextureListener {
            override fun onSurfaceTextureAvailable(st: SurfaceTexture, width: Int, height: Int) {
                startCamera(textureView, st, width, height)
            }
            override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, width: Int, height: Int) {
                configureTransform(textureView, width, height)
            }
            override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean = true
            override fun onSurfaceTextureUpdated(st: SurfaceTexture) {}
        }

        dlg.show()
    }

    fun dismiss() {
        closeCamera()
        try { dialog?.dismiss() } catch (_: Exception) {}
        dialog = null
    }

    private fun chooseSize(choices: Array<Size>, targetW: Int, targetH: Int): Size {
        val candidates = choices.filter { it.width in 640..1920 && it.height in 480..1200 }
        val pool = if (candidates.isNotEmpty()) candidates else choices.toList()
        return pool.minByOrNull { abs(it.width - targetW) + abs(it.height - targetH) }
            ?: Size(1280, 720)
    }

    private fun configureTransform(tv: TextureView, viewW: Int, viewH: Int) {
        if (viewW <= 0 || viewH <= 0 || previewSize.width <= 0 || previewSize.height <= 0) return
        val sx = previewSize.width.toFloat() / viewW.toFloat()
        val sy = previewSize.height.toFloat() / viewH.toFloat()
        val scale = minOf(sx, sy)
        val matrix = Matrix()
        matrix.setScale(
            (previewSize.width / scale) / viewW.toFloat(),
            (previewSize.height / scale) / viewH.toFloat(),
            viewW * 0.5f,
            viewH * 0.5f
        )
        tv.setTransform(matrix)
    }

    @SuppressLint("MissingPermission")
    private fun startCamera(tv: TextureView, st: SurfaceTexture, viewW: Int, viewH: Int) {
        if (closed.get()) return
        val cm = context.getSystemService(Context.CAMERA_SERVICE) as? CameraManager
        if (cm == null) {
            mainHandler.post { hintText.text = AppI18n.s(context).camServiceUnavailable }
            return
        }

        val camId = try {
            val ids = cm.cameraIdList
            ids.firstOrNull { id ->
                cm.getCameraCharacteristics(id).get(CameraCharacteristics.LENS_FACING) == CameraCharacteristics.LENS_FACING_BACK
            } ?: ids.firstOrNull()
        } catch (_: Exception) {
            null
        }
        if (camId == null) {
            mainHandler.post { hintText.text = AppI18n.s(context).noCameraAvailable }
            return
        }

        val chars = cm.getCameraCharacteristics(camId)
        val fpsRanges = chars.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES)
        chosenFpsRange = fpsRanges?.maxWithOrNull(compareBy<Range<Int>> { it.lower }.thenBy { it.upper })

        val map = chars.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)
        val yuvSizes = map?.getOutputSizes(ImageFormat.YUV_420_888) ?: arrayOf(Size(1920, 1080))
        val previewSizes = map?.getOutputSizes(SurfaceTexture::class.java) ?: arrayOf(Size(1280, 720))
        val analysisSize = chooseSize(yuvSizes, 1920, 1080)
        previewSize = chooseSize(previewSizes, 1280, 720)

        st.setDefaultBufferSize(previewSize.width, previewSize.height)
        configureTransform(tv, viewW, viewH)

        bgThread = HandlerThread("Desk2XRQrCam").apply { start() }
        bgHandler = Handler(bgThread!!.looper)

        val reader = ImageReader.newInstance(analysisSize.width, analysisSize.height, ImageFormat.YUV_420_888, 2)
        imageReader = reader
        reader.setOnImageAvailableListener({ ir ->
            val img = try { ir.acquireLatestImage() } catch (_: Exception) { null } ?: return@setOnImageAvailableListener
            try {
                if (closed.get() || matched.get() || !decoding.compareAndSet(false, true)) {
                    return@setOnImageAvailableListener
                }
                val plane = img.planes[0]
                val rowStride = plane.rowStride
                val w = img.width
                val h = img.height
                val needed = rowStride * h
                if (yBuf.size < needed) {
                    yBuf = ByteArray(needed)
                }
                val buf = plane.buffer
                val copyLen = minOf(buf.remaining(), needed)
                buf.get(yBuf, 0, copyLen)
                tryDecodeFrame(yBuf, rowStride, w, h)
                decoding.set(false)
            } catch (_: Exception) {
                decoding.set(false)
            } finally {
                img.close()
            }
        }, bgHandler)

        val surface = Surface(st)
        previewSurface = surface

        try {
            cm.openCamera(camId, object : CameraDevice.StateCallback() {
                override fun onOpened(camera: CameraDevice) {
                    if (closed.get()) {
                        camera.close()
                        return
                    }
                    cameraDevice = camera
                    val targets = listOf(surface, reader.surface)
                    try {
                        @Suppress("DEPRECATION")
                        camera.createCaptureSession(targets, object : CameraCaptureSession.StateCallback() {
                            override fun onConfigured(session: CameraCaptureSession) {
                                if (closed.get()) {
                                    session.close()
                                    return
                                }
                                captureSession = session
                                try {
                                    val req = camera.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW).apply {
                                        addTarget(surface)
                                        addTarget(reader.surface)
                                        set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_PICTURE)
                                        set(CaptureRequest.CONTROL_AE_MODE, CaptureRequest.CONTROL_AE_MODE_ON)
                                        chosenFpsRange?.let { set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, it) }
                                    }.build()
                                    session.setRepeatingRequest(req, null, bgHandler)
                                } catch (e: Exception) {
                                    mainHandler.post { hintText.text = AppI18n.fmt(AppI18n.s(context).camPreviewErrorFmt, e.message ?: "") }
                                }
                            }

                            override fun onConfigureFailed(session: CameraCaptureSession) {
                                mainHandler.post { hintText.text = AppI18n.s(context).camSessionFailed }
                            }
                        }, bgHandler)
                    } catch (e: Exception) {
                        mainHandler.post { hintText.text = AppI18n.fmt(AppI18n.s(context).camStartErrorFmt, e.message ?: "") }
                    }
                }

                override fun onDisconnected(camera: CameraDevice) {
                    camera.close()
                }

                override fun onError(camera: CameraDevice, error: Int) {
                    camera.close()
                    mainHandler.post { hintText.text = AppI18n.fmt(AppI18n.s(context).camErrorFmt, error) }
                }
            }, bgHandler)
        } catch (e: Exception) {
            mainHandler.post { hintText.text = AppI18n.fmt(AppI18n.s(context).camLaunchErrorFmt, e.message ?: "") }
        }
    }

    private fun tryDecodeSource(src: PlanarYUVLuminanceSource, tryGlobal: Boolean): Boolean {
        val bitmaps = if (tryGlobal) {
            arrayOf(BinaryBitmap(HybridBinarizer(src)), BinaryBitmap(GlobalHistogramBinarizer(src)))
        } else {
            arrayOf(BinaryBitmap(HybridBinarizer(src)))
        }
        for (bmp in bitmaps) {
            try {
                qrReader.reset()
                val res = qrReader.decode(bmp, decodeHints)
                val parsed = Desk2XRProtocol.parsePairingQr(res.text)
                if (parsed != null) {
                    if (matched.compareAndSet(false, true)) {
                        mainHandler.post {
                            dismiss()
                            onQrDecoded(parsed)
                        }
                    }
                    return true
                } else {
                    mainHandler.post {
                        hintText.text = AppI18n.s(context).qrWrongCodeHint
                    }
                }
            } catch (_: Exception) {
            }
        }
        return false
    }

    private fun tryDecodeFrame(data: ByteArray, rowStride: Int, width: Int, height: Int) {
        val cw = (width / 2).coerceAtLeast(160)
        val ch = (height / 2).coerceAtLeast(160)
        val cx = (width - cw) / 2
        val cy = (height - ch) / 2
        val roiCount = cw * ch
        if (roiBuf.size < roiCount) roiBuf = ByteArray(roiCount)
        if (stretchedBuf.size < roiCount) stretchedBuf = ByteArray(roiCount)

        hist.fill(0)
        for (y in 0 until ch) {
            val srcOff = (cy + y) * rowStride + cx
            val dstOff = y * cw
            for (x in 0 until cw) {
                val v = data[srcOff + x].toInt() and 0xFF
                roiBuf[dstOff + x] = v.toByte()
                hist[v]++
            }
        }

        val lowTarget = (roiCount * 0.05f).toInt()
        val highTarget = (roiCount * 0.95f).toInt()
        var acc = 0
        var p05 = 0
        var p95 = 255
        var gotLow = false
        for (i in 0..255) {
            acc += hist[i]
            if (!gotLow && acc >= lowTarget) {
                p05 = i
                gotLow = true
            }
            if (acc >= highTarget) {
                p95 = i
                break
            }
        }

        val span = p95 - p05
        if (span >= 12 && (p05 > 12 || p95 < 245)) {
            for (k in 0 until roiCount) {
                val v = roiBuf[k].toInt() and 0xFF
                val scaled = ((v - p05) * 255) / span
                stretchedBuf[k] = scaled.coerceIn(0, 255).toByte()
            }
            val stretchedSrc = PlanarYUVLuminanceSource(stretchedBuf, cw, ch, 0, 0, cw, ch, false)
            if (tryDecodeSource(stretchedSrc, tryGlobal = true)) return
        }

        val roiSrc = PlanarYUVLuminanceSource(data, rowStride, height, cx, cy, cw, ch, false)
        if (tryDecodeSource(roiSrc, tryGlobal = false)) return

        val fullSrc = PlanarYUVLuminanceSource(data, rowStride, height, 0, 0, width, height, false)
        tryDecodeSource(fullSrc, tryGlobal = false)
    }

    private fun closeCamera() {
        if (!closed.compareAndSet(false, true)) return
        try { captureSession?.close() } catch (_: Exception) {}
        captureSession = null
        try { cameraDevice?.close() } catch (_: Exception) {}
        cameraDevice = null
        try { imageReader?.close() } catch (_: Exception) {}
        imageReader = null
        try { previewSurface?.release() } catch (_: Exception) {}
        previewSurface = null
        try { bgThread?.quitSafely() } catch (_: Exception) {}
        bgThread = null
        bgHandler = null
    }
}
