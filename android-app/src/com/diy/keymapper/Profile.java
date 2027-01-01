package com.diy.keymapper;

import java.io.ByteArrayOutputStream;
import java.util.ArrayList;
import java.util.List;

/** 一個遊戲的鍵位。座標都是遊戲畫面方向的比例 0..1。不依賴 Android，方便在電腦上測試。 */
final class Profile {
    static final int HOLD = 1, TOGGLE = 2, SWIPE = 3, MENU = 4, BAG = 5, MAX_NODES = 40;   // BAG：背包，(x,y) 打開、(x2,y2) 關閉，輪流點
    static final float SIZE = .054f;                              // 按鍵圓圈預設半徑，相對螢幕短邊（約 21dp）
    /** 按住類按鍵按下後的動作；和韌體的 NF_* 旗標對應，見 common/mapper/profile.h */
    static final int MODE_HOLD = 0, MODE_TAP_PRESS = 1, MODE_REPEAT = 2, MODE_TAP_RELEASE = 3;
    /** 長短按：0 = 按下就觸發，短按 = 分界以內放開才點一下，長按 = 按滿分界才觸發。分界是毫秒，10 為單位 */
    static final int NOW = 0, SHORT = 1, LONG = 2, SPLIT = 250, SPLIT_MIN = 100, SPLIT_MAX = 1000;
    static final String[] PRESS = {"按下就觸發", "短按", "長按"};
    static final int COMBO_MAX = 3;                               // 組合鍵：主鍵以外最多再加幾個先按住的鍵
    static final int RADIUS = 5, REPEAT_MIN = 45;                 // 預設落點隨機半徑（遊戲畫面像素）；連點最短間隔（韌體也是）

    static final class Node {
        int type = HOLD, code;
        float x = .5f, y = .5f, x2 = .6f, y2 = .5f;
        float size = SIZE;                                        // 圓圈半徑，只用來對準遊戲的按鈕；存在鍵位後面的編輯資料裡
        float menuR = .2f, menuSens = 1f;                         // 多功能：長按後手指可移動的半徑（相對螢幕高度）、鼠標靈敏度
        int mode = MODE_HOLD;                                     // 只對「按住」類型有效
        int holdMs = 0;                                           // 按住多久才生效，0 = 立刻；「放開才點」不用
        int repeatMs = 100;                                       // 連點間隔
        int radius = RADIUS;                                      // 落點隨機半徑（遊戲畫面像素）
        boolean bagHold;                                          // 只對背包：true = 按住打開、放開關閉；false = 按一下切換
        int[] combo = {};                                         // 組合鍵：要先按住的鍵，最多 COMBO_MAX 個；讀取用 combo()
        boolean stopRun;                                          // 按下時取消「按一下 Shift 切換」的奔跑（蹲、趴、開鏡）；任何類型都能用

        int press = NOW, split = SPLIT;                           // 長短按和分界；讀取用 press()、splitOf()
        int role;                                                 // 專用按鈕的編號（ROLES），0 = 普通按鈕；只影響顯示的名稱

        /** 多功能鍵自己就分長短，滾輪沒有按住狀態，這兩種不能用長短按 */
        boolean canPress() { return type != MENU && code != 0xF5 && code != 0xF6; }
        int press() { return canPress() ? press : NOW; }
        boolean sameKey(Node o) { return code == o.code && sameCombo(o); }
        String roleName() { return role > 0 && role < ROLES.length ? ROLES[role].name : ""; }
        /** 圓圈下面的字，例如「互動・短按」（和 profile.js 的 caption 相同） */
        String caption() {
            String r = roleName(), s = press() == NOW ? "" : PRESS[press()];
            return r.isEmpty() || s.isEmpty() ? r + s : r + "・" + s;
        }

        Node() {}
        Node(int type, int code, float x, float y) { this.type = type; this.code = code; this.x = x; this.y = y; x2 = Math.min(1, x + .1f); y2 = y; }

        /** 組合鍵要先按住的鍵：去掉重複、主鍵自己和滾輪，由小到大排好（和 profile.js 的 comboOf 相同） */
        int[] combo() {
            return java.util.Arrays.stream(combo).filter(c -> c > 0 && c < 0xF5 && c != code).distinct().sorted().limit(COMBO_MAX).toArray();
        }
        boolean sameCombo(Node o) { return java.util.Arrays.equals(combo(), o.combo()); }
        /** 完整名稱，例如「左Ctrl+F」 */
        String keyName() { return comboName() + Keys.name(code); }
        /** 先按住的部分，例如「左Ctrl+」；沒有就是空的 */
        String comboName() {
            StringBuilder s = new StringBuilder();
            for (int c : combo()) s.append(Keys.name(c)).append('+');
            return s.toString();
        }

