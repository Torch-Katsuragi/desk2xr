package com.k_root.desk2xr

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class VrTextHudBufferTest {

    @Test
    fun japaneseImeFlowAndEmptyEnter() {
        val buf = VrTextHudBuffer()
        assertTrue(buf.isEmpty())

        buf.setComposing("にほんご")
        assertFalse(buf.isEmpty())
        assertFalse(buf.hasCommittedOnly())
        assertEquals(VrTextHudAction.None, buf.handleKeyAction(PcKeyboardBridge.ACT_ENTER, false, false, false))

        buf.commitText("日本語")
        assertEquals("", buf.composing)
        assertEquals("日本語", buf.committedText())
        assertTrue(buf.hasCommittedOnly())

        val sendAct = buf.handleKeyAction(PcKeyboardBridge.ACT_ENTER, false, false, false)
        assertEquals(VrTextHudAction.SendUnicodeText("日本語"), sendAct)
        assertTrue(buf.isEmpty())

        val vrEnter = buf.handleKeyAction(PcKeyboardBridge.ACT_ENTER, false, false, false)
        assertEquals(VrTextHudAction.ForwardVrKey(0x0D, false), vrEnter)
    }

    @Test
    fun emojiSurrogatePairBackspaceAndLeftEdgeForward() {
        val buf = VrTextHudBuffer()
        buf.commitText("🎉")
        assertEquals(2, buf.cursor)

        assertEquals(VrTextHudAction.None, buf.handleKeyAction(PcKeyboardBridge.ACT_BACKSPACE, false, false, false))
        assertEquals("", buf.committedText())
        assertEquals(0, buf.cursor)

        assertEquals(
            VrTextHudAction.ForwardVrKey(0x08, false),
            buf.handleKeyAction(PcKeyboardBridge.ACT_BACKSPACE, false, false, false),
        )
    }

    @Test
    fun cursorMovementAndEmptyNavigationForward() {
        val buf = VrTextHudBuffer()
        assertEquals(
            VrTextHudAction.ForwardVrKey(0x25, true),
            buf.handleKeyAction(PcKeyboardBridge.ACT_LEFT, false, false, false),
        )
        assertEquals(
            VrTextHudAction.ForwardVrKey(0x27, true),
            buf.handleKeyAction(PcKeyboardBridge.ACT_RIGHT, false, false, false),
        )
        assertEquals(
            VrTextHudAction.ForwardVrKey(0x2E, true),
            buf.handleKeyAction(PcKeyboardBridge.ACT_DELETE, false, false, false),
        )

        buf.commitText("ab")
        assertEquals(2, buf.cursor)
        buf.handleKeyAction(PcKeyboardBridge.ACT_LEFT, false, false, false)
        buf.handleKeyAction(PcKeyboardBridge.ACT_LEFT, false, false, false)
        assertEquals(0, buf.cursor)

        // Even with text to the right, Backspace at index 0 forwards to VR.
        assertEquals(
            VrTextHudAction.ForwardVrKey(0x08, false),
            buf.handleKeyAction(PcKeyboardBridge.ACT_BACKSPACE, false, false, false),
        )
        assertEquals("ab", buf.committedText())
    }

    @Test
    fun escapeClearsFirstThenExits() {
        val buf = VrTextHudBuffer()
        buf.commitText("hello")
        assertEquals(VrTextHudAction.None, buf.handleKeyAction(PcKeyboardBridge.ACT_ESCAPE, false, false, false))
        assertTrue(buf.isEmpty())
        assertEquals(VrTextHudAction.ExitMode, buf.handleKeyAction(PcKeyboardBridge.ACT_ESCAPE, false, false, false))
    }

    @Test
    fun pasteAndSend() {
        val buf = VrTextHudBuffer()
        assertEquals(
            VrTextHudAction.None,
            buf.handleKeyAction(PcKeyboardBridge.ACT_PASTE, false, true, false, payload = "テスト🚀"),
        )
        assertEquals("テスト🚀", buf.committedText())
        assertEquals(
            VrTextHudAction.SendUnicodeText("テスト🚀"),
            buf.handleKeyAction(PcKeyboardBridge.ACT_ENTER, false, false, false),
        )
    }
}
