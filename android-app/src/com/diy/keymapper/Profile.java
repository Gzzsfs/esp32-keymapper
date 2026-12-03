package com.diy.keymapper;

import java.io.ByteArrayOutputStream;
import java.util.ArrayList;
import java.util.List;

/** 一個遊戲的鍵位。座標都是遊戲畫面方向的比例 0..1。不依賴 Android，方便在電腦上測試。 */
final class Profile {
    static final int HOLD = 1, TOGGLE = 2, SWIPE = 3, MAX_NODES = 40;

    static final class Node {
        int type = HOLD, code;
        float x = .5f, y = .5f, x2 = .6f, y2 = .5f;

        Node() {}
        Node(int type, int code, float x, float y) { this.type = type; this.code = code; this.x = x; this.y = y; x2 = Math.min(1, x + .1f); y2 = y; }
    }

    String name = "新遊戲";
    int rotation = 1, screenW = 2400, screenH = 1080;
    int toggleCode = 0x35;                                        // `
    boolean joyOn = true, lookOn = true;
    int[] joyCodes = {0x1A, 0x04, 0x16, 0x07};                    // 上左下右 = WASD
    float joyX = .17f, joyY = .72f, joyR = .14f;                  // 半徑相對螢幕高度
    boolean sprintOn = false;                                     // 輪盤正上方的奔跑鈕，Shift + 前進觸發
    float sprintReach = 2.8f;                                     // 鈕心到輪盤中心的距離，相對輪盤半徑
    float lookX = .48f, lookY = .12f, lookW = .34f, lookH = .62f;
    float sensX = 1f, sensY = 1f;                                 // 每個鼠標計數移動的像素
    int lookMode = 0;                                             // 邊緣換手：0 單指 1 雙指接力 2 單指穩定
    final List<Node> nodes = new ArrayList<>();

    float sprintY() { return Math.max(0, joyY - joyR * sprintReach); }

    static Profile defaults(String name) {
        Profile p = new Profile();
        p.name = name;
        p.nodes.add(new Node(HOLD, Keys.MOUSE_LEFT, .88f, .62f));
        p.nodes.add(new Node(HOLD, Keys.MOUSE_RIGHT, .80f, .40f));
        p.nodes.add(new Node(HOLD, 0x2C, .93f, .80f));
        p.nodes.add(new Node(HOLD, 0x06, .84f, .90f));
        p.nodes.add(new Node(HOLD, 0x15, .74f, .88f));
        return p;
    }

    private static void u16(ByteArrayOutputStream o, int v) {
        v = Math.max(0, Math.min(65535, v));
        o.write(v & 0xFF);
        o.write(v >> 8);
    }

    private static void frac(ByteArrayOutputStream o, float v) { u16(o, Math.round(v * 65535)); }

    /** 格式見 common/mapper/profile.c */
    byte[] toBytes() {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        int n = Math.min(nodes.size(), MAX_NODES);
        o.write('K'); o.write('M'); o.write(1);
        o.write(rotation); o.write(toggleCode); o.write(n);
        u16(o, screenW); u16(o, screenH);
        for (int c : joyCodes) o.write(joyOn ? c : 0);
        frac(o, joyX); frac(o, joyY); frac(o, joyR);
        frac(o, lookX); frac(o, lookY); frac(o, lookOn ? lookW : 0); frac(o, lookOn ? lookH : 0);
        u16(o, Math.round(sensX * 256)); u16(o, Math.round(sensY * 256));
        u16(o, lookMode); u16(o, sprintOn ? Math.round(sprintReach * 100) : 0);
        for (int i = 0; i < n; i++) {
            Node k = nodes.get(i);
            o.write(k.type); o.write(k.code);
            frac(o, k.x); frac(o, k.y); frac(o, k.x2); frac(o, k.y2);
        }
        return o.toByteArray();
    }
}
