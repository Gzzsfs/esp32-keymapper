package com.diy.keymapper;

import android.content.Context;
import android.content.SharedPreferences;

/**
 * 輪盤擬真風格、不規則滑動曲線、動態變速、斜向奔跑持續游走與延遲抬手設定。
 * 與網頁 CHY.html 及板端 NVS "keymap"/"joycfg" 的 10-byte 二進位格式 1:1 對齊（所有遊戲共用）。
 */
final class JoyConfig {
    static final int MIN_FW = 2026121907;
    static final int WIRE_LEN = 10;

    static final int JOY_CLASSIC = 0, JOY_CRISP = 1, JOY_NATURAL = 2, JOY_DEEP = 3;
    static final int CURVE_SPRING = 0, CURVE_BEZIER = 1, CURVE_SWAVE = 2, CURVE_SPIRAL = 3, CURVE_MIX = 4;

    static final String[] STYLE_LABELS = {"經典", "競技", "自然", "深度"};
    static final String[] CURVE_LABELS = {"生理弧", "貝塞爾", "S 擺線", "渦旋弧", "混合"};

    static final String[] STYLE_NOTES = {
        "經典 8 向分段圓弧與微動（舊版手感；下方亦可自由切換貝塞爾／S 擺線、動態變速、斜跑隨機與延遲抬手）。",
        "雙控點貝塞爾＋35% 動態變速，起步與急停最俐落（適度游走橢圓、無尖角折返）。",
        "預設推薦。混合不規則曲線＋62% 滑動動態變速＋游走圓心自由橢圓海（每圈不重疊）＋U 型掉頭無尖角，兼具真手軌跡與跟手操控。",
        "最大跨度游走圓心＋混合不規則手搓曲線＋85% 大幅忽快忽慢動態變速，指針軌跡變化最奔放。",
    };

    static final String[] CURVE_NOTES = {
        "指腹四階肌肉阻尼單弧，貼近拇指關節自然擺動。",
        "非對稱雙控點三階貝塞爾曲線，每次滑動隨機切換前拱、尾鉤或微反曲控點。",
        "三階貝塞爾疊加非整數頻率手搓諧波，滑動途中走出不規則 S 型波浪微擺。",
        "外甩螺旋膨脹＋末端迴旋收鉤，模擬快速甩指畫圈手感。",
        "每次起步、換向與延遲抬手滑動時，在四種不規則曲線間隨機切換組合。",
    };

    // [游走%, 偏角°, 不規則度%, 跟手速度%, 斜跑±°, 曲線算法, 速度隨機%]
    static final int[][] PRESETS = {
        {0, 0, 0, 70, 0, CURVE_SPRING, 0},
        {35, 6, 45, 82, 5, CURVE_BEZIER, 35},
        {70, 13, 72, 58, 10, CURVE_MIX, 62},
        {92, 18, 90, 44, 15, CURVE_MIX, 85},
    };

    int style = JOY_NATURAL;
    int roamPct = 70;
    int angleDeg = 13;
    int arcPct = 72;
    int speedPct = 58;
    int sprintJitter = 10;
    int holdMs = 0;
    int holdMem = 300;
    int curveAlgo = CURVE_MIX;
    int speedVar = 62;

    private static int clamp(int v, int lo, int hi) { return Math.max(lo, Math.min(hi, v)); }

    void sanitize() {
        style = clamp(style, 0, STYLE_LABELS.length - 1);
        roamPct = clamp(roamPct, 0, 100);
        angleDeg = clamp(angleDeg, 0, 25);
        arcPct = clamp(arcPct, 0, 100);
        speedPct = clamp(speedPct, 10, 100);
        sprintJitter = clamp(sprintJitter, 0, 30);
        if (holdMs != 0) holdMs = clamp(holdMs, 40, 2000);
        holdMem = clamp(holdMem, 40, 2000);
        if (curveAlgo < 0 || curveAlgo >= CURVE_LABELS.length) curveAlgo = CURVE_MIX;
        speedVar = clamp(speedVar, 0, 100);
    }

    void applyPreset(int newStyle) {
        int s = clamp(newStyle, 0, STYLE_LABELS.length - 1);
        int[] pr = PRESETS[s];
        int keepHold = holdMs;
        int keepSp = s == JOY_CLASSIC ? sprintJitter : pr[4];
        style = s;
        roamPct = pr[0];
        angleDeg = pr[1];
        arcPct = pr[2];
        speedPct = pr[3];
        sprintJitter = keepSp;
        holdMs = keepHold;
        curveAlgo = pr[5];
        speedVar = pr[6];
        sanitize();
    }

