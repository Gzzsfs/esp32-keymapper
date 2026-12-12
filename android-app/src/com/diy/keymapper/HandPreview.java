package com.diy.keymapper;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.view.View;

import java.util.ArrayList;
import java.util.List;

/** 「軌跡」分頁上的縮圖：輪盤和錄到的全部軌跡。靜態的，只在大小改變時算一次路徑。 */
final class HandPreview extends View {
    private static final int PUSH = 0xFF3291FF, TURN = 0xFF32ADE6;
    private final Ui ui;
    private final Hand hand;                              // null = 還沒採樣，只畫輪盤
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final List<Path> paths = new ArrayList<>();

    HandPreview(Ui ui, Hand hand) {
        super(ui.c);
        this.ui = ui;
        this.hand = hand;
        p.setStrokeCap(Paint.Cap.ROUND);
        p.setStrokeJoin(Paint.Join.ROUND);
        setContentDescription(hand == null ? "還沒有軌跡" : "錄到的軌跡：" + hand.count(Hand.PUSH) + " 次推出、" + hand.count(Hand.TURN) + " 次轉向");
    }

    private float radius() { return Math.min(getWidth(), getHeight()) * .29f; }   // 推出圈外最多 1.6 倍，留得下

    @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
        paths.clear();
        if (hand == null) return;
        float cx = w / 2f, cy = h / 2f, r = radius();
        for (Hand.Stroke s : hand.strokes) {
            float[] e = s.ends();
            Path path = new Path();
            for (int q = 0; q <= 32; q++) {
                float[] pt = Hand.play(s, s, 0, e[4], e[0], e[1], e[2], e[3], q / 32f);
                if (q == 0) path.moveTo(cx + pt[0] * r, cy + pt[1] * r); else path.lineTo(cx + pt[0] * r, cy + pt[1] * r);
            }
            paths.add(path);
        }
    }

    @Override protected void onDraw(Canvas c) {
        float cx = getWidth() / 2f, cy = getHeight() / 2f, r = radius();
        p.setStyle(Paint.Style.FILL);
        p.setColor(ui.dark ? 0x0FFFFFFF : 0x0A000000);
        c.drawCircle(cx, cy, r, p);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(1.5f * ui.dp);
        p.setColor(ui.dark ? 0x40FFFFFF : 0x33000000);
        c.drawCircle(cx, cy, r, p);
        p.setStrokeWidth(ui.dp);
        p.setColor(ui.dark ? 0x1FFFFFFF : 0x1A000000);
        c.drawCircle(cx, cy, r * .5f, p);
        for (int i = 0; i < paths.size(); i++) {
            p.setColor(hand.strokes.get(i).type == Hand.PUSH ? PUSH : TURN);
            p.setAlpha(210);
            p.setStrokeWidth(1.8f * ui.dp);
            c.drawPath(paths.get(i), p);
        }
    }
}
