package com.diy.keymapper;

import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.drawable.Drawable;
import android.view.View;

/** 訊號鏈：鍵鼠 → S3-A → S3-B → 手機，每個節點是圓角方塊裡的圖示，下面寫名稱。從手機往回看，第一個斷點畫叉，更上游還不知道的畫虛線。
 *  P4 單板沒有 S3-A，只畫三格：鍵鼠 → P4 → 手機。 */
final class ChainView extends View {
    private static final String[] NAMES = {"鍵鼠", "S3-A", "S3-B", "手機"}, NAMES_P4 = {"鍵鼠", "P4", "手機"};
    private static final int[] ICONS = {R.drawable.ic_keyboard, R.drawable.ic_chip, R.drawable.ic_chip, R.drawable.ic_phone};
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Drawable[] icons = new Drawable[4];
    private final Ui ui;
    private boolean p4;
    private int live = -1;                               // 從手機端數起通了幾段，0..3

    ChainView(Ui ui) {
        super(ui.c);
        this.ui = ui;
        for (int i = 0; i < 4; i++) icons[i] = ui.c.getDrawable(ICONS[i]).mutate();
    }

    /** links 見 {@link UsbLink#links}。 */
    void set(int links, boolean p4, String description) {
        setContentDescription(description);
        if (p4) links = links >= 3 ? 2 : Math.min(links, 1);
        if (links == live && p4 == this.p4) return;
        live = links;
        this.p4 = p4;
        invalidate();
    }

    private float box() { return 46 * ui.dp; }
    private float textSize() { return 13 * getResources().getDisplayMetrics().scaledDensity; }

    @Override protected void onMeasure(int w, int h) {
        setMeasuredDimension(MeasureSpec.getSize(w), Math.round(box() + 8 * ui.dp + textSize() * 1.35f));
    }

    @Override protected void onDraw(Canvas c) {
        String[] names = p4 ? NAMES_P4 : NAMES;
        int last = names.length - 1;
        float d = ui.dp, b = box(), step = (getWidth() - b) / last, mid = b / 2, ic = 22 * d;
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(textSize());
        for (int i = 0; i <= last; i++) {
            float x = i * step, cx = x + b / 2;
            boolean on = i >= last - live;
            paint.setPathEffect(null);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(ui.cell2);
            c.drawRoundRect(x, 0, x + b, b, 14 * d, 14 * d, paint);
            Drawable icon = icons[i == last ? 3 : i];
            icon.setTint(on ? ui.text : ui.sub);
            icon.setBounds(Math.round(cx - ic / 2), Math.round(mid - ic / 2), Math.round(cx + ic / 2), Math.round(mid + ic / 2));
            icon.draw(c);
            paint.setColor(ui.sub);
            c.drawText(names[i], cx, b + 8 * d - paint.ascent(), paint);
            if (i == last) break;
            int fromPhone = last - 1 - i;                // 這一段是從手機數起第幾段
            boolean linked = fromPhone < live, broken = fromPhone == live;
            float a = x + b + 7 * d, e = x + step - 7 * d, m = (a + e) / 2, k = 4.5f * d;
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeCap(Paint.Cap.ROUND);
            paint.setStrokeWidth(2 * d);
            paint.setColor(linked ? ui.good : broken ? ui.warn : ui.ter);
            if (broken) {
                c.drawLine(m - k, mid - k, m + k, mid + k, paint);
                c.drawLine(m - k, mid + k, m + k, mid - k, paint);
            } else {
                if (!linked) paint.setPathEffect(new DashPathEffect(new float[]{3 * d, 5 * d}, 0));
                c.drawLine(a, mid, e, mid, paint);
            }
        }
    }
}
