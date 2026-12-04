package com.diy.keymapper;

import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.view.View;

/** 訊號鏈：鍵鼠 → S3-A → S3-B → 手機。從手機往回看，第一個斷點畫叉，更上游還不知道的畫虛線。 */
final class ChainView extends View {
    private static final String[] NAMES = {"鍵鼠", "S3-A", "S3-B", "手機"};
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Ui ui;
    private int live = -1;                               // 從手機端數起通了幾段，0..3

    ChainView(Ui ui) { super(ui.c); this.ui = ui; }

    void set(int links, String description) {
        setContentDescription(description);
        if (links == live) return;
        live = links;
        invalidate();
    }

    private float textSize() { return 15 * getResources().getDisplayMetrics().scaledDensity; }

    @Override protected void onMeasure(int w, int h) {
        setMeasuredDimension(MeasureSpec.getSize(w), Math.round(Math.max(46 * ui.dp, textSize() * 1.5f + 20 * ui.dp)));
    }

    @Override protected void onDraw(Canvas c) {
        float gap = 26 * ui.dp, node = (getWidth() - 3 * gap) / 4, h = getHeight(), mid = h / 2, in = 2 * ui.dp;
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTypeface(Typeface.DEFAULT_BOLD);
        paint.setTextSize(textSize());
        float widest = 0;
        for (String s : NAMES) widest = Math.max(widest, paint.measureText(s));
        if (widest > node - 8 * ui.dp) paint.setTextSize(paint.getTextSize() * (node - 8 * ui.dp) / widest);
        float base = mid - (paint.ascent() + paint.descent()) / 2;
        for (int i = 0; i < 4; i++) {
            float x = i * (node + gap);
            boolean on = i >= 3 - live;
            paint.setPathEffect(null);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(ui.dark ? 0x1AFFFFFF : ui.field);   // 透明玻璃上的節點只有淡淡的底
            c.drawRoundRect(x + in, in, x + node - in, h - in, h / 2, h / 2, paint);
            paint.setColor(on ? ui.text : ui.sub);
            c.drawText(NAMES[i], x + node / 2, base, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(2 * ui.dp);
            paint.setColor(on ? ui.good : ui.sub & 0x55FFFFFF);
            c.drawRoundRect(x + in, in, x + node - in, h - in, h / 2, h / 2, paint);
            if (i == 3) break;
            int fromPhone = 2 - i;                       // 這一段是從手機數起第幾段
            boolean linked = fromPhone < live, broken = fromPhone == live;
            float a = x + node + 3 * ui.dp, b = x + node + gap - 3 * ui.dp, m = (a + b) / 2, k = 5 * ui.dp;
            paint.setStrokeWidth((linked ? 3 : 2) * ui.dp);
            paint.setColor(linked ? ui.good : broken ? ui.warn : ui.sub);
            if (broken) {
                c.drawLine(m - k, mid - k, m + k, mid + k, paint);
                c.drawLine(m - k, mid + k, m + k, mid - k, paint);
            } else {
                if (!linked) paint.setPathEffect(new DashPathEffect(new float[]{4 * ui.dp, 4 * ui.dp}, 0));
                c.drawLine(a, mid, b, mid, paint);
            }
        }
    }
}
