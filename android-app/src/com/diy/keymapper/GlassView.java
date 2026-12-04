package com.diy.keymapper;

import android.graphics.*;
import android.graphics.drawable.Drawable;
import android.os.Build;
import android.view.View;
import android.view.ViewParent;
import android.view.ViewTreeObserver;
import android.widget.FrameLayout;

/**
 * 仿 Liquid Glass 的浮動容器。玻璃本身是 {@link Glass}，也可以直接當按鈕、卡片的背景。
 * Android 13+ 用 AGSL 著色器；12 只有模糊；更舊或開了「降低透明度」時用不透明底色。
 * 取不到其他 APP 的畫面，所以疊在遊戲上時只會折射編輯畫布。
 */
final class GlassView extends FrameLayout {
    static boolean opaque;                               // 設定中的「降低透明度」

    final Glass glass;

    GlassView(Ui ui, View source, float radius, int tint) {
        super(ui.c);
        glass = new Glass(ui, source, radius, tint);
        glass.on(this);
    }

    /** 浮在最上層的玻璃（標籤列、面板、浮動按鈕）：亮邊更亮、投影更高。 */
    GlassView floating() { glass.level = 2; glass.blur = Glass.FLOAT_BLUR; return this; }

    /** 全透明玻璃（按鈕、圖像框）：不加煙燻，只有折射和亮邊，見 {@link Glass#clear}。 */
    GlassView clear() { glass.clear = true; return this; }

    /** 標籤列的選取鏡片：不模糊、不染色，邊緣折射較強。 */
    GlassView lens() { glass.lens = true; glass.blur = 0; return this; }

    /** 玻璃按鈕的按壓回饋：按住時微微放大，放開後彈回。系統關閉動畫時自動停用。 */
    static void springy(View v) {
        Spring sp = new Spring(.32f, .55f, .001f, k -> { v.setScaleX(k); v.setScaleY(k); });
        sp.value = 1;
        v.setOnTouchListener((x, e) -> {
            int a = e.getActionMasked();
            if (a == 0) sp.to(1.06f);
            else if (a == 1 || a == 3) sp.to(1);
            return false;
        });
    }

    /**
     * 玻璃材質，當作 View 的背景：把 source 在這個 View 底下的那塊畫面拿來模糊、在邊緣折射，再加染色和高光。
     * 分三層：卡片（1）、浮在最上面的標籤列和面板（2）、卡片裡的按鈕（0，自動判斷）。越上層越厚、亮邊越亮、投影越深。
     * 卡片裡的按鈕也取樣背景圖，所以一樣會折射；染色比卡片淡，看起來浮在卡片上。
     * source 不可以包含這個 View 自己；source 為 null（懸浮窗）時只畫靜態玻璃。
     */
    static final class Glass extends Drawable implements ViewTreeObserver.OnPreDrawListener, View.OnAttachStateChangeListener {
        // 各層參數，來自 design/glass-tuner.html 調出的值（APP 2.0）
        static final float SATURATION = 1.35f, DISPERSION = .4f;
        static final float CARD_BLUR = 2, FLOAT_BLUR = 0, CLEAR_BLUR = 2;      // 模糊的標準差（dp）；清玻璃這項只用在直接放在背景圖上時
        static final float CARD_SHADOW = .58f, FLOAT_SHADOW = .5f;              // 投影深淺

        private static final String LENS =
            "uniform shader src; uniform float2 size; uniform float radius; uniform float depth; uniform float bend; uniform float px; uniform float4 tint; uniform float shine; uniform float rim; uniform float sat; uniform float disp;\n" +
            "float box(float2 q, float2 h, float r) { float2 a = abs(q) - (h - r); return length(max(a, 0.)) + min(max(a.x, a.y), 0.) - r; }\n" +
            "half4 main(float2 p) {\n" +
            "  float2 q = p - size * .5;\n" +
            "  float2 a = abs(q) - (size * .5 - radius);\n" +
            "  float sd = box(q, size * .5, radius);\n" +                                             // 圓角矩形：內部為負
            "  float2 n = (a.x > 0. && a.y > 0.) ? normalize(a) : (a.x > a.y ? float2(1., 0.) : float2(0., 1.));\n" +
            "  n *= float2(q.x < 0. ? -1. : 1., q.y < 0. ? -1. : 1.);\n" +
            "  float t = clamp(1. + sd / depth, 0., 1.);\n" +
            "  float2 o = -n * (1. - sqrt(1. - t * t)) * bend;\n" +                                   // 凸透鏡邊緣：往中心取樣
            "  half4 m = src.eval(p + o);\n" +
            "  float3 c = float3(src.eval(p + o * (1. + disp)).r, m.g, src.eval(p + o * (1. - disp)).b);\n" +   // 邊緣色散
            "  float l = dot(c, float3(.213, .715, .072));\n" +
            "  c = max(mix(float3(l), c, sat), 0.);\n" +                                              // ② 增色
            "  c = mix(c, tint.rgb, tint.a);\n" +
            "  float alpha = mix(m.a, 1., tint.a);\n" +
            "  float light;\n" +
            "  if (rim > .5) {\n" +                                                                 // 標籤列透鏡：整圈亮邊，浮起時才看得出輪廓
            "    float dir = dot(n, float2(-.6, -.8));\n" +
            "    light = smoothstep(-1.3 * px, -.2 * px, sd) * (.18 + .82 * pow(abs(dir), 2.) * (dir > 0. ? 1. : .55)) * shine;\n" +
            "  } else {\n" +                                                                          // 整圈 1px 細亮邊，左上和右下（光照方向）較亮
            "    float dir = dot(n, float2(-.6, -.8));\n" +
            "    light = smoothstep(-1.2 * px, -.2 * px, sd) * shine * (.4 + .6 * dir * dir);\n" +
            "  }\n" +
            "  c += light; alpha = min(1., alpha + light);\n" +
            "  float cover = clamp(.5 - sd, 0., 1.);\n" +
            "  return half4(half3(min(c, float3(alpha)) * cover), alpha * cover);\n" +
            "}";