        /** 寫入板子的觸發旗標，只有按住類型和背包才有 */
        int flags() { return trigger() | (stopRun ? 16 : 0) | (press() == SHORT ? 32 : press() == LONG ? 64 : 0); }   // NF_STOP_RUN、NF_SHORT、NF_LONG
        private int trigger() {
            if (press() == SHORT) return 0;                       // 短按只點一下
            if (type == BAG) return bagHold ? 1 : 0;              // NF_BAG_HOLD
            if (type != HOLD) return 0;
            int f = mode == MODE_TAP_PRESS ? 1 : mode == MODE_REPEAT ? 4 : mode == MODE_TAP_RELEASE ? 2 : 0;
            return holdMs > 0 && mode != MODE_TAP_RELEASE && press() == NOW ? f | 8 : f;
        }

        Node copy() {
            Node k = new Node(type, code, x, y);
            k.x2 = x2; k.y2 = y2; k.size = size; k.menuR = menuR; k.menuSens = menuSens;
            k.mode = mode; k.holdMs = holdMs; k.repeatMs = repeatMs; k.radius = radius; k.bagHold = bagHold; k.stopRun = stopRun; k.combo = combo.clone();
            k.press = press; k.split = split; k.role = role;
            return k;
        }
    }

    String name = "新遊戲";
    int rotation = 1, screenW = 2400, screenH = 1080;
    int toggleCode = 0x35;                                        // `：按一下顯示遊戲游標，再按一下隱藏
    boolean cursorHold;                                           // 呼出游標：false = 按一下切換，true = 按住顯示、放開隱藏（和 toggleCode 一樣所有遊戲共用）
    float cursorX = .5f, cursorY = .5f;                           // 游標每次出現的位置
    float cursorSens = 1f;                                        // 遊戲游標靈敏度，只取 2^(k/16) 這些值（寫進 [42] bit2..7）

    /** 游標靈敏度寫入板子的 6 位元：0 = 1 倍，其他 = 2^((v-32)/16) 倍。和 profile.js、profile.c 相同 */
    static int cursorSensCode(float s) {
        int v = Math.max(1, Math.min(63, Math.round(32 + 16 * (float) (Math.log(s) / Math.log(2)))));
        return v == 32 ? 0 : v;
    }
    static float cursorSensOf(int v) { return v == 0 ? 1f : (float) Math.pow(2, (v - 32) / 16.0); }
    static float snapCursorSens(float s) { return cursorSensOf(cursorSensCode(s)); }
    int sprintAngle = 45;                                         // 奔跑時按左右鍵，往側邊轉幾度
    boolean joyOn = true, lookOn = true;
    int[] joyCodes = {0x1A, 0x04, 0x16, 0x07};                    // 上左下右 = WASD
    float joyX = .17f, joyY = .72f, joyR = .14f;                  // 半徑相對螢幕高度
    boolean sprintOn = false;                                     // 輪盤正上方的奔跑鈕，Shift + 前進觸發
    float sprintReach = 2.8f;                                     // 鈕心到輪盤中心的距離，相對輪盤半徑
    boolean sprintToggle;                                         // 奔跑方式：false = 按住 Shift，true = 按一下 Shift 切換（再按一下才取消）
    boolean joyRangeOn = false;                                   // 浮動輪盤：每次按下時輪盤中心在框內隨機
    float joyRangeX = .04f, joyRangeY = .38f, joyRangeW = .3f, joyRangeH = .58f;
    float lookX = .48f, lookY = .12f, lookW = .34f, lookH = .62f;
    float sensX = 1f, sensY = 1f;                                 // 每個鼠標計數移動的像素
    int lookMode = 0;                                             // 邊緣換手：0 單指（Android 預設） 1 雙指接力 2 單指穩定
    int touchMs = 0;                                              // 觸控回報最短間隔（毫秒），0 = 每毫秒；有些遊戲收太密會卡
    final List<Node> nodes = new ArrayList<>();

