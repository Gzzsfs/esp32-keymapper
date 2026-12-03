package com.diy.keymapper;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.view.MotionEvent;
import android.view.View;

/** 全螢幕鍵位編輯畫布：拖動移動，拖小方塊改大小，點一下開設定。 */
final class EditorView extends View {
    static final Object JOYSTICK = "joystick", LOOK = "look";
    interface OnSelect { void select(Object item); }

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float dp;
    private final int[] loc = new int[2];
    private final Profile p;
    private final OnSelect onSelect;
    private final int screenW, screenH;
    Object selected;
    private Object drag;
    private boolean handle, moved, sprint;
    private float downX, downY, lastX, lastY;

    EditorView(Context c, Profile p, int screenW, int screenH, OnSelect s) {
        super(c);
        this.screenW = screenW;
        this.screenH = screenH;
        this.p = p;
        onSelect = s;
        dp = getResources().getDisplayMetrics().density;
    }

    // 螢幕比例 <-> 視窗內像素（視窗可能因瀏海而不從 0,0 開始）
    private float px(float fx) { return fx * screenW - loc[0]; }
    private float py(float fy) { return fy * screenH - loc[1]; }

    @Override protected void onDraw(Canvas c) {
        getLocationOnScreen(loc);
        c.drawColor(0x66000000);
        paint.setTextAlign(Paint.Align.CENTER);
        if (p.lookOn) {
            float l = px(p.lookX), t = py(p.lookY), r = px(p.lookX + p.lookW), b = py(p.lookY + p.lookH);
            fill(selected == LOOK ? 0x6642A5F5 : 0x3342A5F5); c.drawRect(l, t, r, b, paint);
            stroke(0xFF42A5F5); c.drawRect(l, t, r, b, paint);
            text(c, "視角區域", (l + r) / 2, (t + b) / 2);
            grip(c, r, b);
        }
        if (p.joyOn) {
            float x = px(p.joyX), y = py(p.joyY), r = p.joyR * screenH;
            fill(selected == JOYSTICK ? 0x6666BB6A : 0x3366BB6A); c.drawCircle(x, y, r, paint);
            stroke(0xFF66BB6A); c.drawCircle(x, y, r, paint);
            stroke(0xCCFFFFFF); c.drawCircle(x, y, r * .35f, paint);      // 遊戲輪盤中間的圓點，方便對準
            if (p.sprintOn) drawSprint(c, x, y - r, py(p.sprintY()), sprintR());
            text(c, "搖桿", x, y);
            grip(c, x + r, y);
        }
        for (Profile.Node n : p.nodes) {
            float x = px(n.x), y = py(n.y);
            int color = n.type == Profile.SWIPE ? 0xFFAB47BC : n.type == Profile.TOGGLE ? 0xFFFFA726 : 0xFFEF5350;
            if (n.type == Profile.SWIPE) {
                stroke(color); c.drawLine(x, y, px(n.x2), py(n.y2), paint);
                grip(c, px(n.x2), py(n.y2));
            }
            fill((color & 0xFFFFFF) | (n == selected ? 0xEE000000 : 0x99000000)); c.drawCircle(x, y, 20 * dp, paint);
            stroke(Color.WHITE); c.drawCircle(x, y, 20 * dp, paint);
            text(c, n.code == 0 ? "?" : Keys.name(n.code), x, y);
        }
    }

    private float sprintR() { return p.joyR * screenH * .49f; }

    /** 和遊戲一樣：輪盤頂端一條直線連到正上方的奔跑鈕。 */
    private void drawSprint(Canvas c, float x, float ringTop, float y, float b) {
        stroke(0xFFFFC04D);
        if (y + b < ringTop) c.drawLine(x, ringTop, x, y + b, paint);
        fill(0x99101830); c.drawCircle(x, y, b, paint);
        stroke(0xFFFFC04D); c.drawCircle(x, y, b, paint);
        stroke(Color.WHITE);
        paint.setStrokeWidth(b * .12f);
        paint.setStrokeCap(Paint.Cap.ROUND);
        for (float[] s : RUNNER)
            for (int i = 0; i + 3 < s.length; i += 2) c.drawLine(x + s[i] * b, y + s[i + 1] * b, x + s[i + 2] * b, y + s[i + 3] * b, paint);
        paint.setStrokeCap(Paint.Cap.BUTT);
        fill(Color.WHITE); c.drawCircle(x + .18f * b, y - .54f * b, .13f * b, paint);
    }