        private final Ui ui;
        private final View source;
        private final float radius;                      // dp，負值 = 膠囊
        private final int tint;                          // 染色，alpha 越高越不透明
        float blur = CARD_BLUR;                          // 模糊的標準差（dp），和 CSS blur() 同單位
        int level = 1;                                   // 0 = 卡片裡的按鈕，1 = 卡片，2 = 浮在最上層
        boolean lens;
        /**
         * 全透明：像一片清玻璃放在底下的東西上。直接放在背景圖上時不模糊、只淡淡提亮；
         * 放在卡片裡時沿用卡片的模糊和染色（看起來就是透過它看到卡片），只多一點提亮、自己的折射和亮邊。不投影。
         */
        boolean clear;
        private View host;
        private boolean nested;
        private Glass outer;                             // 外層的玻璃（nested 時）
        private RenderNode node;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final int[] here = new int[2], there = new int[2];
        private final Path clip = new Path();
        private float press;
        private final Spring pressSpring;

        Glass(Ui ui, View source, float radius, int tint) {
            this.ui = ui;
            this.source = source;
            this.radius = radius;
            this.tint = tint;
            pressSpring = new Spring(.3f, 1, .002f, v -> { press = v; invalidateSelf(); });
        }

        /** 設成 v 的背景，回傳 v。 */
        <T extends View> T on(T v) {
            host = v;
            v.setBackground(this);
            v.addOnAttachStateChangeListener(this);
            if (v.isAttachedToWindow()) onViewAttachedToWindow(v);
            return v;
        }

        @Override public void onViewAttachedToWindow(View v) {
            if (v.getBackground() != this) { v.removeOnAttachStateChangeListener(this); return; }   // 背景已被換掉
            outer = lens ? null : inside(v);
            nested = outer != null;
            if (nested) level = 0;
            if (!lens && source != null && !ui.overGame) {   // 投影：用系統的高度陰影，越上層越高、陰影越大越深；透明玻璃不投影
                v.setElevation(clear ? 0 : (level == 2 ? 14 : level == 1 ? 4 : 3) * ui.dp);
                if (Build.VERSION.SDK_INT >= 28) {           // 主題的 spotShadowAlpha 是 1，深淺由顏色的透明度決定
                    float k = level == 2 ? FLOAT_SHADOW : CARD_SHADOW;
                    v.setOutlineSpotShadowColor(Color.argb(Math.round(255 * k), 0, 0, 0));
                    v.setOutlineAmbientShadowColor(Color.argb(Math.round(255 * Math.min(1, k * 2)), 0, 0, 0));
                }
                v.invalidateOutline();
                ViewParent p = v.getParent();            // 陰影伸到自己外面，上兩層容器不能裁切（捲動容器除外）
                for (int i = 0; i < 2 && p instanceof android.view.ViewGroup && !(p instanceof android.widget.ScrollView); i++, p = p.getParent())
                    ((android.view.ViewGroup) p).setClipChildren(false);
            }
            v.getViewTreeObserver().addOnPreDrawListener(this);
            build();
        }

        @Override public void onViewDetachedFromWindow(View v) { v.getViewTreeObserver().removeOnPreDrawListener(this); }

        private static Glass inside(View v) {
            for (ViewParent p = v.getParent(); p instanceof View; p = p.getParent())
                if (((View) p).getBackground() instanceof Glass) return (Glass) ((View) p).getBackground();
            return null;
        }

