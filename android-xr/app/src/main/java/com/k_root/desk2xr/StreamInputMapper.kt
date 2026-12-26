package com.k_root.desk2xr

import android.view.KeyEvent
import kotlin.math.hypot

internal data class HoverSample(val timeMs: Long, val nx: Float, val ny: Float)

// Per-window gaze/hand hover stabilizer; instantiate once per StreamWindowActivity instance (never singleton).
internal class PinchHoverStabilizer {
    private val hoverHistory = ArrayDeque<HoverSample>(16)

    var anchorNx: Float = 0f
        private set
    var anchorNy: Float = 0f
        private set

    private var pinchDownTimeMs: Long = 0L
    private var pinchStartRawX: Float = 0f
    private var pinchStartRawY: Float = 0f
    private var pinchDeadzoneBroken: Boolean = false

    fun recordHoverSample(timeMs: Long, nx: Float, ny: Float) {
        if (hoverHistory.size >= 16) hoverHistory.removeFirst()
        hoverHistory.addLast(HoverSample(timeMs, nx, ny))
    }

    fun latestHoverCoordOrCenter(): Pair<Float, Float> {
        val last = hoverHistory.lastOrNull() ?: return 0.5f to 0.5f
        return last.nx to last.ny
    }

    fun stabilizedCoordForExternalGesture(nowEventTimeMs: Long): Pair<Float, Float>? {
        val last = hoverHistory.lastOrNull() ?: return null
        if (nowEventTimeMs - last.timeMs > 380L) return null
        return findStablePrePinchCoord(nowEventTimeMs, last.nx, last.ny)
    }

    private fun findStablePrePinchCoord(downTimeMs: Long, rawNx: Float, rawNy: Float): Pair<Float, Float> {
        var best: HoverSample? = null
        for (s in hoverHistory) {
            val age = downTimeMs - s.timeMs
            if (age in 55..140) {
                val dist = hypot(s.nx - rawNx, s.ny - rawNy)
                if (dist <= 0.035f) {
                    best = s
                }
            }
        }
        return if (best != null) best.nx to best.ny else rawNx to rawNy
    }

    fun onPointerDown(
        downTimeMs: Long,
        rawX: Float,
        rawY: Float,
        rawNx: Float,
        rawNy: Float,
        isHardwareMouse: Boolean,
    ): Pair<Float, Float> {
        val (stabNx, stabNy) = if (!isHardwareMouse) {
            findStablePrePinchCoord(downTimeMs, rawNx, rawNy)
        } else {
            rawNx to rawNy
        }
        anchorNx = stabNx
        anchorNy = stabNy
        pinchDownTimeMs = downTimeMs
        pinchStartRawX = rawX
        pinchStartRawY = rawY
        pinchDeadzoneBroken = isHardwareMouse
        return stabNx to stabNy
    }

    fun stabilizePointer(
        eventTimeMs: Long,
        rawX: Float,
        rawY: Float,
        viewWidth: Float,
        viewHeight: Float,
        deadzonePx: Float,
        isHardwareMouse: Boolean,
        allowOutOfBounds: Boolean = false,
    ): Pair<Float, Float> {
        val minBound = if (allowOutOfBounds) -8f else 0f
        val maxBound = if (allowOutOfBounds) 9f else 1f
        val rawNx = (rawX / viewWidth).coerceIn(minBound, maxBound)
        val rawNy = (rawY / viewHeight).coerceIn(minBound, maxBound)
        if (isHardwareMouse) return rawNx to rawNy
        if (!pinchDeadzoneBroken) {
            val elapsed = eventTimeMs - pinchDownTimeMs
            val travel = hypot(rawX - pinchStartRawX, rawY - pinchStartRawY)
            if (elapsed < 260L && travel < deadzonePx) {
                return anchorNx to anchorNy
            }
            pinchDeadzoneBroken = true
        }
        val outNx = if (allowOutOfBounds) (rawX / viewWidth).coerceIn(-8f, 9f) else rawNx.coerceIn(0f, 1f)
        val outNy = if (allowOutOfBounds) (rawY / viewHeight).coerceIn(-8f, 9f) else rawNy.coerceIn(0f, 1f)
        return outNx to outNy
    }
}

