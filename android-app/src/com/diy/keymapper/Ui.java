package com.diy.keymapper;

import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ClipDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.StateListDrawable;
import android.view.Gravity;
import android.view.View;
import android.widget.*;
import java.util.function.Consumer;
import java.util.function.IntConsumer;

/** 主畫面和懸浮編輯器共用的顏色與元件。文字都用 sp，跟隨系統字級；可點的東西至少 48dp 高。 */
final class Ui {
    final Context c;
    final float dp;
    // 以下顏色在各自的卡片底色上，文字對比都在 4.5:1 以上
    final boolean dark;
    final int bg, card, field, text, sub, accent, fill, good, warn, danger, line, glass, glassTop, solid;
    View wall;                                           // 玻璃取樣的背景；null = 只畫靜態玻璃
    boolean overGame;                                    // 疊在遊戲上的懸浮窗：玻璃是透明的，系統投影會從玻璃透出來，所以不投影

    Ui(Context c, boolean dark) {
        this.c = c;
        this.dark = dark;
        dp = c.getResources().getDisplayMetrics().density;
        bg = dark ? 0xFF0B0D14 : 0xFFE9EEF7;
        card = dark ? 0xCC17181D : 0xE0FFFFFF;           // 內容層：半透明但不是玻璃，文字才清楚
        field = dark ? 0xFF303138 : 0xFFE6E8EE;
        text = dark ? 0xFFFFFFFF : 0xFF1D1D1F;
        sub = dark ? 0xFFC0C0C8 : 0xFF48484D;
        accent = dark ? 0xFF6CB6FF : 0xFF0058B0;         // 文字用
        fill = dark ? 0xFF0071E3 : 0xFF0066CC;           // 主要按鈕底色，上面放白字
        good = dark ? 0xFF6FDC8C : 0xFF176B35;
        warn = dark ? 0xFFFFB867 : 0xFF8A4200;
        danger = dark ? 0xFFFF9A92 : 0xFFB3261E;
        line = dark ? 0x33FFFFFF : 0x1F000000;
        glass = dark ? 0x000E0F13 : 0x94FFFFFF;          // 卡片：不染色的清玻璃；淺色只用在懸浮窗
        glassTop = dark ? 0x0A101114 : 0xB3FFFFFF;       // 最上層（標籤列、面板）：約 4% 煙燻
        solid = dark ? 0xFF1E2027 : 0xFFF2F3F7;          // 做不出玻璃時（舊系統、降低透明度）的不透明底色
    }

    static boolean night(Context c) {
        return (c.getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
    }

    int px(float v) { return Math.round(v * dp); }

    GradientDrawable round(int color, float radius) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(color);
        g.setCornerRadius(radius * dp);
        return g;
    }

    /** iOS 式按壓：按下立刻變暗（或變亮），放開後慢慢淡回。Android 的水波紋不用。 */
    Drawable ripple(int color, float radius) {
        StateListDrawable d = new StateListDrawable();
        int over = dark || color == fill ? 0x2EFFFFFF : 0x17000000;
        Drawable pressed = color == 0 ? round(over, radius) : new LayerDrawable(new Drawable[]{round(color, radius), round(over, radius)});
        d.addState(new int[]{android.R.attr.state_pressed}, pressed);
        d.addState(new int[]{}, color == 0 ? new android.graphics.drawable.ColorDrawable(0) : round(color, radius));
        d.setExitFadeDuration(260);
        return d;
    }

    /** 把 v 的背景換成玻璃。radius 為 dp，負值 = 膠囊。 */
    <T extends View> T glass(T v, float radius, int tint) { return new GlassView.Glass(this, wall, radius, tint).on(v); }

    /** 全透明玻璃（按鈕、圖像框），見 {@link GlassView.Glass#clear}。 */
    <T extends View> T clear(T v, float radius) {
        GlassView.Glass g = new GlassView.Glass(this, wall, radius, glass);
        g.clear = true;
        return g.on(v);
    }

    /** 直接放在背景照片上的字：白色加柔和陰影。 */
    TextView onWall(String s, float sp, boolean bold) {
        TextView t = text(s, sp, Color.WHITE, bold);
        t.setShadowLayer(6 * dp, 0, dp, 0x73000000);
        return t;
    }

