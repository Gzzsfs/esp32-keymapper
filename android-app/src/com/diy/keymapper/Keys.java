package com.diy.keymapper;

import java.util.LinkedHashMap;
import java.util.Map;

/** 按鍵代碼，與 common/mapper/profile.h 一致。 */
final class Keys {
    static final int MOUSE_LEFT = 0xF0, MOUSE_RIGHT = 0xF1, MOUSE_MIDDLE = 0xF2, MOUSE_BACK = 0xF3, MOUSE_FORWARD = 0xF4;
    static final Map<Integer, String> ALL = new LinkedHashMap<>();

    static {
        String[] mouse = {"左鍵", "右鍵", "中鍵", "側鍵後", "側鍵前", "滾輪上", "滾輪下"};
        for (int i = 0; i < mouse.length; i++) ALL.put(0xF0 + i, mouse[i]);
        for (int i = 0; i < 26; i++) ALL.put(0x04 + i, String.valueOf((char) ('A' + i)));
        for (int i = 0; i < 10; i++) ALL.put(0x1E + i, String.valueOf((i + 1) % 10));
        String[] a = {"Enter", "Esc", "退格", "Tab", "空格", "-", "=", "[", "]", "\\", "#", ";", "'", "`", ",", ".", "/", "Caps"};
        for (int i = 0; i < a.length; i++) ALL.put(0x28 + i, a[i]);
        for (int i = 0; i < 12; i++) ALL.put(0x3A + i, "F" + (i + 1));
        String[] b = {"Ins", "Home", "PgUp", "Del", "End", "PgDn", "→", "←", "↓", "↑"};
        for (int i = 0; i < b.length; i++) ALL.put(0x49 + i, b[i]);
        String[] m = {"左Ctrl", "左Shift", "左Alt", "左Win", "右Ctrl", "右Shift", "右Alt", "右Win"};
        for (int i = 0; i < m.length; i++) ALL.put(0xE0 + i, m[i]);
    }

    static String name(int code) {
        if (code == 0) return "未設定";
        String s = ALL.get(code);
        return s != null ? s : String.format("0x%02X", code);
    }

    private Keys() {}
}