    boolean isCustom() {
        int[] pr = PRESETS[clamp(style, 0, STYLE_LABELS.length - 1)];
        return roamPct != pr[0] || angleDeg != pr[1] || arcPct != pr[2] || speedPct != pr[3]
                || (style > 0 && sprintJitter != pr[4]) || curveAlgo != pr[5] || speedVar != pr[6];
    }

    byte[] toBytes() {
        sanitize();
        return new byte[]{
            (byte) style,
            (byte) roamPct,
            (byte) angleDeg,
            (byte) arcPct,
            (byte) speedPct,
            (byte) sprintJitter,
            (byte) (holdMs & 0xFF),
            (byte) ((holdMs >> 8) & 0xFF),
            (byte) curveAlgo,
            (byte) speedVar,
        };
    }

    boolean applyBytes(byte[] d) {
        if (d == null || d.length < WIRE_LEN) return false;
        int st = d[0] & 0xFF;
        if (st >= STYLE_LABELS.length) return false;
        style = st;
        roamPct = d[1] & 0xFF;
        angleDeg = d[2] & 0xFF;
        arcPct = d[3] & 0xFF;
        speedPct = d[4] & 0xFF;
        sprintJitter = d[5] & 0xFF;
        holdMs = (d[6] & 0xFF) | ((d[7] & 0xFF) << 8);
        curveAlgo = d[8] & 0xFF;
        speedVar = d[9] & 0xFF;
        if (holdMs > 0) holdMem = clamp(holdMs, 40, 2000);
        sanitize();
        return true;
    }

    String summaryTitle() {
        return STYLE_LABELS[style] + " · " + CURVE_LABELS[curveAlgo] + (curveAlgo == CURVE_MIX ? "隨機曲線" : "曲線");
    }

    String summaryDetail() {
        String sp = sprintJitter > 0 ? "±" + sprintJitter + "°" : "固定";
        String hd = holdMs > 0 ? holdMs + "ms" : "關";
        String sv = speedVar > 0 ? speedVar + "%" : "固定";
        if (style == JOY_CLASSIC && curveAlgo == CURVE_SPRING)
            return "8 向分段弧 · 變速 " + sv + " · 斜跑 " + sp + " · 延遲抬手 " + hd;
        return "游走 " + roamPct + "% · 不規則 " + arcPct + "% · 變速 " + sv + " · 斜跑 " + sp;
    }

    static JoyConfig load(Context c) {
        SharedPreferences p = c.getSharedPreferences("joy", 0);
        JoyConfig j = new JoyConfig();
        j.style = p.getInt("style", JOY_NATURAL);
        int[] pr = PRESETS[clamp(j.style, 0, STYLE_LABELS.length - 1)];
        j.roamPct = p.getInt("roam", pr[0]);
        j.angleDeg = p.getInt("angle", pr[1]);
        j.arcPct = p.getInt("arc", pr[2]);
        j.speedPct = p.getInt("speed", pr[3]);
        j.sprintJitter = p.getInt("sprint", pr[4]);
        j.holdMs = p.getInt("hold", 0);
        j.holdMem = p.getInt("holdMem", 300);
        j.curveAlgo = p.getInt("curve", pr[5]);
        j.speedVar = p.getInt("speedVar", pr[6]);
        j.sanitize();
        return j;
    }

    void save(Context c, boolean dirty) {
        sanitize();
        if (holdMs > 0) holdMem = holdMs;
        c.getSharedPreferences("joy", 0).edit()
                .putInt("style", style)
                .putInt("roam", roamPct)
                .putInt("angle", angleDeg)
                .putInt("arc", arcPct)
                .putInt("speed", speedPct)
                .putInt("sprint", sprintJitter)
                .putInt("hold", holdMs)
                .putInt("holdMem", holdMem)
                .putInt("curve", curveAlgo)
                .putInt("speedVar", speedVar)
                .putBoolean("dirty", dirty)
                .apply();
    }

    static boolean isDirty(Context c) { return c.getSharedPreferences("joy", 0).getBoolean("dirty", false); }
    static void clearDirty(Context c) { c.getSharedPreferences("joy", 0).edit().putBoolean("dirty", false).apply(); }
}