        private float r() {
            Rect b = getBounds();
            float max = Math.min(b.width(), b.height()) / 2f;
            return radius < 0 ? max : Math.min(max, radius * ui.dp);
        }

        @Override protected void onBoundsChange(Rect b) { build(); }

        /** 亮邊強度：越上層越亮。 */
        private float shine() { return lens ? .75f : clear ? .32f : level == 2 ? .53f : .47f; }

        /** 邊緣折射的寬度和強度（dp）。 */
        private float depth() { return lens ? 16 : clear ? 8 : level == 2 ? 22 : 14; }
        private float bend() { return lens ? 12 : clear ? 60 : level == 2 ? 30 : 21; }

        /** 實際使用的染色：卡片裡的按鈕比卡片淡，看起來浮在卡片上。 */
        private int fill() {
            if (!clear) return nested ? inner() : tint;
            int lift = 0x00FFFFFF;                       // 清玻璃不提亮
            return nested ? over(outer.fill(), lift) : lift;
        }

        /** 實際使用的模糊：清玻璃在背景圖上不模糊，在卡片裡跟卡片一樣。 */
        private float spread() { return !clear ? blur : nested ? outer.spread() : CLEAR_BLUR; }

        /** 先染 under 再疊 top，合成一層染色。 */
        private static int over(int under, int top) {
            float a = Color.alpha(under) / 255f, w = Color.alpha(top) / 255f, A = 1 - (1 - a) * (1 - w);
            if (A <= 0) return 0;
            int[] o = new int[3];
            int[] u = {Color.red(under), Color.green(under), Color.blue(under)}, t = {Color.red(top), Color.green(top), Color.blue(top)};
            for (int i = 0; i < 3; i++) o[i] = Math.round((u[i] * a * (1 - w) + t[i] * w) / A);
            return Color.argb(Math.round(A * 255), o[0], o[1], o[2]);
        }

        private void build() {
            Rect b = getBounds();
            int w = b.width(), h = b.height();
            node = null;
            if (w == 0 || h == 0) return;
            float r = r();
            clip.reset();
            clip.addRoundRect(0, 0, w, h, r, r, Path.Direction.CW);
            if (Build.VERSION.SDK_INT < 31 || source == null || host == null || !host.isAttachedToWindow()) return;
            node = new RenderNode("glass");
            node.setPosition(0, 0, w, h);
            float blur = spread();
            float radius = Math.max(.5f, (blur * ui.dp - .5f) / .57735f);   // Android 的模糊半徑換算成標準差是 0.577r + 0.5
            RenderEffect fx = blur > 0 ? RenderEffect.createBlurEffect(radius, radius, Shader.TileMode.CLAMP) : null;
            if (Build.VERSION.SDK_INT >= 33) {
                RuntimeShader s = new RuntimeShader(LENS);
                s.setFloatUniform("size", w, h);
                s.setFloatUniform("radius", r);
                s.setFloatUniform("depth", Math.min(r, depth() * ui.dp));
                s.setFloatUniform("bend", lens ? bend() * ui.dp : Math.min(Math.min(w, h) * .45f, bend() * ui.dp));
                s.setFloatUniform("rim", lens ? 1 : 0);
                s.setFloatUniform("sat", SATURATION);
                s.setFloatUniform("disp", DISPERSION);
                s.setFloatUniform("px", ui.dp);
                int t = fill();
                s.setFloatUniform("tint", Color.red(t) / 255f, Color.green(t) / 255f, Color.blue(t) / 255f, Color.alpha(t) / 255f);
                s.setFloatUniform("shine", shine());
                RenderEffect l = RenderEffect.createRuntimeShaderEffect(s, "src");
                fx = fx == null ? l : RenderEffect.createChainEffect(l, fx);
            }
            node.setRenderEffect(fx);
            record();
        }

        /** 每一幀畫之前重錄底下的內容（捲動時位置會變）。只更新 RenderNode、不 invalidate，畫面靜止時不耗電。 */
        @Override public boolean onPreDraw() { if (node != null && host.isShown()) record(); return true; }

        private void record() {
            if (node == null || opaque || source.getWidth() == 0) return;
            host.getLocationInWindow(here);
            source.getLocationInWindow(there);
            // 自己被放大時以中心對齊，底下的內容跟著放大，像透鏡一樣
            float ox = there[0] - here[0] + host.getWidth() * (1 - host.getScaleX()) / 2, oy = there[1] - here[1] + host.getHeight() * (1 - host.getScaleY()) / 2;
            RecordingCanvas c = node.beginRecording();
            try {
                c.translate(ox, oy);
                source.draw(c);
            } finally { node.endRecording(); }
        }

