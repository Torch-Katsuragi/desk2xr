package com.k_root.kokage_desk

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Color
import android.graphics.ImageFormat
import android.graphics.Matrix
import android.graphics.SurfaceTexture
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.media.ImageReader
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.util.Size
import android.util.TypedValue
import android.view.Gravity
import android.view.Surface
import android.view.TextureView
import android.widget.LinearLayout
import android.widget.TextView
import androidx.appcompat.app.AlertDialog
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
    private var previewSize = Size(1280, 720)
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
            setBackgroundColor(Color.parseColor("#0F172A"))
            setPadding(dp(16), dp(12), dp(16), dp(12))
        }

        hintText = TextView(context).apply {
            text = "PC画面の「Kokage Desk Host」に表示されている QR コードを中央に向けてください"
            textSize = 13f
            setTextColor(Color.parseColor("#E2E8F0"))
            setPadding(0, 0, 0, dp(10))
        }
        root.addView(hintText)

        val textureView = TextureView(context).apply {
            layoutParams = LinearLayout.LayoutParams(dp(460), dp(300)).apply {
                gravity = Gravity.CENTER_HORIZONTAL
            }
        }
        root.addView(textureView)

        val dlg = AlertDialog.Builder(context)
            .setTitle("QRコードでPCとペアリング")
            .setView(root)
            .setNegativeButton("キャンセル") { _, _ -> dismiss() }
            .create()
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
            mainHandler.post { hintText.text = "カメラサービスを取得できませんでした" }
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
            mainHandler.post { hintText.text = "利用可能なカメラが見つかりませんでした" }
            return
        }

        val map = cm.getCameraCharacteristics(camId).get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)
        val yuvSizes = map?.getOutputSizes(ImageFormat.YUV_420_888) ?: arrayOf(Size(1280, 720))
        val previewSizes = map?.getOutputSizes(SurfaceTexture::class.java) ?: arrayOf(Size(1280, 720))
        val analysisSize = chooseSize(yuvSizes, 1280, 720)
        previewSize = chooseSize(previewSizes, 1280, 720)

        st.setDefaultBufferSize(previewSize.width, previewSize.height)
        configureTransform(tv, viewW, viewH)

        bgThread = HandlerThread("KokageQrCam").apply { start() }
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
                                    }.build()
                                    session.setRepeatingRequest(req, null, bgHandler)
                                } catch (e: Exception) {
                                    mainHandler.post { hintText.text = "カメラプレビュー開始エラー: ${e.message}" }
                                }
                            }

                            override fun onConfigureFailed(session: CameraCaptureSession) {
                                mainHandler.post { hintText.text = "カメラセッションの構成に失敗しました" }
                            }
                        }, bgHandler)
                    } catch (e: Exception) {
                        mainHandler.post { hintText.text = "カメラ開始エラー: ${e.message}" }
                    }
                }

                override fun onDisconnected(camera: CameraDevice) {
                    camera.close()
                }

                override fun onError(camera: CameraDevice, error: Int) {
                    camera.close()
                    mainHandler.post { hintText.text = "カメラエラー ($error)" }
                }
            }, bgHandler)
        } catch (e: Exception) {
            mainHandler.post { hintText.text = "カメラ起動エラー: ${e.message}" }
        }
    }

    private fun tryDecodeFrame(data: ByteArray, rowStride: Int, width: Int, height: Int) {
        val src = PlanarYUVLuminanceSource(data, rowStride, height, 0, 0, width, height, false)
        val candidates = arrayOf(
            BinaryBitmap(HybridBinarizer(src)),
            BinaryBitmap(GlobalHistogramBinarizer(src)),
            BinaryBitmap(HybridBinarizer(src.invert()))
        )
        for (bmp in candidates) {
            try {
                qrReader.reset()
                val res = qrReader.decode(bmp, decodeHints)
                val parsed = KokageProtocol.parsePairingQr(res.text)
                if (parsed != null) {
                    if (matched.compareAndSet(false, true)) {
                        mainHandler.post {
                            dismiss()
                            onQrDecoded(parsed)
                        }
                    }
                    return
                } else {
                    mainHandler.post {
                        hintText.text = "Kokage Desk 以外のQRコードを検出しました。PCアプリのQRに向けてください"
                    }
                }
            } catch (_: Exception) {
            }
        }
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