    float sprintY() { return Math.max(0, joyY - joyR * sprintReach); }
    /** 奔跑鈕的半徑（占畫面高）：0 = 跟著輪盤（輪盤半徑的 0.49 倍）。只用來對準遊戲的奔跑圖示，存在編輯資料裡。 */
    float sprintSize = 0;
    float sprintR() { return sprintSize > 0 ? sprintSize : joyR * .49f; }
    /** 改輪盤大小：奔跑鈕的位置和大小都不跟著變（兩個分開調）。 */
    void setJoyR(float r) {
        float sy = joyY - joyR * sprintReach;
        if (sprintOn && sprintSize == 0) sprintSize = sprintR();
        joyR = r;
        if (sprintOn) sprintReach = Math.max(1.1f, Math.min(8f, (joyY - sy) / joyR));
    }

    /** 剛打開輪盤隨機時：框沒有包住輪盤中心，就換成以輪盤為中心、輪盤四倍大的框 */
    void fitRange() {
        float rx = joyR * screenH / screenW;
        if (joyX >= joyRangeX && joyX <= joyRangeX + joyRangeW && joyY >= joyRangeY && joyY <= joyRangeY + joyRangeH) return;
        joyRangeW = Math.min(1, rx * 4); joyRangeH = Math.min(1, joyR * 4);
        joyRangeX = Math.max(0, Math.min(1 - joyRangeW, joyX - joyRangeW / 2));
        joyRangeY = Math.max(0, Math.min(1 - joyRangeH, joyY - joyRangeH / 2));
    }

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
        name = o.name; rotation = o.rotation; screenW = o.screenW; screenH = o.screenH; toggleCode = o.toggleCode; cursorHold = o.cursorHold;
        joyOn = o.joyOn; lookOn = o.lookOn; joyCodes = o.joyCodes.clone();
        joyRangeOn = o.joyRangeOn; joyRangeX = o.joyRangeX; joyRangeY = o.joyRangeY; joyRangeW = o.joyRangeW; joyRangeH = o.joyRangeH;
        joyX = o.joyX; joyY = o.joyY; joyR = o.joyR; sprintOn = o.sprintOn; sprintReach = o.sprintReach; sprintSize = o.sprintSize; sprintToggle = o.sprintToggle; sprintAngle = o.sprintAngle;
        cursorX = o.cursorX; cursorY = o.cursorY; cursorSens = o.cursorSens;
        lookX = o.lookX; lookY = o.lookY; lookW = o.lookW; lookH = o.lookH;
        sensX = o.sensX; sensY = o.sensY; lookMode = o.lookMode; touchMs = o.touchMs;
        List<Node> copy = new ArrayList<>();
        for (Node n : o.nodes) copy.add(n.copy());
        nodes.clear();
        nodes.addAll(copy);
    }

    /** 同一個鍵、同一組組合鍵的長短按共用一個分界；不一樣時取最小的（和 profile.js、固件相同） */
    int splitOf(Node k) {
        int ms = k.split;
        for (Node n : nodes) if (n.press() != NOW && n.sameKey(k)) ms = Math.min(ms, n.split);
        return Math.max(SPLIT_MIN, Math.min(SPLIT_MAX, ms));
    }
    void setSplit(Node k, float ms) {
        int v = Math.max(SPLIT_MIN, Math.min(SPLIT_MAX, Math.round(ms / 10) * 10));
        k.split = v;
        for (Node n : nodes) if (n.press() != NOW && n.sameKey(k)) n.split = v;
    }
    /** 和這個按鈕配成一對的另一個（短按對長按），沒有就是 null */
    Node pairOf(Node k) {
        for (Node n : nodes) if (n != k && n.press() != NOW && n.press() != k.press() && n.sameKey(k)) return n;
        return null;
    }
    /** 在旁邊放配對的另一個按鈕 */
    Node addPair(Node k) {
        Node n = new Node(HOLD, k.code, k.x > .8f ? k.x - .1f : k.x + .1f, k.y);
        n.combo = k.combo(); n.press = k.press() == SHORT ? LONG : SHORT; n.split = splitOf(k); n.size = k.size;
        nodes.add(n);
        return n;
    }
    /** 長短按下面的說明，和 profile.js 的 pressNote 相同 */
    String pressNote(Node k) {
        String ms = splitOf(k) + " ms";
        return k.press() == SHORT ? "按下後 " + ms + " 以內放開，才點一下這個位置。要等放開才知道是短按，所以會慢約 0.1 秒，開火、瞄準、跳躍不建議用。"
                : k.press() == LONG ? "按滿 " + ms + " 觸發，之後跟著按鍵，放開才抬起。" + ms + " 以內放開不會觸發。"
                : "同一個鍵可以短按、長按點不同的位置：這個選「短按」或「長按」，再放另一個按鈕給另一種。";
    }

    static final class Role {
        final String name; final int code, type; final boolean stopRun;
        Role(String name, int code, int type, boolean stopRun) { this.name = name; this.code = code; this.type = type; this.stopRun = stopRun; }
    }
    /** 專用按鈕：名稱、預設按鍵、類型、按下時取消奔跑。編號（位置）會存進鍵位，只能往後加，不能改順序。和 profile.js 的 ROLES 相同 */
    static final Role[] ROLES = {null, new Role("開火", 0xF0, HOLD, false), new Role("瞄準", 0xF1, HOLD, true), new Role("跳躍", 0x2C, HOLD, false),
        new Role("蹲下", 0x06, HOLD, true), new Role("趴下", 0x1D, HOLD, true), new Role("換彈", 0x15, HOLD, false), new Role("互動", 0x09, HOLD, false),
        new Role("背包", 0x2B, BAG, false), new Role("地圖", 0x10, HOLD, false), new Role("左探頭", 0x14, HOLD, false), new Role("右探頭", 0x08, HOLD, false),
        new Role("主武器", 0x1E, HOLD, false), new Role("副武器", 0x1F, HOLD, false), new Role("近戰", 0x19, HOLD, false), new Role("投擲物", 0x0A, HOLD, false),
        new Role("治療", 0x0B, HOLD, false), new Role("射擊模式", 0x05, HOLD, false), new Role("標記", 0xF2, HOLD, false)};
    /** 加一個專用按鈕。預設按鍵已經有一個普通按鈕時，直接把它標成這個用途；被別的功能用掉時先不綁鍵 */
    Node addRole(int role, float x, float y) {
        Role r = ROLES[role];
        List<Node> had = new ArrayList<>();
        for (Node n : nodes) if (n.code == r.code) had.add(n);
        if (had.size() == 1) {
            Node n = had.get(0);
            if (n.role == 0 && n.type == r.type && n.combo().length == 0 && n.press() == NOW) { n.role = role; return n; }
        }
        Node n = new Node(r.type, !uses(r.code).isEmpty() || !had.isEmpty() ? 0 : r.code, x, y);
        n.role = role; n.stopRun = r.stopRun;
        nodes.add(n);
        return n;
    }

    /** 這個按鍵目前用在哪裡。超過一項代表按一下會同時觸發多件事，可能是故意的，所以只提醒。 */
    List<String> uses(int code) { return uses(new Node(HOLD, code, 0, 0)); }

    /** 組合鍵：同一個主鍵、不同組合只會觸發一個，不算重複；短按和長按也是（和 profile.js 的 uses 相同） */
    List<String> uses(Node of) {
        int code = of.code;
        List<String> u = new ArrayList<>();
        if (code == 0) return u;
        String[] dir = {"移動・上", "移動・左", "移動・下", "移動・右"}, type = {"", "按住", "切換", "滑動", "多功能", "背包"};
        if (joyOn) for (int i = 0; i < 4; i++) if (joyCodes[i] == code) u.add(dir[i]);
        if (joyOn && sprintOn && (code == 0xE1 || code == 0xE5)) u.add("Shift 奔跑");
        if (toggleCode == code && of.combo().length == 0) u.add(cursorHold ? "按住顯示游標" : "顯示／隱藏游標");
        for (Node n : nodes) if (n.sameKey(of) && !(of.press() != NOW && n.press() != NOW && of.press() != n.press()))
            u.add("按鍵（" + (n.caption().isEmpty() ? type[n.type] : n.caption()) + "）");
        return u;
    }

    /** 組合鍵下面的說明，和 profile.js 的 comboNote 相同 */
    static String comboNote(Node k) {
        String c = k.comboName(), key = Keys.name(k.code);
        return c.isEmpty() ? "要和別的鍵一起按才觸發時，點上面再按那個鍵。例如加左Ctrl，就變成先按住左Ctrl、再按這個鍵才觸發。"
                : "先按住「" + c.substring(0, c.length() - 1) + "」，再按「" + key + "」才觸發，順序不能反過來。按組合鍵時，只綁「" + key + "」的按鈕不會一起觸發。";
    }

    /** 先按住的鍵自己也有功能時的提醒，沒有就是空字串。和 profile.js 的 comboWarn 相同 */
    String comboWarn(Node k) {
        List<String> w = new ArrayList<>();
        for (int c : k.combo()) if (!uses(c).isEmpty()) w.add("「" + Keys.name(c) + "」自己也用於：" + String.join("、", uses(c)));
        return w.isEmpty() ? "" : String.join("；", w) + "。按組合鍵時會先觸發，不想要就換一個沒用到的鍵。";
    }

    /** 奔跑方式「按一下切換」下面的說明：哪些鍵會取消奔跑（和 profile.js 的 stopRunNote 相同） */
    String stopRunNote() {
        java.util.LinkedHashSet<String> keys = new java.util.LinkedHashSet<>();
        for (Node n : nodes) if (n.stopRun && n.code != 0) keys.add(n.keyName());
        return !keys.isEmpty() ? "會取消奔跑的按鍵：" + String.join("、", keys) + "。按了之後再按一下 Shift 就重新奔跑。"
                : "遊戲會因為蹲下、趴下、開鏡停止奔跑時：點那個按鍵，打開「按下時取消奔跑」，之後再按一下 Shift 就會重新奔跑，不用按兩下。";
    }

    private static void u16(ByteArrayOutputStream o, int v) {
        v = Math.max(0, Math.min(65535, v));
        o.write(v & 0xFF);
        o.write(v >> 8);
    }

    private static void frac(ByteArrayOutputStream o, float v) { u16(o, Math.round(v * 65535)); }

    /** 輪盤隨機框會寫入板子：輪盤開著、有綁按鍵、框不是空的 */
    boolean rangeUsed() {
        return joyOn && joyRangeOn && (joyCodes[0] | joyCodes[1] | joyCodes[2] | joyCodes[3]) != 0
                && Math.round(joyRangeW * 65535) > 0 && Math.round(joyRangeH * 65535) > 0;
    }

    /** 有背包鍵：2026-12-11 以前的 S3-B 固件不認得，整份鍵位會被拒絕 */
    boolean hasBag() {
        for (int i = 0; i < Math.min(nodes.size(), MAX_NODES); i++) if (nodes.get(i).type == BAG) return true;
        return false;
    }

    /** 用到了舊固件不認得的功能（整份鍵位會被拒絕）：回傳功能名稱，沒有就是 null */
    String needsNew() { return hasPress() ? "長短按" : hasCombo() ? "組合鍵" : null; }
    boolean hasPress() {                                          // S3-B、P4 要 2026123102 以後
        for (int i = 0; i < Math.min(nodes.size(), MAX_NODES); i++) if (nodes.get(i).press() != NOW) return true;
        return false;
    }
    boolean hasCombo() {
        for (int i = 0; i < Math.min(nodes.size(), MAX_NODES); i++) if (nodes.get(i).combo().length > 0) return true;
        return false;
    }

    /** 有沒有用到版本 3 的功能。沒用到就照舊寫版本 2，舊韌體也讀得懂，現有鍵位的內容不變。 */
    boolean needsV3() {
        if (rangeUsed() || hasCombo() || hasPress()) return true;
        for (int i = 0; i < Math.min(nodes.size(), MAX_NODES); i++) { Node k = nodes.get(i); if (k.flags() != 0 || k.radius != RADIUS || k.role != 0) return true; }
        return false;
    }

    /** 映射用的那段，舊固件也讀得懂（有組合鍵、長短按時除外，那時是版本 4、5）。格式見 common/mapper/profile.c */
    byte[] toBytes() {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        int n = Math.min(nodes.size(), MAX_NODES);
        boolean v5 = hasPress(), v4 = v5 || hasCombo(), v3 = needsV3();
        o.write('K'); o.write('M'); o.write(v5 ? 5 : v4 ? 4 : v3 ? 3 : 2);
        o.write(rotation); o.write(toggleCode); o.write(n);
        u16(o, screenW); u16(o, screenH);
        for (int c : joyCodes) o.write(joyOn ? c : 0);
        frac(o, joyX); frac(o, joyY); frac(o, joyR);
        frac(o, lookX); frac(o, lookY); frac(o, lookOn ? lookW : 0); frac(o, lookOn ? lookH : 0);
        u16(o, Math.round(sensX * 256)); u16(o, Math.round(sensY * 256));
        u16(o, lookMode); u16(o, sprintOn ? Math.round(sprintReach * 100) : 0);
        frac(o, cursorX); frac(o, cursorY);
        o.write(Math.max(0, Math.min(80, sprintAngle))); o.write(Math.max(0, Math.min(20, touchMs)));
        o.write((cursorHold ? 1 : 0) | (sprintToggle ? 2 : 0) | cursorSensCode(cursorSens) << 2); o.write(0);   // [42] bit0 游標按住才顯示、bit1 切換奔跑、bit2..7 游標靈敏度（舊韌體忽略）
        if (v3) {
            boolean range = rangeUsed();
            frac(o, range ? joyRangeX : 0); frac(o, range ? joyRangeY : 0); frac(o, range ? joyRangeW : 0); frac(o, range ? joyRangeH : 0);
        }
        for (int i = 0; i < n; i++) {
            Node k = nodes.get(i);
            o.write(k.type); o.write(k.code);
            frac(o, k.x); frac(o, k.y);
            if (k.type == MENU) { frac(o, k.menuR); u16(o, Math.round(k.menuSens * 256)); }
            else { frac(o, k.x2); frac(o, k.y2); }
            if (v3) {
                int f = k.flags();
                o.write(f); o.write(k.radius == RADIUS ? 0 : Math.max(1, Math.min(255, k.radius)));
                u16(o, (f & 8) != 0 ? k.holdMs : 0); u16(o, (f & 4) != 0 ? k.repeatMs : 0);
                o.write(k.role); o.write(0);                      // 用途（只給編輯畫面看）；預留給步驟序列
            }
            if (v4) {
                int[] c = k.combo();
                for (int j = 0; j < COMBO_MAX; j++) o.write(j < c.length ? c[j] : 0);
                o.write(k.press() != NOW ? splitOf(k) / 10 : 0);
            }
        }
        return o.toByteArray();
    }

    private static final int VIEW_HEAD = 26, VIEW_NODE = 16;

    /** 完整的一份：後面接編輯資料（按鍵大小、關閉的功能原本的設定）。板子要 2026122803 以後才收，見 UsbLink.sendProfile */
    byte[] toFull() {
        byte[] core = toBytes();
        int n = core[5];
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        o.write(core, 0, core.length);
        o.write('K'); o.write('X'); o.write(1); o.write(n);
        o.write((joyOn ? 1 : 0) | (lookOn ? 2 : 0) | (joyRangeOn ? 4 : 0)); o.write(0);
        for (int c : joyCodes) o.write(c);
        frac(o, sprintSize); u16(o, Math.round(sprintReach * 100)); frac(o, lookW); frac(o, lookH);
        frac(o, joyRangeX); frac(o, joyRangeY); frac(o, joyRangeW); frac(o, joyRangeH);
        for (Node k : nodes.subList(0, n)) {
            frac(o, k.size); frac(o, k.x2); frac(o, k.y2); frac(o, k.menuR); u16(o, Math.round(k.menuSens * 256));
            u16(o, k.holdMs); u16(o, k.repeatMs); o.write(k.mode); o.write(k.bagHold ? 1 : 0);
        }
        return o.toByteArray();
    }

    /** 編輯資料從第幾個 byte 開始；沒有或格式不對回傳 -1 */
    private static int viewAt(byte[] b) {
        if (b == null || b.length < 36) return -1;
        int n = b[5] & 255, at = b[2] >= 4 ? 52 + n * 22 : b[2] == 3 ? 52 + n * 18 : (b[2] == 2 ? 44 : 36) + n * 10;
        return b.length == at + VIEW_HEAD + n * VIEW_NODE && b[at] == 'K' && b[at + 1] == 'X' && b[at + 2] == 1 && (b[at + 3] & 255) == n ? at : -1;
    }
    static boolean hasView(byte[] b) { return viewAt(b) >= 0; }

    /** 板子上的鍵位 -> 模型，和 touch-side/web/profile.js 的 fromBytes 相同。不合法時回傳 null。
     *  名稱不在二進位裡。沒有編輯資料時，按鍵大小、關閉的輪盤和視角原本的位置用預設值；要保留手機上的請用 adopt。 */
    static Profile fromBytes(byte[] b) {
        int v = viewAt(b);
        if (v < 0) return fromCore(b);
        Profile p = fromCore(java.util.Arrays.copyOf(b, v));
        if (p == null) return null;
        p.joyOn = (b[v + 4] & 1) != 0; p.lookOn = (b[v + 4] & 2) != 0; p.joyRangeOn = (b[v + 4] & 4) != 0;
        for (int i = 0; i < 4; i++) p.joyCodes[i] = b[v + 6 + i] & 255;
        p.sprintSize = Math.min(.3f, f(b, v + 10)); p.sprintReach = Math.max(1.1f, Math.min(8f, u16(b, v + 12) / 100f));
        p.lookW = f(b, v + 14); p.lookH = f(b, v + 16);
        p.joyRangeX = f(b, v + 18); p.joyRangeY = f(b, v + 20); p.joyRangeW = f(b, v + 22); p.joyRangeH = f(b, v + 24);
        for (int i = 0; i < p.nodes.size(); i++) {
            int o = v + VIEW_HEAD + i * VIEW_NODE;
            Node k = p.nodes.get(i);
            k.size = u16(b, o) > 0 ? f(b, o) : SIZE;
            if (k.type == MENU) { k.x2 = f(b, o + 2); k.y2 = f(b, o + 4); }
            else { k.menuR = f(b, o + 6); k.menuSens = u16(b, o + 8) / 256f; }
            k.holdMs = Math.min(5000, u16(b, o + 10)); k.repeatMs = Math.max(REPEAT_MIN, Math.min(5000, u16(b, o + 12)));
            int m = b[o + 14] & 255;
            k.mode = m <= 3 ? m : MODE_HOLD; k.bagHold = b[o + 15] != 0;
        }
        return p;
    }

    /** 讀備份檔（APP 或網頁下載的 keymap.bin）；不是備份檔回傳 null */
    static Profile fromBackup(java.io.InputStream in) throws java.io.IOException {
        byte[] b = new byte[4096];                                // 最長的鍵位不到 2 KB
        int n = 0;
        for (int k; n < b.length && (k = in.read(b, n, b.length - n)) > 0; ) n += k;
        return n == b.length ? null : fromBytes(java.util.Arrays.copyOf(b, n));
    }

    private static Profile fromCore(byte[] b) {
        if (b == null || b.length < 36 || b[0] != 'K' || b[1] != 'M' || b[2] < 1 || b[2] > 5) return null;
        boolean v2 = b[2] >= 2, v3 = b[2] >= 3, v4 = b[2] >= 4, v5 = b[2] == 5;
        int head = v3 ? 52 : v2 ? 44 : 36, size = v4 ? 22 : v3 ? 18 : 10, count = b[5] & 255;
        if (b.length < head || (b[3] & 255) > 3 || count > MAX_NODES || b.length != head + count * size || u16(b, 6) == 0 || u16(b, 8) == 0) return null;
        if (v3 && b[43] != 0) return null;
        Profile p = new Profile();
        p.rotation = b[3]; p.toggleCode = b[4] & 255;
        p.screenW = u16(b, 6); p.screenH = u16(b, 8);
        int[] codes = {b[10] & 255, b[11] & 255, b[12] & 255, b[13] & 255};
        p.joyOn = (codes[0] | codes[1] | codes[2] | codes[3]) != 0;
        if (p.joyOn) p.joyCodes = codes;
        p.joyX = f(b, 14); p.joyY = f(b, 16); p.joyR = f(b, 18);
        p.lookOn = u16(b, 24) > 0;
        p.lookX = f(b, 20); p.lookY = f(b, 22);
        if (p.lookOn) { p.lookW = f(b, 24); p.lookH = f(b, 26); }
        p.sensX = u16(b, 28) / 256f; p.sensY = u16(b, 30) / 256f;
        p.lookMode = (b[32] & 255) <= 2 ? b[32] : 0;
        int reach = u16(b, 34);
        p.sprintOn = b[33] == 0 && reach >= 110 && reach <= 800;
        if (p.sprintOn) p.sprintReach = reach / 100f;
        if (v2) { p.cursorX = f(b, 36); p.cursorY = f(b, 38); p.sprintAngle = Math.min(80, b[40] & 255); p.touchMs = (b[41] & 255) <= 20 ? b[41] : 0; p.cursorHold = (b[42] & 1) != 0; p.sprintToggle = (b[42] & 2) != 0; p.cursorSens = cursorSensOf((b[42] & 255) >> 2); }
        if (v3 && u16(b, 48) > 0 && u16(b, 50) > 0) {
            p.joyRangeOn = true;
            p.joyRangeX = f(b, 44); p.joyRangeY = f(b, 46); p.joyRangeW = f(b, 48); p.joyRangeH = f(b, 50);
        }
        for (int i = 0; i < count; i++) {
            int o = head + i * size;
            Node k = new Node(b[o] & 255, b[o + 1] & 255, f(b, o + 2), f(b, o + 4));
            if (k.type < HOLD || k.type > (v2 ? BAG : SWIPE)) return null;
            if (k.type == MENU) { k.menuR = f(b, o + 6); k.menuSens = u16(b, o + 8) / 256f; }
            else { k.x2 = f(b, o + 6); k.y2 = f(b, o + 8); }
            if (v3) {
                if (b[o + 17] != 0) return null;
                k.stopRun = (b[o + 10] & 16) != 0;
                int fl = b[o + 10] & 15;
                if (k.type == BAG) { k.bagHold = (fl & 1) != 0; fl = 0; }
                k.mode = (fl & 2) != 0 ? MODE_TAP_RELEASE : (fl & 4) != 0 ? MODE_REPEAT : (fl & 1) != 0 ? MODE_TAP_PRESS : MODE_HOLD;
                if ((fl & 8) != 0) k.holdMs = u16(b, o + 12);
                if ((fl & 4) != 0) k.repeatMs = u16(b, o + 14);
                if (b[o + 11] != 0) k.radius = b[o + 11] & 255;
                if ((b[o + 16] & 255) < ROLES.length) k.role = b[o + 16] & 255;
            }
            if (v4) {
                k.combo = new int[]{b[o + 18] & 255, b[o + 19] & 255, b[o + 20] & 255};
                if (!v5 && b[o + 21] != 0 || java.util.Arrays.stream(k.combo).anyMatch(c -> c > 0xF4)) return null;
                k.combo = k.combo();
            }
            if (v5) {
                int fl = b[o + 10] & 96;
                if (fl == 96) return null;
                k.press = (fl & 32) != 0 ? SHORT : fl != 0 ? LONG : NOW; k.press = k.press();
                if (k.press != NOW && b[o + 21] != 0) k.split = (b[o + 21] & 255) * 10;
            }
            p.nodes.add(k);
        }
        return p;
    }

    private static int u16(byte[] b, int i) { return (b[i] & 255) | (b[i + 1] & 255) << 8; }
    private static float f(byte[] b, int i) { return u16(b, i) / 65535f; }

    /** 換成板子上的鍵位（例如網頁改過的）。名稱、呼出游標的按鍵留著手機的；有編輯資料時其他都照板子的，沒有才再保留：按鍵大小（類型和按鍵相同、位置最近的那個）、
     *  關閉的視角範圍和輪盤按鍵、關閉時的奔跑距離和輪盤隨機框。格式不對時不改動並回傳 false。 */
    boolean adopt(byte[] b) {
        Profile q = fromBytes(b);
        if (q == null) return false;
        q.name = name;
        q.toggleCode = toggleCode;                                // 所有遊戲共用，只在 APP 的設定裡改
        q.cursorHold = cursorHold;
        if (hasView(b)) { copyFrom(q); return true; }
        if (!q.lookOn) { q.lookW = lookW; q.lookH = lookH; }
        if (!q.joyOn) q.joyCodes = joyCodes.clone();
        if (!q.sprintOn) q.sprintReach = sprintReach;
        q.sprintSize = sprintSize;
        if (!q.joyRangeOn) { q.joyRangeX = joyRangeX; q.joyRangeY = joyRangeY; q.joyRangeW = joyRangeW; q.joyRangeH = joyRangeH; }
        boolean[] used = new boolean[nodes.size()];
        for (Node k : q.nodes) {
            int best = -1;
            float bestD = Float.MAX_VALUE;
            for (int i = 0; i < nodes.size(); i++) {
                Node n = nodes.get(i);
                float d = (n.x - k.x) * (n.x - k.x) + (n.y - k.y) * (n.y - k.y);
                if (!used[i] && n.type == k.type && n.code == k.code && n.sameCombo(k) && n.press() == k.press() && d < bestD) { best = i; bestD = d; }
            }
            if (best >= 0) { used[best] = true; k.size = nodes.get(best).size; }
        }
        copyFrom(q);
        return true;
    }
}
