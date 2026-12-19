#pragma once
#include <cstdint>
#include <linux/input-event-codes.h>

namespace d2x {

inline int mapWinVkToLinuxKey(uint16_t vk, uint16_t rawScanCode = 0) {
    // JIS physical scancode overrides
    if (rawScanCode == 0x7D) return KEY_YEN;
    if (rawScanCode == 0x73) return KEY_RO;

    switch (vk) {
        case 0x08: return KEY_BACKSPACE;
        case 0x09: return KEY_TAB;
        case 0x0D: return KEY_ENTER;
        case 0x10:
        case 0xA0: return KEY_LEFTSHIFT;
        case 0xA1: return KEY_RIGHTSHIFT;
        case 0x11:
        case 0xA2: return KEY_LEFTCTRL;
        case 0xA3: return KEY_RIGHTCTRL;
        case 0x12:
        case 0xA4: return KEY_LEFTALT;
        case 0xA5: return KEY_RIGHTALT;
        case 0x13: return KEY_PAUSE;
        case 0x14: return KEY_CAPSLOCK;
        case 0x1B: return KEY_ESC;
        case 0x20: return KEY_SPACE;
        case 0x21: return KEY_PAGEUP;
        case 0x22: return KEY_PAGEDOWN;
        case 0x23: return KEY_END;
        case 0x24: return KEY_HOME;
        case 0x25: return KEY_LEFT;
        case 0x26: return KEY_UP;
        case 0x27: return KEY_RIGHT;
        case 0x28: return KEY_DOWN;
        case 0x2C: return KEY_SYSRQ;
        case 0x2D: return KEY_INSERT;
        case 0x2E: return KEY_DELETE;
        case 0x5B: return KEY_LEFTMETA;
        case 0x5C: return KEY_RIGHTMETA;
        case 0x5D: return KEY_COMPOSE;

        case 0x30: return KEY_0;
        case 0x31: return KEY_1;
        case 0x32: return KEY_2;
        case 0x33: return KEY_3;
        case 0x34: return KEY_4;
        case 0x35: return KEY_5;
        case 0x36: return KEY_6;
        case 0x37: return KEY_7;
        case 0x38: return KEY_8;
        case 0x39: return KEY_9;

        case 0x41: return KEY_A;
        case 0x42: return KEY_B;
        case 0x43: return KEY_C;
        case 0x44: return KEY_D;
        case 0x45: return KEY_E;
        case 0x46: return KEY_F;
        case 0x47: return KEY_G;
        case 0x48: return KEY_H;
        case 0x49: return KEY_I;
        case 0x4A: return KEY_J;
        case 0x4B: return KEY_K;
        case 0x4C: return KEY_L;
        case 0x4D: return KEY_M;
        case 0x4E: return KEY_N;
        case 0x4F: return KEY_O;
        case 0x50: return KEY_P;
        case 0x51: return KEY_Q;
        case 0x52: return KEY_R;
        case 0x53: return KEY_S;
        case 0x54: return KEY_T;
        case 0x55: return KEY_U;
        case 0x56: return KEY_V;
        case 0x57: return KEY_W;
        case 0x58: return KEY_X;
        case 0x59: return KEY_Y;
        case 0x5A: return KEY_Z;

        // Numpad
        case 0x60: return KEY_KP0;
        case 0x61: return KEY_KP1;
        case 0x62: return KEY_KP2;
        case 0x63: return KEY_KP3;
        case 0x64: return KEY_KP4;
        case 0x65: return KEY_KP5;
        case 0x66: return KEY_KP6;
        case 0x67: return KEY_KP7;
        case 0x68: return KEY_KP8;
        case 0x69: return KEY_KP9;
        case 0x6A: return KEY_KPASTERISK;
        case 0x6B: return KEY_KPPLUS;
        case 0x6C: return KEY_KPCOMMA;
        case 0x6D: return KEY_KPMINUS;
        case 0x6E: return KEY_KPDOT;
        case 0x6F: return KEY_KPSLASH;

        case 0x70: return KEY_F1;
        case 0x71: return KEY_F2;
        case 0x72: return KEY_F3;
        case 0x73: return KEY_F4;
        case 0x74: return KEY_F5;
        case 0x75: return KEY_F6;
        case 0x76: return KEY_F7;
        case 0x77: return KEY_F8;
        case 0x78: return KEY_F9;
        case 0x79: return KEY_F10;
        case 0x7A: return KEY_F11;
        case 0x7B: return KEY_F12;
        case 0x7C: return KEY_F13;
        case 0x7D: return KEY_F14;
        case 0x7E: return KEY_F15;
        case 0x7F: return KEY_F16;

        case 0x90: return KEY_NUMLOCK;
        case 0x91: return KEY_SCROLLLOCK;

        // Media keys
        case 0xAD: return KEY_MUTE;
        case 0xAE: return KEY_VOLUMEDOWN;
        case 0xAF: return KEY_VOLUMEUP;
        case 0xB0: return KEY_NEXTSONG;
        case 0xB1: return KEY_PREVIOUSSONG;
        case 0xB2: return KEY_STOPCD;
        case 0xB3: return KEY_PLAYPAUSE;

        // OEM / punctuation
        case 0xBA: return KEY_SEMICOLON;
        case 0xBB: return KEY_EQUAL;
        case 0xBC: return KEY_COMMA;
        case 0xBD: return KEY_MINUS;
        case 0xBE: return KEY_DOT;
        case 0xBF: return KEY_SLASH;
        case 0xC0: return KEY_GRAVE;
        case 0xDB: return KEY_LEFTBRACE;
        case 0xDC: return KEY_BACKSLASH;
        case 0xDD: return KEY_RIGHTBRACE;
        case 0xDE: return KEY_APOSTROPHE;
        case 0xE2: return KEY_RO;

        // JIS / IME keys
        case 0x15:
        case 0x16:
        case 0xF1:
        case 0xF2: return KEY_KATAKANAHIRAGANA;
        case 0x19:
        case 0x1A:
        case 0xF0:
        case 0xF3:
        case 0xF4: return KEY_ZENKAKUHANKAKU;
        case 0x1C: return KEY_HENKAN;
        case 0x1D: return KEY_MUHENKAN;
        default: return -1;
    }
}

inline uint8_t mapLinuxKeyToHidModifier(int code) {
    switch (code) {
        case KEY_LEFTCTRL:   return 0x01;
        case KEY_LEFTSHIFT:  return 0x02;
        case KEY_LEFTALT:    return 0x04;
        case KEY_LEFTMETA:   return 0x08;
        case KEY_RIGHTCTRL:  return 0x10;
        case KEY_RIGHTSHIFT: return 0x20;
        case KEY_RIGHTALT:   return 0x40;
        case KEY_RIGHTMETA:  return 0x80;
        default:             return 0x00;
    }
}

inline uint16_t mapLinuxKeyToWinVk(int code) {
    if (code >= KEY_1 && code <= KEY_9) return static_cast<uint16_t>('1' + (code - KEY_1));
    if (code == KEY_0) return '0';
    if (code >= KEY_F1 && code <= KEY_F10) return static_cast<uint16_t>(0x70 + (code - KEY_F1));
    switch (code) {
        case KEY_A: return 'A'; case KEY_B: return 'B'; case KEY_C: return 'C'; case KEY_D: return 'D';
        case KEY_E: return 'E'; case KEY_F: return 'F'; case KEY_G: return 'G'; case KEY_H: return 'H';
        case KEY_I: return 'I'; case KEY_J: return 'J'; case KEY_K: return 'K'; case KEY_L: return 'L';
        case KEY_M: return 'M'; case KEY_N: return 'N'; case KEY_O: return 'O'; case KEY_P: return 'P';
        case KEY_Q: return 'Q'; case KEY_R: return 'R'; case KEY_S: return 'S'; case KEY_T: return 'T';
        case KEY_U: return 'U'; case KEY_V: return 'V'; case KEY_W: return 'W'; case KEY_X: return 'X';
        case KEY_Y: return 'Y'; case KEY_Z: return 'Z';
        case KEY_ESC: return 0x1B;
        case KEY_ENTER: case KEY_KPENTER: return 0x0D;
        case KEY_TAB: return 0x09;
        case KEY_BACKSPACE: return 0x08;
        case KEY_SPACE: return 0x20;
        case KEY_MINUS: return 0xBD;
        case KEY_EQUAL: return 0xBB;
        case KEY_LEFTBRACE: return 0xDB;
        case KEY_RIGHTBRACE: return 0xDD;
        case KEY_BACKSLASH: case KEY_YEN: return 0xDC;
        case KEY_SEMICOLON: return 0xBA;
        case KEY_APOSTROPHE: return 0xDE;
        case KEY_GRAVE: return 0xC0;
        case KEY_COMMA: return 0xBC;
        case KEY_DOT: return 0xBE;
        case KEY_SLASH: return 0xBF;
        case KEY_RO: return 0xE2;
        case KEY_CAPSLOCK: return 0x14;
        case KEY_F11: return 0x7A;
        case KEY_F12: return 0x7B;
        case KEY_SYSRQ: return 0x2C;
        case KEY_SCROLLLOCK: return 0x91;
        case KEY_PAUSE: return 0x13;
        case KEY_INSERT: return 0x2D;
        case KEY_HOME: return 0x24;
        case KEY_PAGEUP: return 0x21;
        case KEY_DELETE: return 0x2E;
        case KEY_END: return 0x23;
        case KEY_PAGEDOWN: return 0x22;
        case KEY_RIGHT: return 0x27;
        case KEY_LEFT: return 0x25;
        case KEY_DOWN: return 0x28;
        case KEY_UP: return 0x26;
        case KEY_NUMLOCK: return 0x90;
        case KEY_KPSLASH: return 0x6F;
        case KEY_KPASTERISK: return 0x6A;
        case KEY_KPMINUS: return 0x6D;
        case KEY_KPPLUS: return 0x6B;
        case KEY_KP0: return 0x60;
        case KEY_KP1: return 0x61;
        case KEY_KP2: return 0x62;
        case KEY_KP3: return 0x63;
        case KEY_KP4: return 0x64;
        case KEY_KP5: return 0x65;
        case KEY_KP6: return 0x66;
        case KEY_KP7: return 0x67;
        case KEY_KP8: return 0x68;
        case KEY_KP9: return 0x69;
        case KEY_KPDOT: return 0x6E;
        case KEY_LEFTCTRL: return 0xA2;
        case KEY_RIGHTCTRL: return 0xA3;
        case KEY_LEFTSHIFT: return 0xA0;
        case KEY_RIGHTSHIFT: return 0xA1;
        case KEY_LEFTALT: return 0xA4;
        case KEY_RIGHTALT: return 0xA5;
        case KEY_LEFTMETA: return 0x5B;
        case KEY_RIGHTMETA: return 0x5C;
        case KEY_COMPOSE: return 0x5D;
        case KEY_ZENKAKUHANKAKU: return 0xF3;
        case KEY_HENKAN: return 0x1C;
        case KEY_MUHENKAN: return 0x1D;
        case KEY_KATAKANAHIRAGANA: return 0xF2;
        default: return 0;
    }
}

inline uint8_t mapLinuxKeyToHidUsage(int code) {
    if (code >= KEY_1 && code <= KEY_9) return static_cast<uint8_t>(0x1E + (code - KEY_1));
    if (code == KEY_0) return 0x27;
    if (code >= KEY_F1 && code <= KEY_F10) return static_cast<uint8_t>(0x3A + (code - KEY_F1));
    switch (code) {
        case KEY_A: return 0x04; case KEY_B: return 0x05; case KEY_C: return 0x06; case KEY_D: return 0x07;
        case KEY_E: return 0x08; case KEY_F: return 0x09; case KEY_G: return 0x0A; case KEY_H: return 0x0B;
        case KEY_I: return 0x0C; case KEY_J: return 0x0D; case KEY_K: return 0x0E; case KEY_L: return 0x0F;
        case KEY_M: return 0x10; case KEY_N: return 0x11; case KEY_O: return 0x12; case KEY_P: return 0x13;
        case KEY_Q: return 0x14; case KEY_R: return 0x15; case KEY_S: return 0x16; case KEY_T: return 0x17;
        case KEY_U: return 0x18; case KEY_V: return 0x19; case KEY_W: return 0x1A; case KEY_X: return 0x1B;
        case KEY_Y: return 0x1C; case KEY_Z: return 0x1D;
        case KEY_ENTER: return 0x28;
        case KEY_ESC: return 0x29;
        case KEY_BACKSPACE: return 0x2A;
        case KEY_TAB: return 0x2B;
        case KEY_SPACE: return 0x2C;
        case KEY_MINUS: return 0x2D;
        case KEY_EQUAL: return 0x2E;
        case KEY_LEFTBRACE: return 0x2F;
        case KEY_RIGHTBRACE: return 0x30;
        case KEY_BACKSLASH: return 0x31;
        case KEY_SEMICOLON: return 0x33;
        case KEY_APOSTROPHE: return 0x34;
        case KEY_GRAVE: return 0x35;
        case KEY_COMMA: return 0x36;
        case KEY_DOT: return 0x37;
        case KEY_SLASH: return 0x38;
        case KEY_CAPSLOCK: return 0x39;
        case KEY_F11: return 0x44;
        case KEY_F12: return 0x45;
        case KEY_SYSRQ: return 0x46;
        case KEY_SCROLLLOCK: return 0x47;
        case KEY_PAUSE: return 0x48;
        case KEY_INSERT: return 0x49;
        case KEY_HOME: return 0x4A;
        case KEY_PAGEUP: return 0x4B;
        case KEY_DELETE: return 0x4C;
        case KEY_END: return 0x4D;
        case KEY_PAGEDOWN: return 0x4E;
        case KEY_RIGHT: return 0x4F;
        case KEY_LEFT: return 0x50;
        case KEY_DOWN: return 0x51;
        case KEY_UP: return 0x52;
        case KEY_NUMLOCK: return 0x53;
        case KEY_KPSLASH: return 0x54;
        case KEY_KPASTERISK: return 0x55;
        case KEY_KPMINUS: return 0x56;
        case KEY_KPPLUS: return 0x57;
        case KEY_KPENTER: return 0x58;
        case KEY_KP1: return 0x59;
        case KEY_KP2: return 0x5A;
        case KEY_KP3: return 0x5B;
        case KEY_KP4: return 0x5C;
        case KEY_KP5: return 0x5D;
        case KEY_KP6: return 0x5E;
        case KEY_KP7: return 0x5F;
        case KEY_KP8: return 0x60;
        case KEY_KP9: return 0x61;
        case KEY_KP0: return 0x62;
        case KEY_KPDOT: return 0x63;
        case KEY_COMPOSE: return 0x65;
        case KEY_RO: return 0x87;
        case KEY_YEN: return 0x89;
        case KEY_HENKAN: return 0x8A;
        case KEY_MUHENKAN: return 0x8B;
        case KEY_ZENKAKUHANKAKU: return 0xB6;
        case KEY_KATAKANAHIRAGANA: return 0xB7;
        default: return 0x00;
    }
}

} // namespace d2x