        /** 疊在別的玻璃上時的底色：比外層亮一點，看得出是一顆按鈕。 */
        private int inner() { return tint == ui.glass ? (ui.dark ? 0x14FFFFFF : 0xA6FFFFFF) : tint; }

        @Override public void draw(Canvas c) {
            Rect b = getBounds();
            float w = b.width(), h = b.height(), r = r(), d = ui.dp;
            if (w == 0 || h == 0) return;
            boolean live = node != null && !opaque && c.isHardwareAccelerated();
            if (live && Build.VERSION.SDK_INT >= 33) c.drawRenderNode(node);   // 折射、染色、高光都在著色器裡
            else {
                if (live) { c.save(); c.clipPath(clip); c.drawRenderNode(node); c.restore(); }
                paint.setShader(null);
                paint.setStyle(Paint.Style.FILL);
                // 取不到背景（懸浮窗）或在玻璃裡：半透明；做得出模糊：照原染色；做不出來的外層：不透明底色
                paint.setColor(source == null ? inner() : live || lens || nested ? fill() : tint == ui.glass || tint == ui.glassTop || clear ? ui.solid : tint | 0xFF000000);
                c.drawRoundRect(0, 0, w, h, r, r, paint);
                if (!ui.dark) {                          // 淺色模式（只剩懸浮窗）白邊看不出來，外面再加一圈很淡的暗邊
                    paint.setStyle(Paint.Style.STROKE);
                    paint.setStrokeWidth(d);
                    paint.setColor(0x1F000000);
                    c.drawRoundRect(d / 2, d / 2, w - d / 2, h - d / 2, r, r, paint);
                    paint.setStyle(Paint.Style.FILL);
                }
                paint.setStyle(Paint.Style.STROKE);      // 整圈細亮邊
                paint.setStrokeWidth(d);
                paint.setColor(Color.argb(Math.round(255 * Math.min(1, shine() * .9f)), 255, 255, 255));
                c.drawRoundRect(d / 2, d / 2, w - d / 2, h - d / 2, r - d / 2, r - d / 2, paint);
            }
            if (press > .004f) {                         // 按住時整塊亮起來
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.argb(Math.round(255 * (ui.dark ? .16f : .22f) * Math.min(1, press)), 255, 255, 255));
                c.drawRoundRect(0, 0, w, h, r, r, paint);
            }
        }

        @Override public boolean isStateful() { return true; }

        @Override protected boolean onStateChange(int[] state) {
            boolean down = false;
            for (int a : state) if (a == android.R.attr.state_pressed) down = true;
            if (host == null || !host.hasOnClickListeners()) down = false;
            if (down || pressSpring.target != 0) pressSpring.to(down ? 1 : 0);
            return false;
        }

        // 透明度 1 才有陰影。取得到背景時玻璃本身不透明（裡面是模糊過的背景圖），陰影不會透出來；懸浮窗不投影
        @Override public void getOutline(Outline o) { o.setRoundRect(getBounds(), r()); o.setAlpha(source != null && !lens && !clear && !ui.overGame ? 1 : 0); }
        @Override public void setAlpha(int a) {}
        @Override public void setColorFilter(ColorFilter f) {}
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** 背景圖，置中裁切。深色模式稍微壓暗。 */
    static final class Backdrop extends View {
        private static java.lang.ref.WeakReference<Bitmap> cache = new java.lang.ref.WeakReference<>(null);
        private final Ui ui;
        private final Paint p = new Paint(Paint.FILTER_BITMAP_FLAG);
        private final Bitmap photo;
        private final Rect from = new Rect();
        private final RectF to = new RectF();

        Backdrop(Ui ui) {
            super(ui.c);
            this.ui = ui;
            Bitmap b = cache.get();
            if (b == null) {
                BitmapFactory.Options o = new BitmapFactory.Options();
                int screen = Math.max(ui.c.getResources().getDisplayMetrics().widthPixels, ui.c.getResources().getDisplayMetrics().heightPixels);
                o.inSampleSize = screen < 1300 ? 2 : 1;
                o.inScaled = false;
                b = BitmapFactory.decodeResource(ui.c.getResources(), R.drawable.wallpaper, o);
                cache = new java.lang.ref.WeakReference<>(b);
            }
            photo = b;
        }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), bw = photo.getWidth(), bh = photo.getHeight();
            float scale = Math.max(w / bw, h / bh), cw = w / scale, ch = h / scale;
            float left = (bw - cw) / 2, top = Math.max(0, Math.min(bh - ch, bh * .34f - ch * .34f));   // 橫屏時保留畫面上方的主體
            from.set(Math.round(left), Math.round(top), Math.round(left + cw), Math.round(top + ch));
            to.set(0, 0, w, h);
            c.drawBitmap(photo, from, to, p);
            // 背景不壓暗（APP 2.0 調出的參數），文字靠陰影
        }
    }
}