    /** 觸覺回饋，像 iOS 選擇切換時的輕敲。 */
    static void tick(View v) { v.performHapticFeedback(android.view.HapticFeedbackConstants.CLOCK_TICK); }

    LinearLayout column() { LinearLayout l = new LinearLayout(c); l.setOrientation(LinearLayout.VERTICAL); return l; }
    LinearLayout line() { LinearLayout l = new LinearLayout(c); l.setGravity(Gravity.CENTER_VERTICAL); return l; }

    static LinearLayout.LayoutParams lp(int w, int h, float weight) { return new LinearLayout.LayoutParams(w, h, weight); }

    TextView text(String s, float sp, int color, boolean bold) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(sp);
        t.setTextColor(color);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        if (dark) t.setShadowLayer(3 * dp, 0, dp / 2, 0x99000000);   // 透明玻璃上的字靠陰影和背景分開
        return t;
    }

    TextView note(LinearLayout to, String s, int color) {
        TextView t = text(s, 14, color, false);
        t.setPadding(0, px(4), 0, px(8));
        to.addView(t);
        return t;
    }

    void section(LinearLayout to, String s) {
        TextView t = text(s, 15, sub, true);
        t.setPadding(px(16), px(22), 0, px(8));
        if (android.os.Build.VERSION.SDK_INT >= 28) t.setAccessibilityHeading(true);
        to.addView(t);
    }

    LinearLayout card(LinearLayout to) {
        LinearLayout l = column();
        glass(l, 25, glass);
        l.setPadding(px(16), px(8), px(16), px(8));
        to.addView(l, lp(-1, -2, 0));
        return l;
    }

    void divider(LinearLayout to) {
        View v = new View(c);
        v.setBackgroundColor(line);
        to.addView(v, lp(-1, Math.max(1, px(.75f)), 0));
    }

    /** 全透明的玻璃膠囊按鈕。filled = 這個畫面最主要的動作，一處只放一個，白色粗體字。 */
    Button button(String s, boolean filled, Runnable r) {
        Button b = new Button(c, null, 0);
        b.setText(s);
        b.setAllCaps(false);
        b.setTextSize(16);
        b.setGravity(Gravity.CENTER);
        b.setClickable(true);
        b.setFocusable(true);
        b.setMinHeight(px(48));
        b.setMinWidth(px(48));
        b.setPadding(px(14), px(6), px(14), px(6));
        b.setTextColor(filled ? (dark ? Color.WHITE : text) : accent);
        b.setTypeface(filled ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        if (dark) b.setShadowLayer(3 * dp, 0, dp / 2, 0x99000000);
        clear(b, -1);
        GlassView.springy(b);
        if (r != null) b.setOnClickListener(v -> r.run());
        return b;
    }

    /** 沒有底色的按鈕，用在清單列和工具列。 */
    Button plain(String s, int color, Runnable r) {
        Button b = button(s, false, r);
        b.setTextColor(color);
        b.setBackground(ripple(0, 999));
        b.setOnTouchListener(null);
        return b;
    }

    ImageView icon(int res, int color) {
        ImageView v = new ImageView(c);
        v.setImageResource(res);
        v.setImageTintList(ColorStateList.valueOf(color));
        v.setScaleType(ImageView.ScaleType.CENTER_INSIDE);
        return v;
    }

    /** 圖示在上、文字在下，用在標籤列和編輯工具列。 */
    LinearLayout iconButton(int res, String name, int color, Runnable r) {
        LinearLayout b = column();
        b.setGravity(Gravity.CENTER);
        b.addView(icon(res, color), lp(px(24), px(24), 0));
        TextView t = text(name, 11, color, true);
        t.setGravity(Gravity.CENTER);
        t.setSingleLine();
        b.addView(t);
        b.setMinimumWidth(px(52));
        b.setMinimumHeight(px(50));
        b.setPadding(px(6), px(4), px(6), px(4));
        b.setContentDescription(name);
        b.setBackground(ripple(0, 999));
        b.setClickable(true);
        b.setFocusable(true);
        b.setOnClickListener(v -> r.run());
        return b;
    }

    static void recolor(LinearLayout iconButton, int color) {
        ((ImageView) iconButton.getChildAt(0)).setImageTintList(ColorStateList.valueOf(color));
        ((TextView) iconButton.getChildAt(1)).setTextColor(color);
    }

    /** iOS 分段控制：選取的白色膠囊用彈簧滑過去。 */
    void segments(LinearLayout to, String name, String[] names, int selected, IntConsumer pick) {
        TextView label = text(name, 16, text, false);
        label.setPadding(0, px(8), 0, px(6));
        to.addView(label);
        int n = names.length, slop = android.view.ViewConfiguration.get(c).getScaledTouchSlop();
        Pill pill = new Pill(n, dark ? 0x00FFFFFF : 0xFFFFFFFF, px(2), dark ? 0 : dp).rim(dp, dark);   // 深色：清玻璃，只有亮邊
        pill.pos = selected;
        Button[] b = new Button[n];
        int[] now = {selected}, bold = {selected};
        Spring move = new Spring(.36f, .82f, .002f, k -> pill.set(k, 1));
        Spring lift = new Spring(.3f, .6f, .002f, v -> { pill.lift = v; pill.invalidateSelf(); });
        move.value = selected;
        IntConsumer paint = k -> {
            if (k != bold[0]) tick(to);
            bold[0] = k;
            for (int i = 0; i < b.length; i++) {
                b[i].setTypeface(i == k ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
                b[i].setSelected(i == k);
            }
        };
        IntConsumer choose = k -> {
            move.to(k);
            paint.accept(k);
            if (now[0] == k) return;
            now[0] = k;
            pick.accept(k);
        };
        // iOS 26 分段控制：按住選取膠囊會浮起變成透鏡，可以拖到其他選項；點其他選項則直接滑過去
        LinearLayout row = new LinearLayout(c) {
            float downX;
            boolean drag, sliding;
            float at(float x) { return (x - getPaddingLeft()) / ((getWidth() - getPaddingLeft() - getPaddingRight()) / (float) n) - .5f; }
            int near(float v) { return Math.max(0, Math.min(n - 1, Math.round(v))); }
            @Override public boolean onInterceptTouchEvent(android.view.MotionEvent e) { return true; }
            @Override public boolean onTouchEvent(android.view.MotionEvent e) {
                switch (e.getActionMasked()) {
                    case android.view.MotionEvent.ACTION_DOWN:
                        downX = e.getX();
                        drag = near(at(downX)) == now[0];
                        sliding = false;
                        lift.to(1);
                        break;
                    case android.view.MotionEvent.ACTION_MOVE:
                        if (!drag) break;
                        if (!sliding && Math.abs(e.getX() - downX) > slop) { sliding = true; getParent().requestDisallowInterceptTouchEvent(true); }
                        if (sliding) {
                            float t = at(e.getX());
                            if (t < 0) t = -Spring.rubber(-t, n) * .5f; else if (t > n - 1) t = n - 1 + Spring.rubber(t - n + 1, n) * .5f;
                            move.to(t);
                            paint.accept(near(t));
                        }
                        break;
                    case android.view.MotionEvent.ACTION_UP:
                        lift.to(0);
                        choose.accept(drag && sliding ? near(move.target) : near(at(e.getX())));
                        performClick();
                        break;
                    case android.view.MotionEvent.ACTION_CANCEL:
                        lift.to(0);
                        choose.accept(now[0]);
                        break;
                }
                return true;
            }
            @Override public boolean performClick() { return super.performClick(); }
        };
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setBackground(new LayerDrawable(new Drawable[]{round(dark ? 0x0FFFFFFF : 0x14000000, 999), pill}));
        row.setPadding(px(2), px(2), px(2), px(2));
        row.setClipToPadding(false);
        for (int i = 0; i < n; i++) {
            int k = i;
            b[i] = button(names[i], false, () -> choose.accept(k));   // 觸控由 row 處理，按鈕留給無障礙服務
            b[i].setOnTouchListener(null);
            b[i].setBackground(null);
            b[i].setTextColor(text);
            b[i].setTextSize(15);
            b[i].setPadding(px(4), px(6), px(4), px(6));
            row.addView(b[i], lp(0, -2, 1));
        }
        for (Button x : b) { x.setTypeface(Typeface.DEFAULT); x.setSelected(false); }
        b[selected].setTypeface(Typeface.DEFAULT_BOLD);
        b[selected].setSelected(true);
        LinearLayout.LayoutParams p = lp(-1, -2, 0);
        p.bottomMargin = px(8);
        to.addView(row, p);
    }

    /** 選取膠囊，畫在容器背景上，pos = 第幾格（可以是小數，動畫中）。 */
    static final class Pill extends Drawable {
        private final android.graphics.Paint paint = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
        private final int count, color;
        private final float inset, shadow;
        private float rimWidth;
        private boolean rimDark;
        private final android.graphics.RectF r = new android.graphics.RectF();
        float pos, alpha = 1, lift;                      // lift：0 = 平放，1 = 被按住浮起，變成透明的透鏡

        Pill(int count, int color, float inset, float shadow) { this.count = count; this.color = color; this.inset = inset; this.shadow = shadow; }

        /** 加上玻璃邊緣高光。 */
        Pill rim(float width, boolean dark) { rimWidth = width; rimDark = dark; return this; }

        void set(float pos, float alpha) { this.pos = pos; this.alpha = alpha; invalidateSelf(); }

        @Override public void draw(android.graphics.Canvas c) {
            android.graphics.Rect b = getBounds();
            float w = (b.width() - 2 * inset) / count, l = b.left + inset + pos * w;
            r.set(l, b.top + inset, l + w, b.bottom - inset);
            float up = Math.max(0, lift), gx = r.width() * .08f * up, gy = r.height() * .14f * up;
            r.inset(-gx, -gy);                           // 浮起時放大
            float rad = r.height() / 2, a = Math.max(0, Math.min(1, alpha));
            paint.setStyle(android.graphics.Paint.Style.FILL);
            if (shadow > 0) {
                paint.setColor(Color.argb(Math.round((28 + 30 * up) * a), 0, 0, 0));
                r.offset(0, shadow * (1 + 2 * up));
                c.drawRoundRect(r, rad, rad, paint);
                r.offset(0, -shadow * (1 + 2 * up));
            }
            paint.setColor(color);
            paint.setAlpha(Math.round(Color.alpha(color) * a * (1 - .72f * Math.min(1, up))));
            c.drawRoundRect(r, rad, rad, paint);
            if (rimWidth > 0) {
                paint.setStyle(android.graphics.Paint.Style.STROKE);
                paint.setStrokeWidth(rimWidth * (1 + .4f * up));
                paint.setColor(Color.argb(Math.round(255 * a * (rimDark ? .41f + .4f * up : .9f * up)), 255, 255, 255));
                float i = rimWidth / 2;
                c.drawRoundRect(r.left + i, r.top + i, r.right - i, r.bottom - i, rad - i, rad - i, paint);
                if (!rimDark && up > 0) {
                    paint.setColor(Color.argb(Math.round(40 * a * up), 0, 0, 0));
                    c.drawRoundRect(r.left - i, r.top - i, r.right + i, r.bottom + i, rad + i, rad + i, paint);
                }
            }
        }
        @Override public void setAlpha(int a) {}
        @Override public void setColorFilter(android.graphics.ColorFilter f) {}
        @Override public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
    }

    /** 滑桿的圓鈕：拖動時用彈簧放大。 */
    private final class Knob extends Drawable {
        private float k = 1;
        private final Spring grow = new Spring(.3f, .6f, .001f, v -> { k = v; invalidateSelf(); });
        Knob() { grow.value = 1; }
        @Override public int getIntrinsicWidth() { return px(36); }
        @Override public int getIntrinsicHeight() { return px(24); }
        @Override public boolean isStateful() { return true; }
        @Override protected boolean onStateChange(int[] state) {
            boolean down = false;
            for (int a : state) if (a == android.R.attr.state_pressed) down = true;
            grow.to(down ? 1.32f : 1);
            return true;
        }
        @Override public void draw(android.graphics.Canvas cv) {
            glassKnob(cv, getBounds(), k, k, (k - 1) / .32f, 0);
        }
        @Override public void setAlpha(int a) {}
        @Override public void setColorFilter(android.graphics.ColorFilter f) {}
        @Override public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
    }

    /** 滑桿和開關共用的圓鈕：p = 0 是白色實心，p = 1 是被按住、變成透明的玻璃透鏡。sx、sy 為放大倍數，inset 為內縮。 */
    private void glassKnob(android.graphics.Canvas cv, android.graphics.Rect b, float sx, float sy, float p, float inset) {
        android.graphics.Paint paint = knobPaint;
        float q = Math.max(0, Math.min(1, p));
        float cx = b.exactCenterX(), cy = b.exactCenterY(), w = (b.width() / 2f - inset) * sx, h = (b.height() / 2f - inset) * sy;
        paint.setStyle(android.graphics.Paint.Style.FILL);
        paint.setColor(Color.argb(Math.round(38 * (1 - .5f * q)), 0, 0, 0));
        cv.drawRoundRect(cx - w, cy - h + dp * (1 + q), cx + w, cy + h + dp * (1 + q), h, h, paint);
        float body = dark ? .1f : 1;                     // 深色時圓鈕是清玻璃，靠亮邊和陰影看出輪廓
        paint.setColor(Color.argb(Math.round(255 * body * (1 - .7f * q)), 255, 255, 255));
        cv.drawRoundRect(cx - w, cy - h, cx + w, cy + h, h, h, paint);
        if (dark) q = Math.max(q, .84f);                 // 透明圓鈕一直保留邊緣高光
        if (q > .01f) {                                  // 透鏡的邊緣高光
            paint.setStyle(android.graphics.Paint.Style.STROKE);
            paint.setStrokeWidth(1.3f * dp);
            paint.setColor(Color.argb(Math.round(240 * q), 255, 255, 255));
            cv.drawRoundRect(cx - w + dp, cy - h + dp, cx + w - dp, cy + h - dp, h - dp, h - dp, paint);
            paint.setStrokeWidth(dp);
            paint.setColor(Color.argb(Math.round((dark ? 30 : 46) * q), 0, 0, 0));
            cv.drawRoundRect(cx - w, cy - h, cx + w, cy + h, h, h, paint);
        }
    }

    private final android.graphics.Paint knobPaint = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);

    /** 開關的圓鈕：按住時拉長、變成玻璃。 */
    private final class Thumb extends Drawable {
        private float p;
        private final Spring s = new Spring(.3f, .62f, .001f, v -> { p = Math.max(0, v); invalidateSelf(); });
        @Override public int getIntrinsicWidth() { return px(34); }
        @Override public int getIntrinsicHeight() { return px(30); }
        @Override public boolean isStateful() { return true; }
        @Override protected boolean onStateChange(int[] state) {
            boolean down = false;
            for (int a : state) if (a == android.R.attr.state_pressed) down = true;
            if (down || s.target != 0) s.to(down ? 1 : 0);
            return false;
        }
        @Override public void draw(android.graphics.Canvas cv) {
            android.graphics.Rect b = getBounds();
            glassKnob(cv, b, 1 + .16f * p, 1 + .08f * p, p, 2 * dp);
        }
        @Override public void setAlpha(int a) {}
        @Override public void setColorFilter(android.graphics.ColorFilter f) {}
        @Override public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
    }

    interface FloatSet { void set(float v); }

    /** 滑桿加 −／＋ 微調。log = 對數刻度。live 在拖動中呼叫，done 在放手後呼叫。 */
    void slider(LinearLayout to, String name, String format, float value, float lo, float hi, boolean log, FloatSet live, Runnable done) {
        int steps = log ? 500 : 100;
        TextView label = text("", 16, text, false);
        label.setPadding(0, px(8), 0, 0);
        to.addView(label);
        SeekBar s = new SeekBar(c);
        s.setMax(steps);
        LayerDrawable track = new LayerDrawable(new Drawable[]{round(field, 3), new ClipDrawable(round(fill, 3), Gravity.START, ClipDrawable.HORIZONTAL)});
        track.setId(0, android.R.id.background);
        track.setId(1, android.R.id.progress);
        for (int i = 0; i < 2; i++) { track.setLayerHeight(i, px(6)); track.setLayerGravity(i, Gravity.CENTER_VERTICAL | Gravity.FILL_HORIZONTAL); }
        s.setProgressDrawable(track);
        s.setThumb(new Knob());
        s.setThumbOffset(px(18));
        s.setPadding(px(18), 0, px(18), 0);
        s.setSplitTrack(false);
        s.setBackground(null);
        s.setContentDescription(name);
        double a = log ? Math.log(lo) : lo, span = (log ? Math.log(hi) : hi) - a;
        s.setProgress((int) Math.round(((log ? Math.log(value) : value) - a) / span * steps));
        label.setText(name + "　" + String.format(format, value));
        IntConsumer apply = v -> {
            double x = a + span * v / steps;
            float f = (float) (log ? Math.exp(x) : x);
            live.set(f);
            label.setText(name + "　" + String.format(format, f));
        };
        s.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar b, int v, boolean user) { if (user) apply.accept(v); }
            @Override public void onStartTrackingTouch(SeekBar b) {}
            @Override public void onStopTrackingTouch(SeekBar b) { done.run(); }
        });
        LinearLayout row = line();
        int step = log ? 2 : 5;                          // 靈敏度每按一次約 2%
        for (int d = -1; d <= 1; d++) {
            if (d == 0) { row.addView(s, lp(0, px(48), 1)); continue; }
            int k = d * step;
            Button b = plain(d < 0 ? "−" : "＋", accent, () -> {
                int v = Math.max(0, Math.min(steps, s.getProgress() + k));
                s.setProgress(v);
                apply.accept(v);
                done.run();
            });
            b.setTextSize(20);
            b.setPadding(0, 0, 0, 0);
            b.setContentDescription(name + (d < 0 ? " 減少" : " 增加"));
            clear(b, -1);
            GlassView.springy(b);
            LinearLayout.LayoutParams bp = lp(px(40), px(40), 0);
            bp.setMargins(px(4), 0, px(4), 0);
            row.addView(b, bp);
        }
        to.addView(row);
    }

    void toggle(LinearLayout to, String name, String detail, boolean on, Consumer<Boolean> set) {
        Switch s = new Switch(c);
        s.setText(name);
        s.setTextSize(16);
        s.setTextColor(text);
        s.setMinHeight(px(48));
        s.setChecked(on);
        s.setSplitTrack(false);
        StateListDrawable track = new StateListDrawable();
        GradientDrawable on1 = round(dark ? 0xFF2FB457 : 0xFF248A3D, 15), off = round(dark ? 0xFF5A5B63 : 0xFF8E8E93, 15);
        on1.setSize(px(56), px(30));
        off.setSize(px(56), px(30));
        track.addState(new int[]{android.R.attr.state_checked}, on1);
        track.addState(new int[]{}, off);
        track.setEnterFadeDuration(220);
        track.setExitFadeDuration(220);
        s.setThumbDrawable(new Thumb());
        s.setTrackDrawable(track);
        s.setThumbTextPadding(0);
        s.setSwitchMinWidth(px(56));
        s.setBackground(null);
        s.setOnCheckedChangeListener((b, v) -> { tick(b); set.accept(v); });
        s.jumpDrawablesToCurrentState();                 // 一開始不要播淡入
        to.addView(s, lp(-1, -2, 0));
        if (detail != null) note(to, detail, sub);
    }

    /** 主畫面和編輯器都能調的視角設定。 */
    void lookSettings(LinearLayout to, Profile p, Runnable changed) {
        slider(to, "水平靈敏度", "%.2f", p.sensX, .05f, 10, true, v -> p.sensX = v, changed);
        slider(to, "垂直靈敏度", "%.2f", p.sensY, .05f, 10, true, v -> p.sensY = v, changed);
        note(to, "快速轉向會卡時，先調高遊戲內的視角靈敏度，再調低這裡。手指滑的距離變短，換手就少。", sub);
        segments(to, "手指滑到視角區邊緣時", new String[]{"單指", "雙指接力", "單指穩定"}, p.lookMode, k -> { p.lookMode = k; changed.run(); });
        note(to, "單指最通用。雙指接力最順，但部分遊戲不支援。視角偶爾不動時用單指穩定。", sub);
        int[] ms = {0, 2, 4, 8};
        int at = 0;
        for (int i = 0; i < ms.length; i++) if (ms[i] == p.touchMs) at = i;
        segments(to, "觸控回報率（次／秒）", new String[]{"1000", "500", "250", "125"}, at, k -> { p.touchMs = ms[k]; changed.run(); });
        note(to, "轉視角會卡、換手方式都試過時，調低試試。按下和放開不受影響。", sub);
    }
}
