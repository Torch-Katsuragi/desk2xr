package com.k_root.desk2xr

sealed class VrTextHudAction {
    object None : VrTextHudAction()
    data class SendUnicodeText(val text: String) : VrTextHudAction()
    data class ForwardVrKey(val vk: Int, val isExt: Boolean = false) : VrTextHudAction()
    object ExitMode : VrTextHudAction()
}

/**
 * Pure JVM-testable buffer for the zero-collision F2 VR Text HUD (buffer + Enter-to-send).
 * Handles IME composing text, committed Unicode/emoji (surrogate-pair safe), cursor navigation,
 * and forwarding empty-buffer / left-edge control keys directly to the active VR app.
 */
class VrTextHudBuffer(private val maxChars: Int = 512) {
    private val committed = StringBuilder()

    var composing: String = ""
        private set

    var cursor: Int = 0
        private set

    fun committedText(): String = committed.toString()

    fun isEmpty(): Boolean = committed.isEmpty() && composing.isEmpty()

    fun hasCommittedOnly(): Boolean = committed.isNotEmpty() && composing.isEmpty()

    fun reset() {
        committed.setLength(0)
        composing = ""
        cursor = 0
    }

    fun setComposing(text: String) {
        composing = text
    }

    fun commitText(text: String) {
        composing = ""
        if (text.isEmpty()) return
        val remaining = (maxChars - committed.length).coerceAtLeast(0)
        if (remaining <= 0) return
        val toInsert = if (text.length <= remaining) {
            text
        } else {
            var end = remaining
            if (end > 0 && Character.isHighSurrogate(text[end - 1])) {
                end -= 1
            }
            text.substring(0, end)
        }
        if (toInsert.isEmpty()) return
        val safeCursor = cursor.coerceIn(0, committed.length)
        committed.insert(safeCursor, toInsert)
        cursor = safeCursor + toInsert.length
    }

    fun handleKeyAction(
        act: Int,
        shift: Boolean,
        ctrl: Boolean,
        alt: Boolean,
        payload: String = "",
    ): VrTextHudAction {
        return when (act) {
            PcKeyboardBridge.ACT_BACKSPACE -> {
                if (composing.isNotEmpty()) {
                    VrTextHudAction.None
                } else if (cursor > 0) {
                    if (ctrl && !alt) {
                        var start = cursor
                        while (start > 0 && committed[start - 1].isWhitespace()) start--
                        while (start > 0 && !committed[start - 1].isWhitespace()) start--
                        committed.delete(start, cursor)
                        cursor = start
                    } else {
                        val prev = prevCodePointIndex(committed, cursor)
                        committed.delete(prev, cursor)
                        cursor = prev
                    }
                    VrTextHudAction.None
                } else {
                    VrTextHudAction.ForwardVrKey(0x08, isExt = false)
                }
            }
            PcKeyboardBridge.ACT_DELETE -> {
                if (composing.isNotEmpty()) {
                    VrTextHudAction.None
                } else if (cursor < committed.length) {
                    val next = nextCodePointIndex(committed, cursor)
                    committed.delete(cursor, next)
                    VrTextHudAction.None
                } else if (committed.isEmpty()) {
                    VrTextHudAction.ForwardVrKey(0x2E, isExt = true)
                } else {
                    VrTextHudAction.None
                }
            }
            PcKeyboardBridge.ACT_ENTER -> {
                if (composing.isNotEmpty()) {
                    VrTextHudAction.None
                } else if (!shift && !ctrl && !alt) {
                    if (committed.isNotEmpty()) {
                        val text = committed.toString().trimEnd('\r', '\n')
                        reset()
                        if (text.isNotEmpty()) {
                            VrTextHudAction.SendUnicodeText(text)
                        } else {
                            VrTextHudAction.ForwardVrKey(0x0D, isExt = false)
                        }
                    } else {
                        VrTextHudAction.ForwardVrKey(0x0D, isExt = false)
                    }
                } else if (shift && !ctrl && !alt) {
                    if (committed.isNotEmpty()) {
                        commitText("\n")
                        VrTextHudAction.None
                    } else {
                        VrTextHudAction.ForwardVrKey(0x0D, isExt = false)
                    }
                } else {
                    VrTextHudAction.None
                }
            }
            PcKeyboardBridge.ACT_LEFT -> {
                if (composing.isNotEmpty()) {
                    VrTextHudAction.None
                } else if (committed.isNotEmpty()) {
                    if (cursor > 0) {
                        cursor = prevCodePointIndex(committed, cursor)
                    }
                    VrTextHudAction.None
                } else {
                    VrTextHudAction.ForwardVrKey(0x25, isExt = true)
                }
            }
            PcKeyboardBridge.ACT_RIGHT -> {
                if (composing.isNotEmpty()) {
                    VrTextHudAction.None
                } else if (committed.isNotEmpty()) {
                    if (cursor < committed.length) {
                        cursor = nextCodePointIndex(committed, cursor)
                    }
                    VrTextHudAction.None
                } else {
                    VrTextHudAction.ForwardVrKey(0x27, isExt = true)
                }
            }
            PcKeyboardBridge.ACT_HOME -> {
                if (committed.isNotEmpty()) {
                    cursor = 0
                    VrTextHudAction.None
                } else {
                    VrTextHudAction.ForwardVrKey(0x24, isExt = true)
                }
            }
            PcKeyboardBridge.ACT_END -> {
                if (committed.isNotEmpty()) {
                    cursor = committed.length
                    VrTextHudAction.None
                } else {
                    VrTextHudAction.ForwardVrKey(0x23, isExt = true)
                }
            }
            PcKeyboardBridge.ACT_TAB -> {
                if (committed.isEmpty() && composing.isEmpty()) {
                    VrTextHudAction.ForwardVrKey(0x09, isExt = false)
                } else {
                    VrTextHudAction.None
                }
            }
            PcKeyboardBridge.ACT_PASTE -> {
                if (payload.isNotEmpty()) {
                    commitText(payload)
                }
                VrTextHudAction.None
            }
            PcKeyboardBridge.ACT_ESCAPE -> {
                if (composing.isNotEmpty()) {
                    composing = ""
                    VrTextHudAction.None
                } else if (committed.isNotEmpty()) {
                    reset()
                    VrTextHudAction.None
                } else {
                    VrTextHudAction.ExitMode
                }
            }
            else -> VrTextHudAction.None
        }
    }

    private fun prevCodePointIndex(seq: CharSequence, index: Int): Int {
        if (index <= 0) return 0
        val i = index - 1
        return if (i > 0 && Character.isLowSurrogate(seq[i]) && Character.isHighSurrogate(seq[i - 1])) {
            i - 1
        } else {
            i
        }
    }

    private fun nextCodePointIndex(seq: CharSequence, index: Int): Int {
        if (index >= seq.length) return seq.length
        return if (index + 1 < seq.length &&
            Character.isHighSurrogate(seq[index]) &&
            Character.isLowSurrogate(seq[index + 1])
        ) {
            index + 2
        } else {
            index + 1
        }
    }
}
