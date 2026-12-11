package com.diy.keymapper;
public class Dump {
    private static void check(boolean ok) { if (!ok) throw new AssertionError(); }
    /** 和 tests/web_profile.js 的 v3sample 相同 */
    static Profile v3sample(Profile p) {
        Profile r = new Profile(); r.copyFrom(p);
        r.joyRangeOn = true; r.joyRangeX = .05f; r.joyRangeY = .4f; r.joyRangeW = .3f; r.joyRangeH = .55f;
        r.nodes.get(0).mode = Profile.MODE_REPEAT; r.nodes.get(0).repeatMs = 120;
        r.nodes.get(1).mode = Profile.MODE_TAP_RELEASE; r.nodes.get(1).holdMs = 300;      // 放開才點不用等待時間
        r.nodes.get(2).holdMs = 250;
        r.nodes.get(3).mode = Profile.MODE_TAP_PRESS; r.nodes.get(3).holdMs = 100;
        r.nodes.get(4).radius = 12;
        r.nodes.get(6).radius = 20;
        return r;
    }

    public static void main(String[] a) throws Exception {
        Profile p = Profile.defaults("t");
        // 選鍵分組要剛好涵蓋全部按鍵，不漏不重
        java.util.List<Integer> all = new java.util.ArrayList<>();
        for (int[] g : Keys.GROUPS.values()) for (int c : g) all.add(c);
        check(all.size() == Keys.ALL.size() && new java.util.HashSet<>(all).equals(Keys.ALL.keySet()));
        // 重複綁定
        Profile u = Profile.defaults("u");
        u.nodes.add(new Profile.Node(1, 0xE1, .5f, .5f));
        check(u.uses(0xE1).size() == 1 && u.uses(0x1A).size() == 1 && u.uses(0).isEmpty());
        u.sprintOn = true;
        check(u.uses(0xE1).size() == 2);
        u.joyOn = false;
        check(u.uses(0xE1).size() == 1 && u.uses(0x1A).isEmpty());
        // 複製與復原：內容相同，節點互不影響
        Profile k = new Profile();
        k.sensX = 3; k.copyFrom(u);
        check(java.util.Arrays.equals(k.toBytes(), u.toBytes()) && k.nodes.get(0) != u.nodes.get(0));
        k.nodes.get(0).x = .1f; k.joyCodes[0] = 9;
        check(u.nodes.get(0).x != .1f && u.joyCodes[0] == 0x1A);
        p.rotation = 3; p.screenW = 2712; p.screenH = 1220; p.sensX = 1.5f; p.sensY = .05f; p.lookMode = 1; p.sprintOn = true; p.sprintReach = 3.45f;
        Profile.Node n = new Profile.Node(Profile.SWIPE, 0xE1, 1f, 0f); n.x2 = .25f; n.y2 = 1f; p.nodes.add(n);
        p.cursorX = .25f; p.cursorY = .75f; p.sprintAngle = 30; p.touchMs = 4;
        Profile.Node m = new Profile.Node(Profile.MENU, 0x15, .6f, .4f); m.menuR = .2f; m.menuSens = 1.5f; m.size = .08f; p.nodes.add(m);
        // 按鍵大小只存在手機：不影響寫入板子的內容，但復原和存檔要保留
        Profile c = new Profile(); c.copyFrom(p);
        check(c.nodes.get(6).size == .08f && c.nodes.get(6).menuSens == 1.5f);
        m.size = .05f; check(java.util.Arrays.equals(c.toBytes(), p.toBytes()));
        java.nio.file.Files.write(java.nio.file.Paths.get(a[0]), p.toBytes());
        Profile q = new Profile();
        for (int i = 0; i < 60; i++) q.nodes.add(new Profile.Node(1, 4, .5f, .5f));
        q.joyOn = q.lookOn = false;
        java.nio.file.Files.write(java.nio.file.Paths.get(a[1]), q.toBytes());
        // 版本 3：只有用到新功能才寫，沒用到維持版本 2
        check(!p.needsV3() && p.toBytes()[2] == 2);
        Profile v = new Profile(); v.copyFrom(p);
        v.joyOn = false; v.joyRangeOn = true; check(v.toBytes()[2] == 2);              // 輪盤關著，隨機框不算
        v.joyOn = true; check(v.toBytes()[2] == 3);
        v.joyRangeOn = false; v.nodes.get(5).mode = Profile.MODE_REPEAT; check(v.toBytes()[2] == 2);   // 滑動鍵不套用觸發方式
        Profile p3 = v3sample(p);
        java.nio.file.Files.write(java.nio.file.Paths.get(a[2]), p3.toBytes());
        check(p3.toBytes().length == 52 + 7 * 18);
        Profile q3 = new Profile(); q3.copyFrom(q);
        for (Profile.Node e : q3.nodes) e.radius = 6;
        java.nio.file.Files.write(java.nio.file.Paths.get(a[3]), q3.toBytes());
        Profile s3 = new Profile(); s3.copyFrom(p3);                                    // 存檔和復原保留新欄位
        check(java.util.Arrays.equals(s3.toBytes(), p3.toBytes()) && s3.nodes.get(1).holdMs == 300);
        Profile r3 = Profile.fromBytes(p3.toBytes());
        check(r3.joyRangeOn && r3.nodes.get(0).mode == Profile.MODE_REPEAT && r3.nodes.get(0).repeatMs == 120
                && r3.nodes.get(1).mode == Profile.MODE_TAP_RELEASE && r3.nodes.get(2).holdMs == 250 && r3.nodes.get(4).radius == 12);
        byte[] b3 = p3.toBytes().clone(); b3[43] = 1; check(Profile.fromBytes(b3) == null);   // 步驟序列還不支援
        b3 = p3.toBytes().clone(); b3[52 + 17] = 1; check(Profile.fromBytes(b3) == null);
        // 讀回：解析再寫出要和原本完全相同；不合法的拒絕
        for (Profile r : new Profile[]{p, q, Profile.defaults("d"), p3, q3}) {
            byte[] raw = r.toBytes();
            check(java.util.Arrays.equals(Profile.fromBytes(raw).toBytes(), raw));
        }
        byte[] bad = p.toBytes().clone(); bad[3] = 4; check(Profile.fromBytes(bad) == null);
        bad = p.toBytes().clone(); bad[6] = bad[7] = 0; check(Profile.fromBytes(bad) == null);
        check(Profile.fromBytes(java.util.Arrays.copyOf(p.toBytes(), p.toBytes().length - 1)) == null);
        check(Profile.fromBytes(null) == null && Profile.fromBytes(new byte[10]) == null);
        // adopt：內容換成板子的，名稱、按鍵大小、關閉的視角範圍留在手機上
        Profile phone = new Profile(); phone.copyFrom(p); phone.name = "手機"; phone.lookW = .4f;
        Profile web = new Profile(); web.copyFrom(p); web.lookOn = false; web.nodes.get(0).x = .3f; web.nodes.remove(1);
        check(phone.adopt(web.toBytes()));
        check(java.util.Arrays.equals(phone.toBytes(), web.toBytes()));
        check(phone.name.equals("手機") && phone.lookW == .4f && !phone.lookOn);
        check(phone.nodes.get(5).size == .05f && phone.nodes.get(0).size == Profile.SIZE);   // 刪掉一個按鍵後，多功能鍵的大小仍沿用
        check(!phone.adopt(bad) && phone.name.equals("手機"));
        // 呼出游標的按鍵在 APP 設定裡全域保存，讀回時不被板子上的蓋掉
        Profile other = new Profile(); other.copyFrom(p); other.toggleCode = 0x3A;
        phone.toggleCode = 0x2B;
        check(phone.adopt(other.toBytes()) && phone.toggleCode == 0x2B);
        other.cursorHold = true; check(phone.adopt(other.toBytes()) && !phone.cursorHold);   // 呼出方式也一樣
        // 背包鍵與游標按住才顯示（2026-12-11）：和 tests/web_profile.js 的 bag 相同
        Profile g = new Profile(); g.copyFrom(p3);
        check(!g.hasBag() && g.toBytes()[42] == 0);
        g.cursorHold = true;
        g.sprintToggle = true; check(g.toBytes()[42] == 3);
        Profile t2 = new Profile(); t2.copyFrom(p); t2.sprintToggle = true;
        check(t2.toBytes()[2] == 2 && t2.toBytes()[42] == 2 && Profile.fromBytes(t2.toBytes()).sprintToggle);   // 切換奔跑不需要版本 3
        g.cursorSens = 2f; check((g.toBytes()[42] & 255) == 0xC3);                  // 游標靈敏度 2 倍 = 48
        for (int sv = 1; sv < 64; sv++) check(Profile.cursorSensCode(Profile.cursorSensOf(sv)) == (sv == 32 ? 0 : sv));
        check(Profile.snapCursorSens(1.01f) == 1f && Profile.cursorSensCode(.01f) == 1 && Profile.cursorSensCode(100f) == 63);
        Profile.Node bag = new Profile.Node(Profile.BAG, 0x2B, .3f, .25f); bag.x2 = .75f; bag.y2 = .1f; bag.bagHold = true; g.nodes.add(bag);
        check(g.hasBag() && (g.toBytes()[42] & 255) == 0xC3 && g.toBytes()[2] == 3);
        java.nio.file.Files.write(java.nio.file.Paths.get(a[4]), g.toBytes());
        Profile rg = Profile.fromBytes(g.toBytes());
        check(rg.cursorHold && rg.sprintToggle && rg.cursorSens == 2f && rg.nodes.get(7).type == Profile.BAG && rg.nodes.get(7).bagHold && rg.nodes.get(7).mode == Profile.MODE_HOLD && java.util.Arrays.equals(rg.toBytes(), g.toBytes()));
        byte[] b5 = g.toBytes().clone(); b5[52 + 7 * 18] = 6; check(Profile.fromBytes(b5) == null);   // 沒有第 6 種
        check(g.uses(0x2B).contains("按鍵（背包）") && g.uses(0x35).contains("按住顯示游標"));
    }
}