internal object AndroidVkKeyMapper {
    fun mapAndroidKeyToVk(keyCode: Int): Pair<Int, Boolean>? {
        if (keyCode in KeyEvent.KEYCODE_A..KeyEvent.KEYCODE_Z) {
            return (0x41 + (keyCode - KeyEvent.KEYCODE_A)) to false
        }
        if (keyCode in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9) {
            return (0x30 + (keyCode - KeyEvent.KEYCODE_0)) to false
        }
        if (keyCode in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F12) {
            return (0x70 + (keyCode - KeyEvent.KEYCODE_F1)) to false
        }
        if (keyCode in KeyEvent.KEYCODE_NUMPAD_0..KeyEvent.KEYCODE_NUMPAD_9) {
            return (0x60 + (keyCode - KeyEvent.KEYCODE_NUMPAD_0)) to false
        }
        return when (keyCode) {
            KeyEvent.KEYCODE_DEL -> 0x08 to false
            KeyEvent.KEYCODE_TAB -> 0x09 to false
            KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> 0x0D to (keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER)
            KeyEvent.KEYCODE_NUMPAD_DIVIDE -> 0x6F to true
            KeyEvent.KEYCODE_NUMPAD_MULTIPLY -> 0x6A to false
            KeyEvent.KEYCODE_NUMPAD_SUBTRACT -> 0x6D to false
            KeyEvent.KEYCODE_NUMPAD_ADD -> 0x6B to false
            KeyEvent.KEYCODE_NUMPAD_DOT -> 0x6E to false
            KeyEvent.KEYCODE_NUMPAD_EQUALS -> 0xC0 to false
            KeyEvent.KEYCODE_SHIFT_LEFT -> 0xA0 to false
            KeyEvent.KEYCODE_SHIFT_RIGHT -> 0xA1 to true
            KeyEvent.KEYCODE_CTRL_LEFT -> 0xA2 to false
            KeyEvent.KEYCODE_CTRL_RIGHT -> 0xA3 to true
            KeyEvent.KEYCODE_ALT_LEFT -> 0xA4 to false
            KeyEvent.KEYCODE_ALT_RIGHT -> 0xA5 to true
            KeyEvent.KEYCODE_META_LEFT -> 0x5B to true
            KeyEvent.KEYCODE_META_RIGHT -> 0x5C to true
            KeyEvent.KEYCODE_CAPS_LOCK -> 0x14 to false
            KeyEvent.KEYCODE_ESCAPE -> 0x1B to false
            KeyEvent.KEYCODE_SPACE -> 0x20 to false
            KeyEvent.KEYCODE_PAGE_UP -> 0x21 to true
            KeyEvent.KEYCODE_PAGE_DOWN -> 0x22 to true
            KeyEvent.KEYCODE_MOVE_END -> 0x23 to true
            KeyEvent.KEYCODE_MOVE_HOME -> 0x24 to true
            KeyEvent.KEYCODE_DPAD_LEFT -> 0x25 to true
            KeyEvent.KEYCODE_DPAD_UP -> 0x26 to true
            KeyEvent.KEYCODE_DPAD_RIGHT -> 0x27 to true
            KeyEvent.KEYCODE_DPAD_DOWN -> 0x28 to true
            KeyEvent.KEYCODE_INSERT -> 0x2D to true
            KeyEvent.KEYCODE_FORWARD_DEL -> 0x2E to true
            KeyEvent.KEYCODE_SEMICOLON -> 0xBA to false
            KeyEvent.KEYCODE_EQUALS -> 0xBB to false
            KeyEvent.KEYCODE_COMMA -> 0xBC to false
            KeyEvent.KEYCODE_MINUS -> 0xBD to false
            KeyEvent.KEYCODE_PERIOD -> 0xBE to false
            KeyEvent.KEYCODE_SLASH -> 0xBF to false
            KeyEvent.KEYCODE_GRAVE -> 0xC0 to false
            KeyEvent.KEYCODE_LEFT_BRACKET -> 0xDB to false
            KeyEvent.KEYCODE_BACKSLASH -> 0xDC to false
            KeyEvent.KEYCODE_RIGHT_BRACKET -> 0xDD to false
            KeyEvent.KEYCODE_APOSTROPHE -> 0xDE to false
            KeyEvent.KEYCODE_ZENKAKU_HANKAKU -> 0x19 to false
            KeyEvent.KEYCODE_HENKAN -> 0x1C to false
            KeyEvent.KEYCODE_MUHENKAN -> 0x1D to false
            KeyEvent.KEYCODE_KATAKANA_HIRAGANA -> 0xF2 to false
            KeyEvent.KEYCODE_KANA -> 0x16 to false
            KeyEvent.KEYCODE_EISU -> 0xF0 to false
            KeyEvent.KEYCODE_YEN -> 0xDC to false
            KeyEvent.KEYCODE_RO -> 0xE2 to false
            else -> null
        }
    }
}
