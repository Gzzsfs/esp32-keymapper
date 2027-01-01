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

    /** 和 tests/web_profile.js 的 fullSample 相同：該關的都關掉，數值全部不是預設 */
    static Profile fullSample(Profile p3) {
        Profile r = new Profile(); r.copyFrom(p3);
        r.joyOn = r.lookOn = r.sprintOn = false; r.joyCodes = new int[]{0x52, 0x50, 0x51, 0x4F};
        r.sprintSize = .09f; r.sprintReach = 4.2f; r.lookW = .21f; r.lookH = .33f;
        Profile.Node b = new Profile.Node(Profile.BAG, 0x2B, .3f, .25f); b.x2 = .75f; b.y2 = .1f; b.bagHold = true; b.stopRun = true;
        b.menuR = .31f; b.menuSens = 2.25f; b.holdMs = 700; b.repeatMs = 90; b.mode = Profile.MODE_REPEAT;
        r.nodes.add(b);
        for (int i = 0; i < r.nodes.size(); i++) r.nodes.get(i).size = .03f + i * .02f;
        return r;
    }

    /** 組合鍵，和 tests/web_profile.js 相同 */
    static void combo(Profile p3, String out) throws Exception {
        Profile r = Profile.fromBytes(p3.toBytes());
        r.nodes.get(1).combo = new int[]{0xE0}; r.nodes.get(4).combo = new int[]{0xF1, 0x14, 0xE1, 0x14, 0xF5, r.nodes.get(4).code};
        Profile.Node bag = new Profile.Node(Profile.BAG, 0x09, .3f, .3f), door = new Profile.Node(Profile.HOLD, 0x09, .6f, .6f);
        bag.x2 = .7f; bag.y2 = .2f; r.nodes.add(bag); r.nodes.add(door);
        check(r.uses(0x09).size() == 2);
        door.combo = new int[]{0xE0};
        check(r.hasCombo() && r.uses(0x09).size() == 1 && r.uses(door).size() == 1 && door.keyName().equals("左Ctrl+F") && bag.keyName().equals("F"));
        check(r.comboWarn(door).isEmpty() && Profile.comboNote(door).contains("先按住「左Ctrl」，再按「F」"));
        r.nodes.get(5).code = 0xE0; check(r.comboWarn(door).startsWith("「左Ctrl」自己也用於：")); r.nodes.get(5).code = 0xE1;
        byte[] b = r.toFull();
        java.nio.file.Files.write(java.nio.file.Paths.get(out), b);
        Profile g = Profile.fromBytes(b), c = new Profile(); c.copyFrom(r);
        check(b[2] == 4 && java.util.Arrays.equals(g.toFull(), b) && java.util.Arrays.equals(c.toFull(), b));
        check(java.util.Arrays.equals(g.nodes.get(4).combo, new int[]{0x14, 0xE1, 0xF1}) && g.nodes.get(7).combo.length == 0);
        c.nodes.get(8).combo[0] = 0xE4; check(door.combo[0] == 0xE0);                     // 複製出來的互不影響
        byte[] x = b.clone(); x[52 + 21] = 1; check(Profile.fromBytes(x) == null);
        x = b.clone(); x[52 + 18] = (byte) 0xF5; check(Profile.fromBytes(x) == null);
        Profile phone = new Profile(); check(phone.adopt(b) && phone.hasCombo());
    }

    /** 長短按和專用按鈕，和 tests/web_profile.js 相同 */
    static void press(Profile p3, String out) throws Exception {
        Profile r = Profile.fromBytes(p3.toBytes());
        Profile.Node bag = new Profile.Node(Profile.BAG, 0x09, .3f, .3f); bag.x2 = .7f; bag.y2 = .2f; bag.bagHold = true;
        r.nodes.add(bag);
        check(!r.hasPress() && r.pairOf(bag) == null);
        bag.press = Profile.SHORT; bag.split = 300; bag.role = 7;
        Profile.Node l = r.addPair(bag);
        check(l.press == Profile.LONG && l.split == 300 && r.pairOf(bag) == l && r.pairOf(l) == bag && r.uses(bag).size() == 1 && r.uses(l).size() == 1 && r.uses(0x09).size() == 2);
        l.holdMs = 500; r.setSplit(l, 183); check(bag.split == 180 && l.split == 180);
        Profile.Node c = new Profile.Node(Profile.HOLD, 0x09, .5f, .1f); c.combo = new int[]{0xE0}; c.press = Profile.LONG; c.split = 400; c.mode = Profile.MODE_REPEAT; r.nodes.add(c);
        check(r.splitOf(c) == 400 && r.splitOf(bag) == 180 && r.pairOf(c) == null);
        Profile.Node w = new Profile.Node(Profile.HOLD, 0xF5, .1f, .1f); w.press = Profile.SHORT; r.nodes.add(w);           // 滾輪、多功能鍵不能用
        Profile.Node m = new Profile.Node(Profile.MENU, 0x0B, .1f, .2f); m.press = Profile.LONG; r.nodes.add(m);
        check(w.press() == 0 && m.press() == 0);
        Profile.Node z = r.addRole(5, .9f, .9f); z.press = Profile.SHORT; z.mode = Profile.MODE_TAP_PRESS;
        check(z.code == 0x1D && z.stopRun && z.caption().equals("趴下・短按") && bag.caption().equals("互動・短按") && l.caption().equals("長按") && r.nodes.get(0).caption().isEmpty());
        check(r.pressNote(bag).contains("180 ms 以內放開") && r.pressNote(l).startsWith("按滿 180 ms"));
        byte[] b = r.toFull();
        java.nio.file.Files.write(java.nio.file.Paths.get(out), b);
        Profile g = Profile.fromBytes(b), k = new Profile(); k.copyFrom(r);
        check(b[2] == 5 && "長短按".equals(r.needsNew()) && java.util.Arrays.equals(g.toFull(), b) && java.util.Arrays.equals(k.toFull(), b));
        check(g.nodes.get(7).press == Profile.SHORT && g.nodes.get(7).bagHold && g.nodes.get(7).role == 7 && g.nodes.get(8).split == 180 && g.nodes.get(8).holdMs == 500 && g.nodes.get(12).role == 5);
        byte[] x = b.clone(); x[52 + 7 * 22 + 10] = 96; check(Profile.fromBytes(x) == null);
        x = b.clone(); x[52 + 7 * 22 + 16] = (byte) 200; check(Profile.fromBytes(x).nodes.get(7).role == 0);
        Profile phone = new Profile(); check(phone.adopt(b) && phone.hasPress());
        // 只標用途：寫版本 3，舊固件讀得懂
        Profile d = Profile.defaults("d"); check(d.toBytes()[2] == 2);
        Profile.Node f = d.addRole(1, .5f, .5f); check(d.nodes.size() == 5 && f == d.nodes.get(0) && f.role == 1 && d.toBytes()[2] == 3 && d.needsNew() == null);
        check(Profile.fromBytes(d.toBytes()).nodes.get(0).roleName().equals("開火"));
        check(d.addRole(1, .5f, .5f).code == 0 && d.nodes.size() == 6);                    // 左鍵已經標過：新的先不綁
        check(d.addRole(8, .5f, .5f).type == Profile.BAG);
        StringBuilder s = new StringBuilder();
        for (int i = 1; i < Profile.ROLES.length; i++) { Profile.Role o = Profile.ROLES[i]; s.append(i).append(o.name).append(',').append(o.code).append(',').append(o.type).append(',').append(o.stopRun ? 1 : 0).append(';'); }
        java.nio.file.Files.write(java.nio.file.Paths.get(out + ".roles"), s.toString().getBytes("UTF-8"));
    }

    public static void main(String[] a) throws Exception {
        Profile p = Profile.defaults("t");
        check(p.lookMode == 0);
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
        // 編輯資料：全部原樣還原；沒有接的照舊讀；adopt 有接就整份照板子的，沒有才保留手機的大小
        Profile f6 = fullSample(p3), g6 = Profile.fromBytes(f6.toFull());
        java.nio.file.Files.write(java.nio.file.Paths.get(a[6]), f6.toFull());
        check(Profile.hasView(f6.toFull()) && !Profile.hasView(f6.toBytes()) && java.util.Arrays.equals(g6.toFull(), f6.toFull()));
        check(!g6.joyOn && !g6.lookOn && g6.joyRangeOn && g6.joyCodes[0] == 0x52 && Math.abs(g6.sprintSize - .09f) < 1e-4 && g6.sprintReach == 4.2f);
        check(Math.abs(g6.lookW - .21f) < 1e-4 && g6.nodes.get(1).holdMs == 300 && g6.nodes.get(7).menuSens == 2.25f && Math.abs(g6.nodes.get(7).size - .17f) < 1e-4);
        for (Profile r : new Profile[]{p, q, Profile.defaults("d"), p3, q3})
            check(java.util.Arrays.equals(Profile.fromBytes(r.toFull()).toFull(), r.toFull()));
        Profile old6 = Profile.defaults("留著"); old6.toggleCode = 0x29; old6.nodes.get(0).size = .2f;
        check(old6.adopt(Profile.defaults("x").toBytes()) && old6.nodes.get(0).size == .2f);
        check(old6.adopt(f6.toFull()) && old6.name.equals("留著") && old6.toggleCode == 0x29 && Math.abs(old6.nodes.get(0).size - .03f) < 1e-4 && old6.joyCodes[0] == 0x52);
        check(Profile.fromBytes(java.util.Arrays.copyOf(f6.toFull(), f6.toFull().length - 1)) == null);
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
        // 備份檔：APP 和網頁存的都讀得回，別的檔案（空的、太大、截斷）不收
        byte[] file = f6.toFull();
        Profile back = Profile.fromBackup(new java.io.ByteArrayInputStream(file));
        check(back != null && java.util.Arrays.equals(back.toFull(), file) && Profile.fromBackup(new java.io.ByteArrayInputStream(f6.toBytes())) != null);
        for (int len : new int[]{0, 20, file.length - 1, 4096, 90000}) check(Profile.fromBackup(new java.io.ByteArrayInputStream(java.util.Arrays.copyOf(file, len))) == null);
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
        Profile.Node bag = new Profile.Node(Profile.BAG, 0x2B, .3f, .25f); bag.x2 = .75f; bag.y2 = .1f; bag.bagHold = true; bag.stopRun = true; g.nodes.add(bag);
        check(g.hasBag() && (g.toBytes()[42] & 255) == 0xC3 && g.toBytes()[2] == 3);
        java.nio.file.Files.write(java.nio.file.Paths.get(a[4]), g.toBytes());
        Profile rg = Profile.fromBytes(g.toBytes());
        check(rg.cursorHold && rg.sprintToggle && rg.cursorSens == 2f && rg.nodes.get(7).type == Profile.BAG && rg.nodes.get(7).bagHold && rg.nodes.get(7).stopRun && !rg.nodes.get(0).stopRun && rg.nodes.get(7).mode == Profile.MODE_HOLD && java.util.Arrays.equals(rg.toBytes(), g.toBytes()));
        byte[] b5 = g.toBytes().clone(); b5[52 + 7 * 18] = 6; check(Profile.fromBytes(b5) == null);   // 沒有第 6 種
        check(g.uses(0x2B).contains("按鍵（背包）") && g.uses(0x35).contains("按住顯示游標"));
        combo(p3, a[7]);
        press(p3, a[8]);
        hand(a[5]);
    }

    // ------------------------------------------------------------ 輪盤手勢：模擬手指，檢查分析結果，寫給 test_profile.c 讀

    static float minJerk(float u) { u = Math.max(0, Math.min(1, u)); return u * u * u * (10 - 15 * u + 6 * u * u); }

    /** 推出：按下後停 40 ms，用 ms 毫秒推到 deg 方向，側向 bow，按住 hold 毫秒（半徑 0.01、週期 600 ms 的小圓漂移）。 */
    static Hand.Take push(float deg, float ms, float bow, float hold, float sx, float sy) {
        Hand.Take k = new Hand.Take();
        k.type = Hand.PUSH; k.to = deg;
        float[] d = Hand.dirVec(deg);
        float ex = d[0] - sx, ey = d[1] - sy;
        for (float t = 0; t <= 40 + ms + hold; t += 7) {
            float u = (t - 40) / ms, s = minJerk(u), side = u > 0 && u < 1 ? (float) Math.sin(Math.PI * u) * bow : 0;
            float x = sx + s * ex - side * ey, y = sy + s * ey + side * ex;
            if (u >= 1) { double w = (t - 40 - ms) / 600.0 * Math.PI * 2; x += .01f * (float) Math.cos(w) - .01f; y += .01f * (float) Math.sin(w); }
            k.add(t, x, y);
        }
        return k;
    }

    /** 轉向：在 from 按住 600 ms（500 ms 時切換），沿輪盤圓弧 ms 毫秒滑到 to，再按住 400 ms。 */
    static Hand.Take turn(float from, float to, float ms) {
        Hand.Take k = new Hand.Take();
        k.type = Hand.TURN; k.from = from; k.to = to; k.switchMs = 500;
        for (float t = 0; t <= 560 + ms + 400; t += 7) {
            float u = (t - 560) / ms, deg = from + (to - from) * minJerk(u);
            float[] d = Hand.dirVec(deg);
            k.add(t, d[0], d[1]);
        }
        return k;
    }

    static void hand(String out) {
        Hand.Result r = Hand.analyze(push(90, 150, .08f, 400, .03f, -.02f));
        check(r.stroke != null && r.stroke.ms >= 140 && r.stroke.ms <= 170 && r.stroke.type == Hand.PUSH);   // 真實 150 ms；頭尾速度不到最快 3% 的不算，平滑讓兩頭各寬約 4 ms
        check(Math.abs(r.stroke.along[7] - minJerk(.5f)) < .06f && Math.abs(r.stroke.bow() - .08f) < .02f);
        check(r.stroke.along[15] == 1 && r.stroke.side[15] == 0 && Math.abs(r.stroke.peak() - .5f) < .1f);
        check(r.driftR > .005f && r.driftR < .03f && r.driftMs > 80 && r.driftMs < 3000);
        check(Math.abs(Math.toDegrees(r.stroke.dir) - 90) < 5);
        Hand.Take far = push(0, 150, 0, 400, 0, 0);                                         // 推出圈外 1.35 個半徑：照實記下行程
        for (int i = 0; i < far.n; i++) { far.x[i] *= 1.35f; far.y[i] *= 1.35f; }
        Hand.Result fr = Hand.analyze(far);
        check(fr.stroke != null && Math.abs(fr.stroke.dist - 1.35f) < .03f);
        // 不合法的採樣
        check(Hand.analyze(push(90, 150, 0, 400, .8f, 0)).stroke == null);                 // 不是從中心開始
        check(Hand.analyze(push(90, 150, 0, 100, 0, 0)).stroke == null);                   // 沒有按住
        check(Hand.analyze(push(90, 1500, 0, 400, 0, 0)).stroke == null);                  // 太慢
        Hand.Take wrong = push(90, 150, 0, 400, 0, 0); wrong.to = 180;
        check(Hand.analyze(wrong).stroke == null);                                          // 方向不對
        Hand.Result tr = Hand.analyze(turn(0, 90, 180));
        check(tr.stroke != null && tr.stroke.type == Hand.TURN && tr.stroke.ms >= 165 && tr.stroke.ms <= 205);
        check(tr.stroke.side[7] > .12f && Math.abs(tr.stroke.dist - 1.414f) < .05f);        // 沿圓弧：往外凸約 0.2 弦長
        Hand.Result tl = Hand.analyze(turn(0, -90, 180));
        check(tl.stroke != null && tl.stroke.side[7] > .12f);                               // 反方向也是往外為正
        Hand.Take early = turn(0, 90, 180); early.switchMs = -1;
        check(Hand.analyze(early).stroke == null);
        // 完整 30 次
        java.util.List<Hand.Result> all = new java.util.ArrayList<>();
        for (int i = 0; i < Hand.N_PUSH; i++) all.add(Hand.analyze(push((i % 8) * 45, 120 + i * 4, (i % 3 - 1) * .06f, 400, 0, 0)));
        for (int[] t : Hand.TURNS) all.add(Hand.analyze(turn(t[0], t[1], 200)));
        for (Hand.Result x : all) check(x.stroke != null);
        Hand h = Hand.build(all, 0x13572468);
        check(h.strokes.size() == 30 && h.count(Hand.PUSH) == 15 && h.count(Hand.TURN) == 15 && h.id == 0x13572468);
        check(h.pushMs == Hand.PUSH_MS && h.turnMs == Hand.TURN_MS);
        // 方向另外存：讀回後和錄的一樣；沒有或壞掉時轉向挑弦長相符的
        Hand pa = Hand.fromBytes(h.toBytes()); pa.setPaths(h.paths());
        check(pa.paths().equals(h.paths()) && pa.strokes.get(15).to == Hand.TURNS[0][1]);
        for (String bad : new String[]{null, "", "1,2", h.paths().replace(":", "x")}) {
            Hand q = Hand.fromBytes(h.toBytes()); q.setPaths(bad);
            for (Hand.Stroke s : q.strokes) if (s.type == Hand.TURN) { float[] e = s.ends(); check(Math.abs(Math.hypot(e[2] - e[0], e[3] - e[1]) - s.dist) < .1f); }
        }
        int was = pa.id; pa.touch(); check(pa.id != was && pa.id != 0);
        Hand sp = Hand.fromBytes(h.toBytes()); sp.speed(400); check(sp.pushMs == Hand.SPEED_MAX && Hand.fromBytes(sp.toBytes()).turnMs == Math.round(Hand.SPEED_MAX * .78f));
        byte[] hb = h.toBytes();
        check(hb.length == Hand.HEADER + 30 * Hand.STROKE && java.util.Arrays.equals(Hand.fromBytes(hb).toBytes(), hb));
        check(!Float.isNaN(h.strokes.get(0).dir) && h.strokes.get(0).ms == Math.round(Math.round(h.strokes.get(0).ms / 4f) * 4f));
        check(Hand.fromBytes(java.util.Arrays.copyOf(hb, hb.length - 1)) == null);
        // 板子的播放（Hand.play 和 mapper.c 的 hand_at 相同）：起點、終點
        Hand.Stroke s0 = h.strokes.get(0);
        float[] e0 = Hand.play(s0, h.strokes.get(1), .3f, 1, 0, 0, 0, -1, 1), b0 = Hand.play(s0, s0, 0, 1, 0, 0, 0, -1, 0);
        check(Math.abs(e0[0]) < 1e-5f && Math.abs(e0[1] + 1) < 1e-5f && b0[0] == 0 && b0[1] == 0);
        try { java.nio.file.Files.write(java.nio.file.Paths.get(out), hb); } catch (java.io.IOException e) { throw new RuntimeException(e); }
    }
}
