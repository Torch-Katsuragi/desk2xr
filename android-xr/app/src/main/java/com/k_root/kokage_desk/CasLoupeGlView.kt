package com.k_root.kokage_desk

import android.content.Context
import android.graphics.SurfaceTexture
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.opengl.GLSurfaceView
import android.opengl.Matrix
import android.os.Handler
import android.os.Looper
import android.view.Surface
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer
import java.util.concurrent.atomic.AtomicBoolean
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

class CasLoupeGlView(context: Context) : GLSurfaceView(context),
    GLSurfaceView.Renderer,
    SurfaceTexture.OnFrameAvailableListener {

    var onOutputSurfaceReady: ((Surface) -> Unit)? = null
    var onOutputSurfaceDestroyed: ((Surface) -> Unit)? = null

    @Volatile
    var casEnabled: Boolean = false
        set(value) {
            field = value
            requestRender()
        }

    @Volatile
    var casStrength: Float = 0.55f
        set(value) {
            field = value.coerceIn(0f, 1f)
            requestRender()
        }

    @Volatile
    var loupeVisible: Boolean = false
        set(value) {
            field = value
            requestRender()
        }

    @Volatile
    var focusNormX: Float = 0.5f

    @Volatile
    var focusNormY: Float = 0.5f

    @Volatile
    var videoWidth: Int = 1920
        set(value) {
            field = value.coerceAtLeast(1)
            requestRender()
        }

    @Volatile
    var videoHeight: Int = 1080
        set(value) {
            field = value.coerceAtLeast(1)
            requestRender()
        }

    private val mainHandler = Handler(Looper.getMainLooper())
    private val frameLock = Any()
    private val framePending = AtomicBoolean(false)

    private var oesTexId = 0
    private var surfaceTexture: SurfaceTexture? = null
    private var outputSurface: Surface? = null

    private var program = 0
    private var aPosLoc = -1
    private var aScreenUvLoc = -1
    private var uTexMatrixLoc = -1
    private var uTexLoc = -1
    private var uTexSizeLoc = -1
    private var uCasEnabledLoc = -1
    private var uCasStrengthLoc = -1
    private var uLoupeVisibleLoc = -1
    private var uFocusUvLoc = -1
    private var uViewAspectLoc = -1

    private var viewWidth = 1
    private var viewHeight = 1
    private val texMatrix = FloatArray(16).apply { Matrix.setIdentityM(this, 0) }

    // Full-screen quad: x, y, screenU (0=left..1=right), screenV (0=top..1=bottom)
    private val quadBuffer: FloatBuffer = ByteBuffer.allocateDirect(4 * 4 * 4)
        .order(ByteOrder.nativeOrder())
        .asFloatBuffer()
        .apply {
            put(
                floatArrayOf(
                    -1f, -1f, 0f, 1f,
                    1f, -1f, 1f, 1f,
                    -1f, 1f, 0f, 0f,
                    1f, 1f, 1f, 0f
                )
            )
            position(0)
        }

    init {
        setEGLContextClientVersion(2)
        setZOrderMediaOverlay(true)
        setRenderer(this)
        renderMode = RENDERMODE_WHEN_DIRTY
        preserveEGLContextOnPause = true
    }

    fun setVideoDimensions(w: Int, h: Int) {
        val nw = w.coerceAtLeast(1)
        val nh = h.coerceAtLeast(1)
        if (videoWidth == nw && videoHeight == nh) return
        videoWidth = nw
        videoHeight = nh
        synchronized(frameLock) {
            surfaceTexture?.setDefaultBufferSize(nw, nh)
        }
        requestRender()
    }

    fun getCurrentSurface(): Surface? = synchronized(frameLock) { outputSurface }

    fun updateFocus(nx: Float, ny: Float, showLoupe: Boolean) {
        focusNormX = nx.coerceIn(0f, 1f)
        focusNormY = ny.coerceIn(0f, 1f)
        loupeVisible = showLoupe
        requestRender()
    }

    override fun onFrameAvailable(st: SurfaceTexture?) {
        framePending.set(true)
        requestRender()
    }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        val textures = IntArray(1)
        GLES20.glGenTextures(1, textures, 0)
        oesTexId = textures[0]
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, oesTexId)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)

        program = buildProgram(VERTEX_SHADER, FRAGMENT_SHADER)
        aPosLoc = GLES20.glGetAttribLocation(program, "aPos")
        aScreenUvLoc = GLES20.glGetAttribLocation(program, "aScreenUv")
        uTexMatrixLoc = GLES20.glGetUniformLocation(program, "uTexMatrix")
        uTexLoc = GLES20.glGetUniformLocation(program, "uTex")
        uTexSizeLoc = GLES20.glGetUniformLocation(program, "uTexSize")
        uCasEnabledLoc = GLES20.glGetUniformLocation(program, "uCasEnabled")
        uCasStrengthLoc = GLES20.glGetUniformLocation(program, "uCasStrength")
        uLoupeVisibleLoc = GLES20.glGetUniformLocation(program, "uLoupeVisible")
        uFocusUvLoc = GLES20.glGetUniformLocation(program, "uFocusUv")
        uViewAspectLoc = GLES20.glGetUniformLocation(program, "uViewAspect")

        val oldSurf: Surface?
        val oldSt: SurfaceTexture?
        val newSt = SurfaceTexture(oesTexId).apply {
            setDefaultBufferSize(videoWidth, videoHeight)
            setOnFrameAvailableListener(this@CasLoupeGlView)
        }
        val newSurf = Surface(newSt)
        synchronized(frameLock) {
            oldSurf = outputSurface
            oldSt = surfaceTexture
            surfaceTexture = newSt
            outputSurface = newSurf
        }
        mainHandler.post {
            if (oldSurf != null) {
                onOutputSurfaceDestroyed?.invoke(oldSurf)
                try { oldSurf.release() } catch (_: Exception) {}
            }
            try { oldSt?.release() } catch (_: Exception) {}
            onOutputSurfaceReady?.invoke(newSurf)
        }
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        viewWidth = width.coerceAtLeast(1)
        viewHeight = height.coerceAtLeast(1)
        GLES20.glViewport(0, 0, viewWidth, viewHeight)
    }

    override fun onDrawFrame(gl: GL10?) {
        val st = synchronized(frameLock) { surfaceTexture }
        if (st != null && framePending.compareAndSet(true, false)) {
            try {
                st.updateTexImage()
                st.getTransformMatrix(texMatrix)
            } catch (_: Exception) {}
        }

        GLES20.glClearColor(0f, 0f, 0f, 1f)
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT)
        if (program == 0 || oesTexId == 0) return

        GLES20.glUseProgram(program)
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, oesTexId)
        GLES20.glUniform1i(uTexLoc, 0)
        GLES20.glUniformMatrix4fv(uTexMatrixLoc, 1, false, texMatrix, 0)
        GLES20.glUniform2f(uTexSizeLoc, videoWidth.toFloat(), videoHeight.toFloat())
        GLES20.glUniform1f(uCasEnabledLoc, if (casEnabled) 1f else 0f)
        GLES20.glUniform1f(uCasStrengthLoc, casStrength)
        GLES20.glUniform1f(uLoupeVisibleLoc, if (loupeVisible) 1f else 0f)
        GLES20.glUniform2f(uFocusUvLoc, focusNormX, focusNormY)
        GLES20.glUniform1f(uViewAspectLoc, viewWidth.toFloat() / viewHeight.toFloat())

        quadBuffer.position(0)
        GLES20.glEnableVertexAttribArray(aPosLoc)
        GLES20.glVertexAttribPointer(aPosLoc, 2, GLES20.GL_FLOAT, false, 16, quadBuffer)

        quadBuffer.position(2)
        GLES20.glEnableVertexAttribArray(aScreenUvLoc)
        GLES20.glVertexAttribPointer(aScreenUvLoc, 2, GLES20.GL_FLOAT, false, 16, quadBuffer)

        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)

        GLES20.glDisableVertexAttribArray(aPosLoc)
        GLES20.glDisableVertexAttribArray(aScreenUvLoc)
    }

    override fun onDetachedFromWindow() {
        val oldSurf: Surface?
        val oldSt: SurfaceTexture?
        synchronized(frameLock) {
            oldSurf = outputSurface
            oldSt = surfaceTexture
            outputSurface = null
            surfaceTexture = null
        }
        if (oldSurf != null) {
            onOutputSurfaceDestroyed?.invoke(oldSurf)
            try { oldSurf.release() } catch (_: Exception) {}
        }
        try { oldSt?.release() } catch (_: Exception) {}
        super.onDetachedFromWindow()
    }

    private fun buildProgram(vsSrc: String, fsSrc: String): Int {
        val vs = compileShader(GLES20.GL_VERTEX_SHADER, vsSrc)
        val fs = compileShader(GLES20.GL_FRAGMENT_SHADER, fsSrc)
        val prog = GLES20.glCreateProgram()
        GLES20.glAttachShader(prog, vs)
        GLES20.glAttachShader(prog, fs)
        GLES20.glLinkProgram(prog)
        GLES20.glDeleteShader(vs)
        GLES20.glDeleteShader(fs)
        return prog
    }

    private fun compileShader(type: Int, src: String): Int {
        val sh = GLES20.glCreateShader(type)
        GLES20.glShaderSource(sh, src)
        GLES20.glCompileShader(sh)
        return sh
    }

    companion object {
        private const val VERTEX_SHADER = """
            attribute vec2 aPos;
            attribute vec2 aScreenUv;
            varying vec2 vScreenUv;
            void main() {
                gl_Position = vec4(aPos, 0.0, 1.0);
                vScreenUv = aScreenUv;
            }
        """

        private const val FRAGMENT_SHADER = """
            #extension GL_OES_EGL_image_external : require
            precision mediump float;
            varying vec2 vScreenUv;
            uniform samplerExternalOES uTex;
            uniform mat4 uTexMatrix;
            uniform vec2 uTexSize;
            uniform float uCasEnabled;
            uniform float uCasStrength;
            uniform float uLoupeVisible;
            uniform vec2 uFocusUv;
            uniform float uViewAspect;

            vec3 sampleRaw(vec2 screenUv) {
                vec2 glUv = vec2(clamp(screenUv.x, 0.0, 1.0), 1.0 - clamp(screenUv.y, 0.0, 1.0));
                vec2 texUv = (uTexMatrix * vec4(glUv, 0.0, 1.0)).xy;
                return texture2D(uTex, texUv).rgb;
            }

            vec3 sampleCas(vec2 screenUv) {
                vec3 c = sampleRaw(screenUv);
                if (uCasEnabled < 0.5) {
                    return c;
                }
                vec2 stepUv = 1.0 / max(uTexSize, vec2(1.0));
                vec3 n = sampleRaw(screenUv + vec2(0.0, -stepUv.y));
                vec3 s = sampleRaw(screenUv + vec2(0.0,  stepUv.y));
                vec3 e = sampleRaw(screenUv + vec2( stepUv.x, 0.0));
                vec3 w = sampleRaw(screenUv + vec2(-stepUv.x, 0.0));

                float mnG = min(c.g, min(min(n.g, s.g), min(e.g, w.g)));
                float mxG = max(c.g, max(max(n.g, s.g), max(e.g, w.g)));
                float dMin = mnG;
                float dMax = 1.0 - mxG;
                float amp = clamp(min(dMin, dMax) / max(mxG, 0.0001), 0.0, 1.0);
                float weight = -sqrt(amp) / mix(8.0, 4.8, uCasStrength);
                vec3 res = (c + (n + s + e + w) * weight) / (1.0 + 4.0 * weight);
                vec3 lo = min(c, min(min(n, s), min(e, w)));
                vec3 hi = max(c, max(max(n, s), max(e, w)));
                return clamp(res, lo, hi);
            }

            void main() {
                vec3 color = sampleCas(vScreenUv);
                if (uLoupeVisible > 0.5) {
                    float yOff = (uFocusUv.y < 0.32) ? 0.17 : -0.17;
                    vec2 center = vec2(clamp(uFocusUv.x, 0.16, 0.84), clamp(uFocusUv.y + yOff, 0.16, 0.84));
                    vec2 diff = (vScreenUv - center) * vec2(uViewAspect, 1.0);
                    float dist = length(diff);
                    float radius = 0.145;
                    if (dist < radius) {
                        if (dist > radius - 0.004) {
                            color = vec3(0.22, 0.74, 0.97);
                        } else {
                            vec2 zoomUv = uFocusUv + (vScreenUv - center) / 2.6;
                            color = sampleCas(zoomUv);
                            float ax = abs(diff.x);
                            float ay = abs(diff.y);
                            if ((ax < 0.0018 && ay < 0.022) || (ay < 0.0018 && ax < 0.022)) {
                                color = mix(color, vec3(0.22, 0.74, 0.97), 0.85);
                            }
                        }
                    }
                }
                gl_FragColor = vec4(color, 1.0);
            }
        """
    }
}
