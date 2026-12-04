package com.diy.keymapper;

import java.io.ByteArrayOutputStream;
import java.util.ArrayList;
import java.util.List;

/** 一個遊戲的鍵位。座標都是遊戲畫面方向的比例 0..1。不依賴 Android，方便在電腦上測試。 */
final class Profile {
    static final int HOLD = 1, TOGGLE = 2, SWIPE = 3, MENU = 4, MAX_NODES = 40;
    static final float SIZE = .054f;                              // 按鍵圓圈預設半徑，相對螢幕短邊（約 21dp）

    static final class Node {
        int type = HOLD, code;
        float x = .5f, y = .5f, x2 = .6f, y2 = .5f;
        float size = SIZE;                                        // 圓圈半徑，只用來對準遊戲的按鈕，不寫入板子
        float menuR = .2f, menuSens = 1f;                         // 多功能：長按後手指可移動的半徑（相對螢幕高度）、鼠標靈敏度

        Node() {}
        Node(int type, int code, float x, float y) { this.type = type; this.code = code; this.x = x; this.y = y; x2 = Math.min(1, x + .1f); y2 = y; }

        Node copy() {
            Node k = new Node(type, code, x, y);
            k.x2 = x2; k.y2 = y2; k.size = size; k.menuR = menuR; k.menuSens = menuSens;
            return k;
        }
    }

    String name = "新遊戲";
    int rotation = 1, screenW = 2400, screenH = 1080;
    int toggleCode = 0x35;                                        // `：按一下顯示遊戲游標，再按一下隱藏
    float cursorX = .5f, cursorY = .5f;                           // 游標每次出現的位置
    int sprintAngle = 45;                                         // 奔跑時按左右鍵，往側邊轉幾度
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

    /** 就地換成另一份內容（復原用）。畫布和面板都拿著同一個物件。 */
    void copyFrom(Profile o) {
        name = o.name; rotation = o.rotation; screenW = o.screenW; screenH = o.screenH; toggleCode = o.toggleCode;
        joyOn = o.joyOn; lookOn = o.lookOn; joyCodes = o.joyCodes.clone();
        joyX = o.joyX; joyY = o.joyY; joyR = o.joyR; sprintOn = o.sprintOn; sprintReach = o.sprintReach; sprintAngle = o.sprintAngle;
        cursorX = o.cursorX; cursorY = o.cursorY;
        lookX = o.lookX; lookY = o.lookY; lookW = o.lookW; lookH = o.lookH;
        sensX = o.sensX; sensY = o.sensY; lookMode = o.lookMode;
        List<Node> copy = new ArrayList<>();
        for (Node n : o.nodes) copy.add(n.copy());
        nodes.clear();
        nodes.addAll(copy);
    }

    /** 這個按鍵目前用在哪裡。超過一項代表按一下會同時觸發多件事，可能是故意的，所以只提醒。 */
    List<String> uses(int code) {
        List<String> u = new ArrayList<>();
        if (code == 0) return u;
        String[] dir = {"移動・上", "移動・左", "移動・下", "移動・右"}, type = {"", "按住", "切換", "滑動", "多功能"};
        if (joyOn) for (int i = 0; i < 4; i++) if (joyCodes[i] == code) u.add(dir[i]);
        if (joyOn && sprintOn && (code == 0xE1 || code == 0xE5)) u.add("Shift 奔跑");
        if (toggleCode == code) u.add("顯示／隱藏游標");
        for (Node n : nodes) if (n.code == code) u.add("按鍵（" + type[n.type] + "）");
        return u;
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
        o.write('K'); o.write('M'); o.write(2);
        o.write(rotation); o.write(toggleCode); o.write(n);
        u16(o, screenW); u16(o, screenH);
        for (int c : joyCodes) o.write(joyOn ? c : 0);
        frac(o, joyX); frac(o, joyY); frac(o, joyR);
        frac(o, lookX); frac(o, lookY); frac(o, lookOn ? lookW : 0); frac(o, lookOn ? lookH : 0);
        u16(o, Math.round(sensX * 256)); u16(o, Math.round(sensY * 256));
        u16(o, lookMode); u16(o, sprintOn ? Math.round(sprintReach * 100) : 0);
        frac(o, cursorX); frac(o, cursorY);
        o.write(Math.max(0, Math.min(80, sprintAngle))); o.write(0); u16(o, 0);
        for (int i = 0; i < n; i++) {
            Node k = nodes.get(i);
            o.write(k.type); o.write(k.code);
            frac(o, k.x); frac(o, k.y);
            if (k.type == MENU) { frac(o, k.menuR); u16(o, Math.round(k.menuSens * 256)); }
            else { frac(o, k.x2); frac(o, k.y2); }
        }
        return o.toByteArray();
    }
}
