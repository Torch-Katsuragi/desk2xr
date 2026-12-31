package com.k_root.desk2xr

import android.view.KeyEvent
import org.junit.Assert.assertEquals
import org.junit.Test

class FullSpaceVrKeyMapTest {
    @Test
    fun androidKeyCodeToWinVk_mapsFullAlphabetDigitsAndVrHotkeys() {
        assertEquals(0x41, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_A))
        assertEquals(0x59, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_Y))
        assertEquals(0x5A, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_Z))
        assertEquals(0x30, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_0))
        assertEquals(0x39, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_9))
        assertEquals(0x70, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_F1))
        assertEquals(0x71, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_F2))
        assertEquals(0x77, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_F8))
        assertEquals(0x7A, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_F11))
        assertEquals(0x7B, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_F12))
        assertEquals(0x23, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_MOVE_END))
        assertEquals(0xA2, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_CTRL_LEFT))
        assertEquals(0xDC, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_BACKSLASH))
        assertEquals(0x08, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_DEL))
        assertEquals(0, VrKeyMap.androidKeyCodeToWinVk(KeyEvent.KEYCODE_VOLUME_UP))
    }
}
