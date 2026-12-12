package com.diy.keymapper;

import android.app.Activity;
import android.content.Context;
import android.graphics.*;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Random;

/**
 * 輪盤手勢採樣頁：照目前遊戲的輪盤位置畫出輪盤，請使用者推 30 次（15 次推出、15 次轉向），
 * 分析成手勢模型（{@link Hand}）存起來並寫入 S3-B。全螢幕橫放，整頁自己畫。
 */
public final class HandActivity extends Activity implements UsbLink.Listener {
    private HandView view;
    private UsbLink usb;
    private final Handler h = new Handler(Looper.getMainLooper());
    private final Runnable tick = new Runnable() {
        @Override public void run() { usb.poll(); h.postDelayed(this, 1000); }
    };

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        usb = UsbLink.get(this);
        WindowManager.LayoutParams lp = getWindow().getAttributes();
        if (android.os.Build.VERSION.SDK_INT >= 28) lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        getWindow().setAttributes(lp);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        Profile p = Store.get(this).current();
        view = new HandView(this, usb, p, b == null && getIntent().getBooleanExtra("record", false));
        setContentView(view);
    }

    @Override protected void onResume() { super.onResume(); usb.add(this); usb.connect(true); h.post(tick); immersive(); }
    @Override protected void onPause() { h.removeCallbacksAndMessages(null); usb.remove(this); super.onPause(); }
    @Override public void onWindowFocusChanged(boolean f) { super.onWindowFocusChanged(f); if (f) immersive(); }
    @Override public void onStatus() { view.invalidate(); }
    @Override public void onHandResult(int r) { view.written(r); }
    @Override public void onBackPressed() { if (!view.back()) super.onBackPressed(); }

    @SuppressWarnings("deprecation")
    private void immersive() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }

    // ================================================================ 畫面

    static final class HandView extends View {
        private static final int INTRO = 0, RECORD = 1, SUMMARY = 2;
        private static final int ACCENT = 0xFF3291FF, CYAN = 0xFF5AD8FF, GOOD = 0xFF30D158, WARN = 0xFFFFB340, BAD = 0xFFFF6B6B;
        private static final int WHITE = 0xFFFFFFFF, SUB = 0xB3FFFFFF, TER = 0x73FFFFFF;
        private static final long HOLD_TURN_MS = 450, READY_MS = 320;

        private final UsbLink usb;
        private final float dp, sp;
        private final float jx, jy, jr;            // 遊戲輪盤的位置、大小（畫面比例）
        private final int gameH;                   // 鍵位的設定畫面高度，用來把漂移換成像素
        private final Random rnd = new Random();
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final TextPaint tp = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();
        private final Typeface bold = Typeface.create("sans-serif", Typeface.BOLD), medium = Typeface.create("sans-serif-medium", Typeface.NORMAL);

        private int state;
        private long stateAt;                      // 進入這個狀態的時間（入場動畫）

        // 錄製
        private final List<int[]> tasks = new ArrayList<>();          // {類型, 從（度）, 到（度）}
        private final List<Hand.Result> results = new ArrayList<>();
        private final List<Hand.Take> ghosts = new ArrayList<>();      // 已收下的軌跡，淡淡畫在輪盤上
        private Hand.Take cur;
        private int pointer = -1;
        private long downAt, nearSince, glideAt;
        /** 這次已經震到哪一步：1 = 轉向的第一個圓點、2 = 目標圓點、3 = 完成。同一步只震一次（手指在邊界抖動不會一直震）。 */
        private int buzz;
        private boolean switched;
        private Hand.Result last;                  // 上一次收下的，面板上顯示它的數字
        private String chip;
        private int chipColor;
        private long chipAt, burstAt = -10000, shakeAt = -10000;
        private float burstX, burstY;

        // 總結
        private Hand hand;
        private int writing = -2;                  // -2 沒寫，-1 寫入中，0 格式錯誤，1 成功，2 已套用但存檔失敗
        private boolean demo;
        private final List<float[]> plays = new ArrayList<>();         // 試播：{開始時間, 長度 ms, a, b, w, 方向弧度}

        private final List<Btn> buttons = new ArrayList<>();
        private final RectF slider = new RectF(), track = new RectF();   // 播放速度滑桿：可按的範圍、軌道
        private boolean sliding;
        private Btn pressed;

        private static final class Btn {
            final RectF r = new RectF();
            String label;
            int style;                             // 0 玻璃，1 主色，2 文字
            Runnable act;
            boolean visible;
        }

        HandView(Context c, UsbLink usb, Profile prof, boolean record) {
            super(c);
            this.usb = usb;
            dp = c.getResources().getDisplayMetrics().density;
            sp = c.getResources().getDisplayMetrics().scaledDensity;
            boolean joy = prof != null && prof.joyOn;
            jx = joy ? prof.joyX : .17f; jy = joy ? prof.joyY : .72f; jr = joy ? prof.joyR : .14f;
            gameH = prof != null ? Math.min(prof.screenW, prof.screenH) : 1080;
            setBackgroundColor(0xFF05070D);
            hand = Store.loadHand(c);
            go(hand == null ? INTRO : record ? RECORD : SUMMARY);
        }

        // ------------------------------------------------------------ 狀態

        private void go(int s) {
            state = s;
            stateAt = SystemClock.uptimeMillis();
            demo = false;
            plays.clear();
            if (s == RECORD) plan();
            invalidate();
        }

        /** 30 次的順序：推出打亂（同一方向不連續），轉向也打亂、排在最後。 */
        private void plan() {
            tasks.clear(); results.clear(); ghosts.clear(); last = null; chip = null; switched = false; nearSince = 0; cur = null; buzz = 0;
            List<Integer> dirs = new ArrayList<>(), extra = new ArrayList<>();
            for (int d = 0; d < 8; d++) { dirs.add(d * 45); extra.add(d * 45); }
            Collections.shuffle(extra, rnd);
            dirs.addAll(extra.subList(0, Hand.N_PUSH - 8));
            do Collections.shuffle(dirs, rnd); while (repeats(dirs));
            for (int d : dirs) tasks.add(new int[]{Hand.PUSH, 0, d > 180 ? d - 360 : d});
            List<int[]> turns = new ArrayList<>();
            for (int[] t : Hand.TURNS) turns.add(new int[]{Hand.TURN, t[0], t[1]});
            Collections.shuffle(turns, rnd);
            tasks.addAll(turns);
        }

        private static boolean repeats(List<Integer> d) { for (int i = 1; i < d.size(); i++) if (d.get(i).equals(d.get(i - 1))) return true; return false; }

        boolean back() {
            if (state == RECORD) { go(hand != null ? SUMMARY : INTRO); return true; }
            return false;
        }

        void written(int r) {
            writing = r;
            if (r == 1) haptic(true);
            invalidate();
        }

        private void finishRecording() {
            hand = Hand.build(results, rnd.nextInt());
            Store.saveHand(getContext(), hand);
            writing = -2;
            if (usb.handSupported()) { usb.sendHand(hand); writing = -1; }
            go(SUMMARY);
            haptic(true);
        }

        // ------------------------------------------------------------ 幾何

        private float ringR() { return Math.max(48 * dp, jr * getHeight()); }
        private float ringX() { float r = ringR(); return clamp(jx * getWidth(), r + 36 * dp, getWidth() * .5f); }
        private float ringY() { float r = ringR(); return clamp(jy * getHeight(), r + 36 * dp, getHeight() - r - 36 * dp); }
        private RectF panel() {
            float l = Math.max(ringX() + ringR() + 56 * dp, getWidth() * .52f), r = getWidth() - 28 * dp;
            if (r - l < 300 * dp) l = r - 300 * dp;
            float hgt = Math.min(getHeight() - 56 * dp, 340 * dp), t = (getHeight() - hgt) / 2;
            return new RectF(l, t, r, t + hgt);
        }

        private int[] task() { return results.size() < tasks.size() ? tasks.get(results.size()) : null; }

        /** 目標圓點現在的方向（度）。轉向時切換後沿圓弧滑過去。 */
        private float orbDeg(long now) {
            int[] t = task();
            if (t == null) return 0;
            if (t[0] == Hand.PUSH) return t[2];
            if (!switched) return t[1];
            float k = ease(Math.min(1, (now - glideAt) / 280f));
            return t[1] + (t[2] - t[1]) * k;
        }

        private float[] lastPoint() { return cur == null || cur.n == 0 ? null : new float[]{cur.x[cur.n - 1], cur.y[cur.n - 1]}; }

        private static boolean nearDir(float[] q, float deg) {
            if (q == null || Math.hypot(q[0], q[1]) < .6f) return false;
            float[] w = Hand.dirVec(deg);
            double a = Math.toDegrees(Math.atan2(q[0] * w[1] - q[1] * w[0], q[0] * w[0] + q[1] * w[1]));
            return Math.abs(a) <= 25;
        }

        // ------------------------------------------------------------ 觸控

        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (state == SUMMARY && (sliding || (a == MotionEvent.ACTION_DOWN && slider.contains(e.getX(), e.getY())))) {
                float v = clamp((e.getX() - track.left) / Math.max(1, track.width()), 0, 1);
                int push = Math.round(Hand.SPEED_MIN + v * (Hand.SPEED_MAX - Hand.SPEED_MIN));
                push = Math.round(push / 5f) * 5;
                if (push != hand.pushMs) { hand.speed(push); Ui.tick(this); }
                sliding = a != MotionEvent.ACTION_UP && a != MotionEvent.ACTION_CANCEL;
                if (!sliding) {
                    hand.touch();
                    Store.saveHand(getContext(), hand);
                    if (usb.handSupported()) { usb.sendHand(hand); writing = -1; }
                }
                invalidate();
                return true;
            }
            if (a == MotionEvent.ACTION_DOWN) {
                for (Btn b : buttons) if (b.visible && b.r.contains(e.getX(), e.getY())) { pressed = b; invalidate(); return true; }
                pressed = null;
                if (state == RECORD && task() != null && !panel().contains(e.getX(), e.getY())) {
                    cur = new Hand.Take();
                    int[] t = task();
                    cur.type = t[0]; cur.from = t[1]; cur.to = t[2];
                    pointer = e.getPointerId(0);
                    downAt = e.getEventTime();
                    switched = false; nearSince = 0; buzz = 0;
                    addPoint(e, 0, -1);
                }
                return true;
            }
            if (pressed != null) {
                if (a == MotionEvent.ACTION_UP) {
                    Btn b = pressed;
                    pressed = null;
                    if (b.r.contains(e.getX(), e.getY())) { Ui.tick(this); b.act.run(); }
                    invalidate();
                } else if (a == MotionEvent.ACTION_CANCEL) { pressed = null; invalidate(); }
                return true;
            }
            if (cur == null) return true;
            int i = e.findPointerIndex(pointer);
            if (a == MotionEvent.ACTION_MOVE && i >= 0) {
                for (int hst = 0; hst < e.getHistorySize(); hst++) addPoint(e, i, hst);
                addPoint(e, i, -1);
            } else if (a == MotionEvent.ACTION_UP || (a == MotionEvent.ACTION_POINTER_UP && e.getPointerId(e.getActionIndex()) == pointer)) {
                if (i >= 0) addPoint(e, i, -1);
                done();
            } else if (a == MotionEvent.ACTION_CANCEL) {
                cur = null; switched = false; nearSince = 0;
            }
            invalidate();
            return true;
        }

        private void addPoint(MotionEvent e, int i, int hst) {
            float x = hst < 0 ? e.getX(i) : e.getHistoricalX(i, hst), y = hst < 0 ? e.getY(i) : e.getHistoricalY(i, hst);
            long t = hst < 0 ? e.getEventTime() : e.getHistoricalEventTime(hst);
            float r = ringR();
            cur.add(t - downAt, (x - ringX()) / r, (y - ringY()) / r);
        }

        private void done() {
            Hand.Take k = cur;
            cur = null;
            pointer = -1;
            switched = false;                      // 下一次的圓點從第一個方向開始（之前沒清，轉向時圓點會先畫在上一次的終點）
            nearSince = 0;
            buzz = 0;
            Hand.Result r = Hand.analyze(k);
            if (r.stroke == null) {
                say(r.problem, BAD);
                shakeAt = SystemClock.uptimeMillis();
                haptic(false);
                return;
            }
            float[] end = Hand.dirVec(k.to);
            burstX = ringX() + end[0] * ringR(); burstY = ringY() + end[1] * ringR();
            burstAt = SystemClock.uptimeMillis();
            results.add(r); ghosts.add(k); last = r;
            haptic(true);
            if (results.size() == tasks.size()) { finishRecording(); return; }
            int[] next = task();
            if (next[0] == Hand.TURN && tasks.get(results.size() - 1)[0] == Hand.PUSH) say("推出完成！接下來 " + Hand.TURNS.length + " 次是轉向", GOOD);
            else say(praise(), GOOD);
        }

        private String praise() { String[] s = {"很好", "收到", "漂亮", "不錯", "好"}; return "✓ " + s[rnd.nextInt(s.length)]; }

        private void say(String s, int color) { chip = s; chipColor = color; chipAt = SystemClock.uptimeMillis(); }

        private void haptic(boolean ok) {
            if (ok) return;                        // 成功的重震在圓點變綠時就震過了
            if (android.os.Build.VERSION.SDK_INT >= 30) performHapticFeedback(HapticFeedbackConstants.REJECT);
            else performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
        }

        /** 震動：輕 = 手指推到圓點，重 = 這次完成（圓點變綠，可以放開）。用馬達直接震，系統關掉觸感回饋也會震。 */
        private void vibrate(boolean heavy) {
            android.os.Vibrator v = getContext().getSystemService(android.os.Vibrator.class);
            if (v == null || !v.hasVibrator()) { performHapticFeedback(heavy ? HapticFeedbackConstants.LONG_PRESS : HapticFeedbackConstants.CLOCK_TICK); return; }
            if (android.os.Build.VERSION.SDK_INT >= 29)
                v.vibrate(android.os.VibrationEffect.createPredefined(heavy ? android.os.VibrationEffect.EFFECT_HEAVY_CLICK : android.os.VibrationEffect.EFFECT_TICK));
            else v.vibrate(android.os.VibrationEffect.createOneShot(heavy ? 45 : 12, heavy ? 255 : 90));
        }

        // ------------------------------------------------------------ 繪製

        @Override protected void onDraw(Canvas c) {
            long now = SystemClock.uptimeMillis();
            for (Btn b : buttons) b.visible = false;
            background(c);
            if (state == SUMMARY) summary(c, now); else record(c, now);
            if (chip != null && now - chipAt < 2200) drawChip(c, now);
            if (state != SUMMARY || demo || writing == -1 || now - stateAt < 900) postInvalidateOnAnimation();
            else if (now - chipAt < 2300) postInvalidateOnAnimation();
        }

        private void background(Canvas c) {
            float w = getWidth(), h = getHeight();
            p.setShader(new LinearGradient(0, 0, 0, h, 0xFF0B1224, 0xFF04060C, Shader.TileMode.CLAMP));
            c.drawRect(0, 0, w, h, p);
            p.setShader(null);
            p.setColor(0x0FFFFFFF);
            float g = 28 * dp;
            for (float x = g / 2; x < w; x += g) for (float y = g / 2; y < h; y += g) c.drawCircle(x, y, .9f * dp, p);
        }

        // ---------------- 錄製（說明和錄製共用輪盤）

        private void record(Canvas c, long now) {
            float cx = ringX(), cy = ringY(), r = ringR();
            float shake = now - shakeAt < 380 ? (float) (Math.sin((now - shakeAt) / 380.0 * Math.PI * 6) * 7 * dp * (1 - (now - shakeAt) / 380f)) : 0;
            c.save();
            c.translate(shake, 0);
            p.setShader(new RadialGradient(cx, cy, r * 2.4f, 0x333291FF, 0x003291FF, Shader.TileMode.CLAMP));
            c.drawCircle(cx, cy, r * 2.4f, p);
            p.setShader(null);
            ring(c, cx, cy, r, 1);

            // 收下的軌跡：淡淡的
            p.setStyle(Paint.Style.STROKE); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND);
            for (int i = 0; i < ghosts.size(); i++) {
                Hand.Take k = ghosts.get(i);
                path.reset();
                for (int q = 0; q < k.n; q++) { float x = cx + k.x[q] * r, y = cy + k.y[q] * r; if (q == 0) path.moveTo(x, y); else path.lineTo(x, y); }
                p.setStrokeWidth(1.4f * dp);
                p.setColor(i == ghosts.size() - 1 ? 0x553291FF : 0x223291FF);
                c.drawPath(path, p);
            }
            p.setStyle(Paint.Style.FILL);

            if (state == INTRO) {
                demoStroke(c, cx, cy, r, now);
                c.restore();
                intro(c, now);
                return;
            }

            int[] t = task();
            if (t != null) {
                float[] q = lastPoint();
                boolean holding = cur != null;
                // 轉向：在第一個圓點按住一陣子後圓點滑走
                if (holding && t[0] == Hand.TURN && !switched) {
                    if (nearDir(q, t[1])) {
                        if (buzz < 1) { buzz = 1; vibrate(false); }
                        if (nearSince == 0) nearSince = now;
                        if (now - nearSince >= HOLD_TURN_MS) { switched = true; glideAt = now; cur.switchMs = now - downAt; nearSince = 0; }
                    } else nearSince = 0;
                }
                boolean ready = false;
                if (holding && (t[0] == Hand.PUSH || switched) && nearDir(q, t[2])) {
                    if (nearSince == 0) nearSince = now;
                    if (buzz < 2) { buzz = 2; vibrate(false); }
                    ready = now - nearSince >= READY_MS;
                    if (ready && buzz < 3) { buzz = 3; vibrate(true); }
                } else if (t[0] == Hand.PUSH || switched) nearSince = 0;
                float deg = orbDeg(now);
                float[] v = Hand.dirVec(deg);
                float ox = cx + v[0] * r, oy = cy + v[1] * r;
                if (!holding) dashed(c, cx, cy, ox, oy);
                if (t[0] == Hand.TURN && !switched) {           // 預告第二個方向
                    float[] v2 = Hand.dirVec(t[2]);
                    p.setColor(0x40FFFFFF);
                    c.drawCircle(cx + v2[0] * r, cy + v2[1] * r, 5 * dp, p);
                    arcHint(c, cx, cy, r, t[1], t[2]);
                }
                orb(c, ox, oy, now, ready);
            }
            if (cur != null) trace(c, cur, cx, cy, r);
            burst(c, now);
            c.restore();
            panelRecord(c, now);
        }

        private void ring(Canvas c, float cx, float cy, float r, float alpha) {
            p.setColor(argb(.05f * alpha, WHITE));
            c.drawCircle(cx, cy, r, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(1.5f * dp);
            p.setColor(argb(.28f * alpha, WHITE));
            c.drawCircle(cx, cy, r, p);
            p.setStrokeWidth(1 * dp);
            p.setColor(argb(.10f * alpha, WHITE));
            c.drawCircle(cx, cy, r * .5f, p);
            p.setStyle(Paint.Style.FILL);
            for (int d = 0; d < 360; d += 45) {
                float[] v = Hand.dirVec(d);
                p.setColor(argb(.35f * alpha, WHITE));
                c.drawCircle(cx + v[0] * r, cy + v[1] * r, 2 * dp, p);
            }
            p.setColor(argb(.55f * alpha, WHITE));
            c.drawCircle(cx, cy, 3 * dp, p);
        }

        private void dashed(Canvas c, float x0, float y0, float x1, float y1) {
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(1.5f * dp);
            p.setColor(0x403291FF);
            p.setPathEffect(new DashPathEffect(new float[]{4 * dp, 6 * dp}, 0));
            c.drawLine(x0, y0, x1, y1, p);
            p.setPathEffect(null);
            p.setStyle(Paint.Style.FILL);
        }

        private void arcHint(Canvas c, float cx, float cy, float r, float from, float to) {
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(2 * dp);
            p.setColor(0x33FFFFFF);
            p.setPathEffect(new DashPathEffect(new float[]{3 * dp, 5 * dp}, 0));
            RectF o = new RectF(cx - r, cy - r, cx + r, cy + r);
            c.drawArc(o, from - 90, to - from, false, p);
            p.setPathEffect(null);
            p.setStyle(Paint.Style.FILL);
        }

        private void orb(Canvas c, float x, float y, long now, boolean ready) {
            float pulse = (now % 1300) / 1300f, base = 13 * dp;
            int col = ready ? GOOD : ACCENT;
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(2 * dp);
            p.setColor(argb(.6f * (1 - pulse), col));
            c.drawCircle(x, y, base + pulse * 22 * dp, p);
            p.setStyle(Paint.Style.FILL);
            p.setShader(new RadialGradient(x, y, base * 2.6f, argb(.45f, col), argb(0, col), Shader.TileMode.CLAMP));
            c.drawCircle(x, y, base * 2.6f, p);
            p.setShader(new RadialGradient(x - base * .3f, y - base * .3f, base * 1.2f, 0xFFFFFFFF, col, Shader.TileMode.CLAMP));
            c.drawCircle(x, y, base, p);
            p.setShader(null);
            if (ready) {
                p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(2.4f * dp); p.setColor(WHITE);
                path.reset(); path.moveTo(x - 5 * dp, y); path.lineTo(x - 1.5f * dp, y + 3.5f * dp); path.lineTo(x + 5.5f * dp, y - 4 * dp);
                c.drawPath(path, p);
                p.setStyle(Paint.Style.FILL);
            }
        }

        /** 手指的軌跡：三層線疊出光暈，顏色從青色漸到主色。 */
        private void trace(Canvas c, Hand.Take k, float cx, float cy, float r) {
            if (k.n == 0) return;
            path.reset();
            for (int q = 0; q < k.n; q++) { float x = cx + k.x[q] * r, y = cy + k.y[q] * r; if (q == 0) path.moveTo(x, y); else path.lineTo(x, y); }
            float x0 = cx + k.x[0] * r, y0 = cy + k.y[0] * r, x1 = cx + k.x[k.n - 1] * r, y1 = cy + k.y[k.n - 1] * r;
            p.setStyle(Paint.Style.STROKE); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND);
            float[] widths = {14, 7, 2.6f}; float[] alphas = {.12f, .25f, 1};
            for (int i = 0; i < 3; i++) {
                p.setStrokeWidth(widths[i] * dp);
                p.setShader(new LinearGradient(x0, y0, x1 + .1f, y1 + .1f, argb(alphas[i], CYAN), argb(alphas[i], ACCENT), Shader.TileMode.CLAMP));
                c.drawPath(path, p);
            }
            p.setShader(null);
            p.setStyle(Paint.Style.FILL);
            p.setColor(argb(.25f, WHITE)); c.drawCircle(x1, y1, 16 * dp, p);
            p.setColor(WHITE); c.drawCircle(x1, y1, 5 * dp, p);
        }

        private void burst(Canvas c, long now) {
            float k = (now - burstAt) / 520f;
            if (k < 0 || k > 1) return;
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(3 * dp * (1 - k));
            p.setColor(argb(1 - k, GOOD));
            c.drawCircle(burstX, burstY, 14 * dp + ease(k) * 46 * dp, p);
            p.setStyle(Paint.Style.FILL);
        }

        /** 說明頁的示範：一個光點從中心推到邊緣、按住、放開，輪流換方向。 */
        private void demoStroke(Canvas c, float cx, float cy, float r, long now) {
            long cyc = 1800, ph = now % cyc;
            int d = (int) ((now / cyc) % 8) * 45;
            float[] v = Hand.dirVec(d);
            float u = ph < 260 ? 0 : Math.min(1, (ph - 260) / 220f), k = ease(u);
            float side = (float) Math.sin(u * Math.PI) * .12f;
            float x = cx + (v[0] * k - v[1] * side) * r, y = cy + (v[1] * k + v[0] * side) * r;
            orb(c, cx + v[0] * r, cy + v[1] * r, now, ph > 700 && ph < 1400);
            if (ph < 1400) {
                p.setColor(argb(.22f, WHITE)); c.drawCircle(x, y, 18 * dp, p);
                p.setColor(argb(.9f, WHITE)); c.drawCircle(x, y, 6 * dp, p);
            }
        }

        private void intro(Canvas c, long now) {
            RectF pr = panel();
            float in = ease(Math.min(1, (now - stateAt) / 450f));
            c.save();
            c.translate((1 - in) * 30 * dp, 0);
            glassCard(c, pr, 26 * dp, in);
            float x = pr.left + 26 * dp, y = pr.top + 30 * dp, w = pr.width() - 52 * dp;
            y = label(c, "錄製你的輪盤軌跡", x, y, 22, WHITE, bold, w, in) + 10 * dp;
            y = label(c, "S3-B 推輪盤時會照你的手勢走：每次從你錄的軌跡裡挑兩條混合，速度、弧度都像你自己推的，按住時也只有你手指自然的微小漂移。", x, y, 14, SUB, null, w, in) + 14 * dp;
            String[] steps = {"左邊是你遊戲裡輪盤的位置和大小", "像玩遊戲一樣往發光的圓點推，推出圈外也沒關係，按住到圓點變綠再放開", "共 " + Hand.TOTAL + " 次：" + Hand.N_PUSH + " 次推出、" + Hand.TURNS.length + " 次轉向，大約 2 分鐘。推到圓點會輕震，完成會重震"};
            for (int i = 0; i < steps.length; i++) {
                p.setColor(argb(in, ACCENT));
                c.drawCircle(x + 9 * dp, y + 9 * dp, 9 * dp, p);
                text(c, String.valueOf(i + 1), x + 9 * dp, y + 13.5f * dp, 12, WHITE, bold, Paint.Align.CENTER, in);
                y = label(c, steps[i], x + 28 * dp, y, 14, WHITE, null, w - 28 * dp, in) + 10 * dp;
            }
            float by = pr.bottom - 26 * dp - 46 * dp;
            button(c, pr.left + 26 * dp, by, pr.right - 26 * dp - 120 * dp - 10 * dp, by + 46 * dp, "開始採樣", 1, () -> go(RECORD), in);
            button(c, pr.right - 26 * dp - 120 * dp, by, pr.right - 26 * dp, by + 46 * dp, hand != null ? "返回" : "取消", 0,
                    () -> { if (hand != null) go(SUMMARY); else ((Activity) getContext()).finish(); }, in);
            c.restore();
        }

        private void panelRecord(Canvas c, long now) {
            RectF pr = panel();
            glassCard(c, pr, 26 * dp, 1);
            float x = pr.left + 24 * dp, y = pr.top + 26 * dp, w = pr.width() - 48 * dp;
            int done = results.size(), total = tasks.size();
            int[] t = task();
            // 進度環
            float pr0 = 30 * dp, pcx = pr.right - 24 * dp - pr0, pcy = pr.top + 24 * dp + pr0;
            progressRing(c, pcx, pcy, pr0, done, total, now);
            text(c, String.valueOf(Math.min(done + 1, total)), pcx, pcy + 2 * dp, 20, WHITE, bold, Paint.Align.CENTER, 1);
            text(c, "/ " + total, pcx, pcy + 16 * dp, 10, TER, medium, Paint.Align.CENTER, 1);

            float tw = w - pr0 * 2 - 12 * dp;
            y = label(c, t == null ? "完成" : t[0] == Hand.PUSH ? "推出" : "轉向", x, y, 22, WHITE, bold, tw, 1) + 6 * dp;
            String how = t == null ? "" : t[0] == Hand.PUSH ? "像玩遊戲一樣往發光的圓點推，推出圈外也沒關係。按住到圓點變綠再放開。"
                    : "先往發光的圓點推並按住，等它沿著圓圈滑走，像遊戲裡轉彎一樣滑過去，變綠再放開。";
            y = label(c, how, x, y, 14, SUB, null, tw, 1) + 18 * dp;
            y = Math.max(y, pcy + pr0 + 18 * dp);

            // 上一次的數字
            text(c, last == null ? "照平常玩遊戲的速度推就好" : "上一次", x, y + 12 * dp, 12, TER, medium, Paint.Align.LEFT, 1);
            y += 22 * dp;
            if (last != null) {
                Hand.Stroke s = last.stroke;
                float tile = (w - 16 * dp) / 3;
                String[][] v = {{s.ms + " ms", "時間"}, {String.format("%.1f%%", Math.abs(s.bow()) * 100), "弧度"}, {Math.round(s.peak() * 100) + "%", "最快處"}};
                for (int i = 0; i < 3; i++) {
                    RectF tr = new RectF(x + i * (tile + 8 * dp), y, x + i * (tile + 8 * dp) + tile, y + 54 * dp);
                    p.setColor(0x0FFFFFFF); c.drawRoundRect(tr, 14 * dp, 14 * dp, p);
                    text(c, v[i][0], tr.left + 12 * dp, tr.top + 24 * dp, 16, WHITE, bold, Paint.Align.LEFT, 1);
                    text(c, v[i][1], tr.left + 12 * dp, tr.top + 42 * dp, 11, TER, medium, Paint.Align.LEFT, 1);
                }
                y += 64 * dp;
                RectF sr = new RectF(x, y, x + w, Math.min(y + 44 * dp, pr.bottom - 74 * dp));
                if (sr.height() > 18 * dp) speedCurve(c, sr, Collections.singletonList(s), true, 1);
            }
            float by = pr.bottom - 22 * dp - 40 * dp;
            if (done > 0) button(c, x, by, x + 110 * dp, by + 40 * dp, "上一步", 0, () -> {
                results.remove(results.size() - 1); ghosts.remove(ghosts.size() - 1);
                last = results.isEmpty() ? null : results.get(results.size() - 1);
                say("已撤回上一次", SUB);
            }, 1);
            button(c, pr.right - 24 * dp - 96 * dp, by, pr.right - 24 * dp, by + 40 * dp, "取消", 0, this::back, 1);
        }

        private void progressRing(Canvas c, float cx, float cy, float r, int done, int total, long now) {
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeCap(Paint.Cap.ROUND);
            p.setStrokeWidth(4 * dp);
            RectF o = new RectF(cx - r, cy - r, cx + r, cy + r);
            float seg = 360f / total, gap = 3.2f;
            for (int i = 0; i < total; i++) {
                int col = i < done ? (i >= Hand.N_PUSH ? CYAN : ACCENT) : i == done ? argb(.5f + .5f * (float) Math.abs(Math.sin(now / 400.0)), WHITE) : 0x22FFFFFF;
                p.setColor(col);
                c.drawArc(o, -90 + i * seg + gap / 2, seg - gap, false, p);
            }
            p.setStrokeCap(Paint.Cap.BUTT);
            p.setStyle(Paint.Style.FILL);
        }

        // ---------------- 總結

        private void summary(Canvas c, long now) {
            float w = getWidth(), h = getHeight(), m = 24 * dp;
            float in = ease(Math.min(1, (now - stateAt) / 600f));
            text(c, "你的輪盤軌跡", m, 44 * dp, 22, argb(in, WHITE), bold, Paint.Align.LEFT, 1);
            int np = hand.count(Hand.PUSH), nt = hand.count(Hand.TURN);
            text(c, np + " 次推出 · " + nt + " 次轉向 · 所有遊戲共用", m, 64 * dp, 13, argb(in, TER), medium, Paint.Align.LEFT, 1);
            statusChip(c, w - m, 40 * dp, in);

            float top = 80 * dp, bottom = h - 80 * dp, ch = bottom - top;
            float c1w = Math.min(ch, w * .32f), c3w = Math.max(200 * dp, w * .24f);
            RectF c1 = new RectF(m, top, m + c1w, bottom);
            RectF c3 = new RectF(w - m - c3w, top, w - m, bottom);
            RectF c2 = new RectF(c1.right + 14 * dp, top, c3.left - 14 * dp, bottom);
            float a1 = stagger(now, 0), a2 = stagger(now, 1), a3 = stagger(now, 2);

            // 1. 軌跡
            lift(c, a1);
            glassCard(c, c1, 22 * dp, a1);
            text(c, demo ? "試播：每次都不一樣" : "軌跡", c1.left + 18 * dp, c1.top + 28 * dp, 14, argb(a1, WHITE), bold, Paint.Align.LEFT, 1);
            float rr = Math.min(c1.width(), c1.height() - 40 * dp) * .36f, rx = c1.centerX(), ry = c1.top + 40 * dp + (c1.height() - 40 * dp) / 2;
            ring(c, rx, ry, rr, a1);
            if (demo) demoPlays(c, rx, ry, rr, now); else starburst(c, rx, ry, rr, a1, now);
            c.restore();

            // 2. 速度曲線
            lift(c, a2);
            glassCard(c, c2, 22 * dp, a2);
            text(c, "速度曲線", c2.left + 18 * dp, c2.top + 28 * dp, 14, argb(a2, WHITE), bold, Paint.Align.LEFT, 1);
            float[] pk = hand.range(Hand.PUSH, s -> s.peak() * 100);
            text(c, "每條推出的速度變化（細線），粗線是平均 · 最快在行程的 " + Math.round(pk[0]) + "%", c2.left + 18 * dp, c2.top + 46 * dp, 11, argb(a2, TER), medium, Paint.Align.LEFT, 1);
            List<Hand.Stroke> pushes = new ArrayList<>();
            for (Hand.Stroke s : hand.strokes) if (s.type == Hand.PUSH) pushes.add(s);
            RectF chart = new RectF(c2.left + 18 * dp, c2.top + 62 * dp, c2.right - 18 * dp, c2.bottom - 34 * dp);
            speedCurve(c, chart, pushes, false, a2 * Math.min(1, (now - stateAt - 250) / 700f));
            text(c, "開始", chart.left, c2.bottom - 14 * dp, 11, argb(a2, TER), medium, Paint.Align.LEFT, 1);
            text(c, "推到底", chart.right, c2.bottom - 14 * dp, 11, argb(a2, TER), medium, Paint.Align.RIGHT, 1);
            c.restore();

            // 3. 數字
            lift(c, a3);
            float[] ms = hand.range(Hand.PUSH, s -> s.ms), bow = hand.range(Hand.PUSH, s -> Math.abs(s.bow()) * 100);
            float[] reach = hand.range(Hand.PUSH, s -> s.dist);
            float px = hand.driftR * jr * gameH;
            String[][] tiles = {
                    {Math.round(ms[0]) + " ms", "你推的時間", Math.round(ms[1]) + "–" + Math.round(ms[2]) + " ms"},
                    {String.format("%.1f%%", bow[0]), "弧度", "推到 " + String.format("%.2f", reach[0]) + " 倍半徑"},
                    {hand.driftR == 0 ? "不動" : String.format("%.1f px", px), "按住時漂移", hand.driftR == 0 ? "按住時完全靜止" : "約每 " + hand.driftMs + " ms 一段"}};
            float th = (c3.height() - 3 * 10 * dp) / 4;
            RectF st = new RectF(c3.left, c3.top + 3 * (th + 10 * dp), c3.right, c3.bottom);
            speedTile(c, st, a3);
            for (int i = 0; i < 3; i++) {
                RectF tr = new RectF(c3.left, c3.top + i * (th + 10 * dp), c3.right, c3.top + i * (th + 10 * dp) + th);
                glassCard(c, tr, 18 * dp, a3);
                float cyT = tr.centerY();
                text(c, tiles[i][1], tr.left + 16 * dp, cyT - 8 * dp, 11, argb(a3, TER), medium, Paint.Align.LEFT, 1);
                text(c, tiles[i][0], tr.left + 16 * dp, cyT + 14 * dp, 20, argb(a3, WHITE), bold, Paint.Align.LEFT, 1);
                text(c, tiles[i][2], tr.right - 14 * dp, cyT + 14 * dp, 11, argb(a3, SUB), medium, Paint.Align.RIGHT, 1);
            }
            c.restore();

            // 按鈕
            float by = h - 62 * dp, bh = 44 * dp, bw = 132 * dp;
            boolean onBoard = usb.handOnBoard(hand);
            String write = writing == -1 ? "寫入中…" : onBoard ? "已寫入 S3-B" : "寫入 S3-B";
            button(c, w - m - bw, by, w - m, by + bh, write, onBoard ? 0 : 1, () -> {
                if (!usb.handSupported()) { say(usb.replying() ? "S3-B 韌體太舊，先到「燒錄」更新 S3-B" : "沒連接 S3-B", WARN); return; }
                usb.sendHand(hand); writing = -1;
            }, in);
            button(c, w - m - bw * 2 - 10 * dp, by, w - m - bw - 10 * dp, by + bh, "重新採樣", 0, () -> go(RECORD), in);
            button(c, w - m - bw * 3 - 20 * dp, by, w - m - bw * 2 - 20 * dp, by + bh, demo ? "停止試播" : "試播", 0, () -> { demo = !demo; plays.clear(); invalidate(); }, in);
            button(c, m, by, m + 150 * dp, by + bh, "恢復內建輪盤", 2, () -> {
                Store.saveHand(getContext(), null);
                if (usb.handSupported()) usb.sendHand(null);
                hand = null;
                go(INTRO);
                say("已改回內建的輪盤動作", SUB);
            }, in);
        }

        /** 播放速度：板子把錄到的推出時間換成這個（保留每條之間的快慢差別），轉向跟著變。 */
        private void speedTile(Canvas c, RectF tr, float a) {
            glassCard(c, tr, 18 * dp, a);
            float cyT = tr.top + tr.height() * .38f;
            text(c, "播放速度", tr.left + 16 * dp, cyT - 2 * dp, 11, argb(a, TER), medium, Paint.Align.LEFT, 1);
            text(c, "推出 " + hand.pushMs + " ms", tr.right - 14 * dp, cyT - 2 * dp, 13, argb(a, WHITE), bold, Paint.Align.RIGHT, 1);
            float ty = Math.min(tr.bottom - 14 * dp, cyT + 18 * dp);
            track.set(tr.left + 18 * dp, ty - 2 * dp, tr.right - 18 * dp, ty + 2 * dp);
            slider.set(tr.left, tr.top, tr.right, tr.bottom);
            float k = (hand.pushMs - Hand.SPEED_MIN) / (float) (Hand.SPEED_MAX - Hand.SPEED_MIN), kx = track.left + k * track.width();
            p.setColor(argb(.16f * a, WHITE)); c.drawRoundRect(track, 2 * dp, 2 * dp, p);
            p.setShader(new LinearGradient(track.left, 0, Math.max(track.left + 1, kx), 0, argb(a, CYAN), argb(a, ACCENT), Shader.TileMode.CLAMP));
            c.drawRoundRect(new RectF(track.left, track.top, kx, track.bottom), 2 * dp, 2 * dp, p);
            p.setShader(null);
            float kr = (sliding ? 11 : 9) * dp;
            p.setColor(argb(.25f * a, ACCENT)); c.drawCircle(kx, ty, kr + 6 * dp, p);
            p.setColor(argb(a, WHITE)); c.drawCircle(kx, ty, kr, p);
            text(c, "快", track.left, ty + 18 * dp, 10, argb(a, TER), medium, Paint.Align.LEFT, 1);
            text(c, "慢", track.right, ty + 18 * dp, 10, argb(a, TER), medium, Paint.Align.RIGHT, 1);
        }

        /** 試播的時間倍率：和板子一樣，把錄到的中位數換成設定的推出時間。 */
        private float playScale(List<Hand.Stroke> ps) {
            if (hand.pushMs == 0 || ps.isEmpty()) return 1;
            List<Integer> v = new ArrayList<>();
            for (Hand.Stroke s : ps) v.add(s.ms);
            Collections.sort(v);
            int n = v.size();
            float med = n % 2 == 1 ? v.get(n / 2) : (v.get(n / 2 - 1) + v.get(n / 2)) / 2f;
            return hand.pushMs / Math.max(1, med);
        }

        private float stagger(long now, int i) { return ease(clamp((now - stateAt - i * 90) / 520f, 0, 1)); }
        private void lift(Canvas c, float a) { c.save(); c.translate(0, (1 - a) * 18 * dp); }

        private void statusChip(Canvas c, float right, float cy, float in) {
            String s; int col;
            if (!usb.present()) { s = "沒連接 S3-B"; col = TER; }
            else if (!usb.replying() || usb.proto < 0) { s = "正在連接 S3-B…"; col = TER; }
            else if (!usb.handSupported()) { s = "S3-B 韌體太舊，要更新才能用"; col = WARN; }
            else if (writing == 0) { s = "S3-B 拒收了這份軌跡"; col = BAD; }
            else if (writing == 2) { s = "已套用，但 S3-B 存檔失敗"; col = WARN; }
            else if (usb.handOnBoard(hand)) { s = "S3-B 正在用這份軌跡"; col = GOOD; }
            else { s = "S3-B 還沒有這份軌跡"; col = WARN; }
            tp.setTextSize(12 * sp); tp.setTypeface(medium);
            float tw = tp.measureText(s), hgt = 28 * dp, l = right - tw - 34 * dp;
            RectF r = new RectF(l, cy - hgt / 2, right, cy + hgt / 2);
            p.setColor(argb(.14f * in, col)); c.drawRoundRect(r, hgt / 2, hgt / 2, p);
            p.setColor(argb(in, col)); c.drawCircle(l + 14 * dp, cy, 4 * dp, p);
            text(c, s, l + 24 * dp, cy + 4.5f * dp, 12, argb(in, col), medium, Paint.Align.LEFT, 1);
        }

        /** 全部軌跡照方向畫在輪盤上（推出從中心往外、轉向沿圓弧往外凸），依序長出來。 */
        private void starburst(Canvas c, float cx, float cy, float r, float a, long now) {
            p.setStyle(Paint.Style.STROKE); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND);
            for (int i = 0; i < hand.strokes.size(); i++) {
                Hand.Stroke s = hand.strokes.get(i);
                float grow = clamp((now - stateAt - 200 - i * 22) / 380f, 0, 1);
                if (grow <= 0) continue;
                float[] en = s.ends();
                path.reset();
                int steps = 32;
                for (int q = 0; q <= steps * grow; q++) {
                    float[] pt = Hand.play(s, s, 0, en[4], en[0], en[1], en[2], en[3], q / (float) steps);
                    float x = cx + pt[0] * r, y = cy + pt[1] * r;
                    if (q == 0) path.moveTo(x, y); else path.lineTo(x, y);
                }
                int col = s.type == Hand.PUSH ? ACCENT : CYAN;
                p.setStrokeWidth(5 * dp); p.setColor(argb(.10f * a, col)); c.drawPath(path, p);
                p.setStrokeWidth(1.6f * dp); p.setColor(argb(.75f * a, col)); c.drawPath(path, p);
            }
            p.setStyle(Paint.Style.FILL);
        }

        /** 試播：和板子一樣挑兩條推出隨機混合，方向也隨機，光點帶著拖尾。 */
        private void demoPlays(Canvas c, float cx, float cy, float r, long now) {
            List<Hand.Stroke> ps = new ArrayList<>();
            for (Hand.Stroke s : hand.strokes) if (s.type == Hand.PUSH) ps.add(s);
            if (ps.isEmpty()) return;
            if (plays.isEmpty() || now - plays.get(plays.size() - 1)[0] > 520) {
                int a = rnd.nextInt(ps.size()), b = rnd.nextInt(ps.size());
                float wgt = rnd.nextFloat();
                float len = (ps.get(a).ms * (1 - wgt) + ps.get(b).ms * wgt) * playScale(ps) * (1 + .08f * (rnd.nextFloat() * 2 - 1));
                plays.add(new float[]{now, len, a, b, wgt, (float) (rnd.nextFloat() * Math.PI * 2)});
            }
            p.setStyle(Paint.Style.STROKE); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND);
            for (int i = plays.size() - 1; i >= 0; i--) {
                float[] pl = plays.get(i);
                float age = now - pl[0], u = Math.min(1, age / pl[1]), fade = clamp(1 - (age - pl[1]) / 1600f, 0, 1);
                if (fade <= 0) { plays.remove(i); continue; }
                Hand.Stroke a = ps.get((int) pl[2]), b = ps.get((int) pl[3]);
                float reach = Math.max(1, Math.min(1.6f, a.dist * (1 - pl[4]) + b.dist * pl[4]));
                float gx = (float) Math.sin(pl[5]) * reach, gy = (float) -Math.cos(pl[5]) * reach;
                path.reset();
                float[] pt = null;
                for (int q = 0; q <= 40; q++) {
                    float uu = u * q / 40f;
                    pt = Hand.play(a, b, pl[4], 1, 0, 0, gx, gy, uu);
                    if (q == 0) path.moveTo(cx + pt[0] * r, cy + pt[1] * r); else path.lineTo(cx + pt[0] * r, cy + pt[1] * r);
                }
                p.setStrokeWidth(6 * dp); p.setColor(argb(.15f * fade, CYAN)); c.drawPath(path, p);
                p.setStrokeWidth(2 * dp); p.setColor(argb(.9f * fade, CYAN)); c.drawPath(path, p);
                if (u < 1 || age - pl[1] < 300) {
                    p.setStyle(Paint.Style.FILL);
                    p.setColor(argb(fade, WHITE)); c.drawCircle(cx + pt[0] * r, cy + pt[1] * r, 4.5f * dp, p);
                    p.setStyle(Paint.Style.STROKE);
                }
            }
            p.setStyle(Paint.Style.FILL);
        }

        /** 速度曲線：每條推出的速度（相對自己的最快）細線，平均粗線，最快到最慢的範圍淡色帶。 */
        private void speedCurve(Canvas c, RectF r, List<Hand.Stroke> ss, boolean single, float a) {
            if (ss.isEmpty() || a <= 0) return;
            int n = Hand.POINTS;
            float[][] v = new float[ss.size()][n];
            for (int i = 0; i < ss.size(); i++) {
                Hand.Stroke s = ss.get(i);
                float mx = 1e-6f;
                for (int k = 0; k < n; k++) { v[i][k] = Math.max(0, s.along[k] - (k > 0 ? s.along[k - 1] : 0)); mx = Math.max(mx, v[i][k]); }
                for (int k = 0; k < n; k++) v[i][k] /= mx;
            }
            float[] mean = new float[n], lo = new float[n], hi = new float[n];
            for (int k = 0; k < n; k++) {
                lo[k] = 1; hi[k] = 0;
                for (float[] row : v) { mean[k] += row[k] / v.length; lo[k] = Math.min(lo[k], row[k]); hi[k] = Math.max(hi[k], row[k]); }
            }
            // 底線
            p.setColor(argb(.10f * a, WHITE));
            c.drawRect(r.left, r.bottom - .6f * dp, r.right, r.bottom + .6f * dp, p);
            if (!single) {
                Path band = new Path();
                for (int k = 0; k <= n; k++) { float x = cx(r, k), y = cy(r, k == 0 ? 0 : hi[k - 1]); if (k == 0) band.moveTo(x, y); else band.lineTo(x, y); }
                for (int k = n; k >= 0; k--) band.lineTo(cx(r, k), cy(r, k == 0 ? 0 : lo[k - 1]));
                band.close();
                p.setShader(new LinearGradient(0, r.top, 0, r.bottom, argb(.28f * a, ACCENT), argb(.04f * a, ACCENT), Shader.TileMode.CLAMP));
                c.drawPath(band, p);
                p.setShader(null);
            }
            p.setStyle(Paint.Style.STROKE); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND);
            if (!single) for (float[] row : v) { smooth(r, row); p.setStrokeWidth(1 * dp); p.setColor(argb(.22f * a, CYAN)); c.drawPath(path, p); }
            smooth(r, single ? v[0] : mean);
            p.setStrokeWidth(7 * dp); p.setColor(argb(.15f * a, ACCENT)); c.drawPath(path, p);
            p.setStrokeWidth(2.6f * dp);
            p.setShader(new LinearGradient(r.left, 0, r.right, 0, argb(a, CYAN), argb(a, ACCENT), Shader.TileMode.CLAMP));
            c.drawPath(path, p);
            p.setShader(null);
            p.setStyle(Paint.Style.FILL);
        }

        private float cx(RectF r, int k) { return r.left + r.width() * k / Hand.POINTS; }
        private float cy(RectF r, float v) { return r.bottom - v * r.height() * .9f; }

        /** 0、各點、終點 0 連成平滑曲線（中點二次曲線）。 */
        private void smooth(RectF r, float[] v) {
            int n = v.length;
            float[] xs = new float[n + 2], ys = new float[n + 2];
            xs[0] = r.left; ys[0] = cy(r, 0);
            for (int k = 0; k < n; k++) { xs[k + 1] = r.left + r.width() * (k + .5f) / n; ys[k + 1] = cy(r, v[k]); }
            xs[n + 1] = r.right; ys[n + 1] = cy(r, 0);
            path.reset();
            path.moveTo(xs[0], ys[0]);
            for (int k = 1; k < n + 1; k++) path.quadTo(xs[k], ys[k], (xs[k] + xs[k + 1]) / 2, (ys[k] + ys[k + 1]) / 2);
            path.lineTo(xs[n + 1], ys[n + 1]);
        }

        // ---------------- 元件

        /** 清玻璃卡片：幾乎透明的底，上亮下暗的細邊，頂端一條高光。 */
        private void glassCard(Canvas c, RectF r, float rad, float a) {
            if (a <= 0) return;
            p.setColor(argb(.055f * a, WHITE));
            c.drawRoundRect(r, rad, rad, p);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(1 * dp);
            p.setShader(new LinearGradient(0, r.top, 0, r.bottom, argb(.30f * a, WHITE), argb(.06f * a, WHITE), Shader.TileMode.CLAMP));
            RectF in = new RectF(r.left + .5f * dp, r.top + .5f * dp, r.right - .5f * dp, r.bottom - .5f * dp);
            c.drawRoundRect(in, rad, rad, p);
            p.setShader(null);
            p.setStyle(Paint.Style.FILL);
            p.setShader(new LinearGradient(r.left + rad, 0, r.right - rad, 0, new int[]{argb(0, WHITE), argb(.35f * a, WHITE), argb(0, WHITE)}, null, Shader.TileMode.CLAMP));
            c.drawRect(r.left + rad, r.top + .5f * dp, r.right - rad, r.top + 1.3f * dp, p);
            p.setShader(null);
        }

        private void button(Canvas c, float l, float t, float r, float b, String s, int style, Runnable act, float a) {
            Btn btn = null;
            for (Btn x : buttons) if (x.label != null && x.label.equals(s) && !x.visible) { btn = x; break; }
            if (btn == null) { btn = new Btn(); buttons.add(btn); }
            btn.r.set(l, t, r, b); btn.label = s; btn.style = style; btn.act = act; btn.visible = a > .5f;
            boolean down = pressed == btn;
            RectF rr = new RectF(l, t, r, b);
            if (down) { float k = .03f * rr.width(); rr.inset(k / 2, k / 4); }
            float rad = rr.height() / 2;
            if (style == 1) {
                p.setShader(new LinearGradient(0, rr.top, 0, rr.bottom, argb(a, 0xFF4DA3FF), argb(a, 0xFF2A7FF0), Shader.TileMode.CLAMP));
                c.drawRoundRect(rr, rad, rad, p);
                p.setShader(null);
                p.setColor(argb(.35f * a, WHITE));
                c.drawRect(rr.left + rad, rr.top + 1 * dp, rr.right - rad, rr.top + 1.8f * dp, p);
            } else if (style == 0) glassCard(c, rr, rad, a * (down ? 1.6f : 1));
            if (down) { p.setColor(argb(.12f * a, WHITE)); c.drawRoundRect(rr, rad, rad, p); }
            text(c, s, rr.centerX(), rr.centerY() + 5 * dp, 15, argb(a, style == 2 ? SUB : WHITE), style == 1 ? bold : medium, Paint.Align.CENTER, 1);
        }

        private void drawChip(Canvas c, long now) {
            float age = now - chipAt, a = clamp(Math.min(age / 180f, (2200 - age) / 300f), 0, 1);
            tp.setTextSize(14 * sp); tp.setTypeface(medium);
            float tw = tp.measureText(chip), hgt = 38 * dp;
            float cxp = state == SUMMARY ? getWidth() / 2f : ringX(), top = 22 * dp - (1 - ease(Math.min(1, age / 260f))) * 16 * dp;
            RectF r = new RectF(cxp - tw / 2 - 18 * dp, top, cxp + tw / 2 + 18 * dp, top + hgt);
            if (r.left < 12 * dp) r.offset(12 * dp - r.left, 0);
            p.setColor(argb(.92f * a, 0xFF151B2B)); c.drawRoundRect(r, hgt / 2, hgt / 2, p);
            p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(1 * dp); p.setColor(argb(.6f * a, chipColor));
            c.drawRoundRect(r, hgt / 2, hgt / 2, p);
            p.setStyle(Paint.Style.FILL);
            text(c, chip, r.centerX(), r.centerY() + 5 * dp, 14, argb(a, chipColor == SUB ? WHITE : chipColor), medium, Paint.Align.CENTER, 1);
        }

        private void text(Canvas c, String s, float x, float y, float size, int color, Typeface tf, Paint.Align al, float a) {
            tp.setTextSize(size * sp);
            tp.setTypeface(tf != null ? tf : Typeface.DEFAULT);
            tp.setColor(a >= 1 ? color : argb(a * (Color.alpha(color) / 255f), color));
            tp.setTextAlign(al);
            c.drawText(s, x, y, tp);
            tp.setTextAlign(Paint.Align.LEFT);
        }

        /** 自動換行的文字，回傳底部的 y。 */
        private float label(Canvas c, String s, float x, float y, float size, int color, Typeface tf, float w, float a) {
            tp.setTextSize(size * sp);
            tp.setTypeface(tf != null ? tf : Typeface.DEFAULT);
            tp.setColor(argb(a * (Color.alpha(color) / 255f), color));
            StaticLayout l = StaticLayout.Builder.obtain(s, 0, s.length(), tp, Math.max(1, (int) w))
                    .setAlignment(Layout.Alignment.ALIGN_NORMAL).setLineSpacing(2 * dp, 1).build();
            c.save(); c.translate(x, y); l.draw(c); c.restore();
            return y + l.getHeight();
        }

        private static int argb(float a, int rgb) { return Color.argb(Math.round(clamp(a, 0, 1) * 255), Color.red(rgb), Color.green(rgb), Color.blue(rgb)); }
        private static float clamp(float v, float lo, float hi) { return Math.max(lo, Math.min(hi, v)); }
        private static float ease(float u) { float k = 1 - u; return 1 - k * k * k; }
    }
}