    // 跑步小人：身體、前臂、後臂、前腿、後腿（相對鈕半徑）
    private static final float[][] RUNNER = {{.1f, -.32f, -.08f, .1f}, {.08f, -.25f, .34f, -.08f, .5f, -.25f},
        {.05f, -.25f, -.25f, -.22f, -.38f, .02f}, {-.08f, .1f, .22f, .2f, .14f, .52f}, {-.08f, .1f, -.2f, .38f, -.52f, .42f}};

    private void fill(int color) { paint.setStyle(Paint.Style.FILL); paint.setColor(color); }
    private void stroke(int color) { paint.setStyle(Paint.Style.STROKE); paint.setStrokeWidth(2 * dp); paint.setColor(color); }
    private void grip(Canvas c, float x, float y) { fill(Color.YELLOW); c.drawRect(x - 7 * dp, y - 7 * dp, x + 7 * dp, y + 7 * dp, paint); }
    private void text(Canvas c, String s, float x, float y) {
        fill(Color.WHITE);
        paint.setTextSize((s.length() > 3 ? 10 : 13) * dp);
        c.drawText(s, x, y + 5 * dp, paint);
    }

    private boolean near(float x, float y, float tx, float ty, float r) { return Math.hypot(x - tx, y - ty) <= r * dp; }

    private void pick(float x, float y) {
        drag = null;
        handle = sprint = false;
        for (int i = p.nodes.size() - 1; i >= 0; i--) {
            Profile.Node n = p.nodes.get(i);
            if (near(x, y, px(n.x), py(n.y), 24)) { drag = n; return; }
            if (n.type == Profile.SWIPE && near(x, y, px(n.x2), py(n.y2), 20)) { drag = n; handle = true; return; }
        }
        if (p.joyOn) {
            float r = p.joyR * screenH;
            if (p.sprintOn && near(x, y, px(p.joyX), py(p.sprintY()), Math.max(24, sprintR() / dp))) { drag = JOYSTICK; sprint = true; return; }
            if (near(x, y, px(p.joyX) + r, py(p.joyY), 20)) { drag = JOYSTICK; handle = true; return; }
            if (Math.hypot(x - px(p.joyX), y - py(p.joyY)) <= r) { drag = JOYSTICK; return; }
        }
        if (p.lookOn) {
            float r = px(p.lookX + p.lookW), b = py(p.lookY + p.lookH);
            if (near(x, y, r, b, 20)) { drag = LOOK; handle = true; return; }
            if (x >= px(p.lookX) && x <= r && y >= py(p.lookY) && y <= b) drag = LOOK;
        }
    }

    private static float clamp(float v, float lo, float hi) { return Math.max(lo, Math.min(hi, v)); }

    @Override public boolean onTouchEvent(MotionEvent e) {
        float x = e.getX(), y = e.getY();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                pick(x, y);
                moved = false;
                downX = lastX = x; downY = lastY = y;
                return true;
            case MotionEvent.ACTION_MOVE:
                if (!moved && Math.hypot(x - downX, y - downY) < 6 * dp) return true;
                moved = true;
                move((x - lastX) / screenW, (y - lastY) / screenH);
                lastX = x; lastY = y;
                invalidate();
                return true;
            case MotionEvent.ACTION_UP:
                if (!moved) { selected = drag; onSelect.select(drag); invalidate(); }
                return true;
            default:
                return true;
        }
    }

    private void move(float dx, float dy) {
        if (drag instanceof Profile.Node) {
            Profile.Node n = (Profile.Node) drag;
            if (handle) { n.x2 = clamp(n.x2 + dx, 0, 1); n.y2 = clamp(n.y2 + dy, 0, 1); }
            else { n.x = clamp(n.x + dx, 0, 1); n.y = clamp(n.y + dy, 0, 1); }
        } else if (drag == JOYSTICK) {
            if (sprint) p.sprintReach = clamp((p.joyY - p.sprintY() - dy) / p.joyR, 1.1f, 8f);     // 只能上下移動
            else if (handle) p.joyR = clamp(p.joyR + dx * screenW / screenH, .04f, .4f);
            else { p.joyX = clamp(p.joyX + dx, 0, 1); p.joyY = clamp(p.joyY + dy, 0, 1); }
        } else if (drag == LOOK) {
            if (handle) { p.lookW = clamp(p.lookW + dx, .08f, 1 - p.lookX); p.lookH = clamp(p.lookH + dy, .12f, 1 - p.lookY); }
            else { p.lookX = clamp(p.lookX + dx, 0, 1 - p.lookW); p.lookY = clamp(p.lookY + dy, 0, 1 - p.lookH); }
        }
    }
}
