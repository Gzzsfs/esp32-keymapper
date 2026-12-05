package com.diy.keymapper;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.*;

/** 三個分頁：控制（連線和啟動）、遊戲（選鍵位）、設定。細項放在底部面板。 */
public class MainActivity extends Activity implements UsbLink.Listener {
    private final Handler h = new Handler(Looper.getMainLooper());
    private UsbLink usb;
    private Store store;
    private Ui ui;
    private FrameLayout root, stage;                     // stage = 玻璃底下的內容：背景和分頁
    private View backdrop, dim;
    private Ui.Pill pill;
    private static final int TABS = 2;                  // 控制、設定；遊戲改成從控制頁點名稱打開
    private final ScrollView[] pages = new ScrollView[TABS];
    private final FrameLayout[] roots = new FrameLayout[TABS];   // 每個分頁一層，推入的頁面也放在這裡
    private final LinearLayout[] tabs = new LinearLayout[TABS];
    private LinearLayout dock, items;
    private GlassView sync, sheet, bar, lens;
    private DragFrame sheetFrame, detail, tabFrame;
    private FrameLayout cover, gameSlot;                // cover = 遊戲切換頁；gameSlot = 控制頁放遊戲卡片的位置
    private LinearLayout coverList;
    private View gameTile;
    private Spring sheetMove, push, pos, lift, syncShow, flip, zoom, swap;
    private boolean syncOn, lifted;
    private int shown = -1;
    private Profile sheetGame;
    private ChainView chain;
    private TextView state, stateDetail, mode, syncText;
    private Button write, read;
    private boolean waiting, land;
    private java.util.function.IntConsumer keyWait;      // 正在等鍵盤按鍵（選呼出游標的鍵）
    private int tab, insetTop, insetBottom;

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            usb.poll();
            if (keyWait != null && usb.connected()) usb.send(UsbLink.SET_EDIT, (byte) 1);   // 板子 3 秒沒收到會自己退出
            onStatus();
            h.postDelayed(this, 1000);
        }
    };

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        usb = UsbLink.get(this);
        store = Store.get(this);
        ui = new Ui(this, true);                          // 背景圖偏暗，介面一律用白字和透明玻璃
        tab = b == null ? 0 : Math.max(0, Math.min(TABS - 1, b.getInt("tab")));
        setContentView(layout());
        int f = View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION;
        root.setSystemUiVisibility(f);
        if (Build.VERSION.SDK_INT >= 29) getWindow().setNavigationBarContrastEnforced(false);
        root.setOnApplyWindowInsetsListener((v, in) -> {
            insets(in.getSystemWindowInsetLeft(), in.getSystemWindowInsetTop(), in.getSystemWindowInsetRight(), in.getSystemWindowInsetBottom());
            return in.consumeSystemWindowInsets();
        });
        if (b == null && Build.VERSION.SDK_INT >= 33) requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, 1);
    }

    @Override protected void onSaveInstanceState(Bundle b) { super.onSaveInstanceState(b); b.putInt("tab", tab); }
    @Override protected void onResume() { super.onResume(); build(); usb.add(this); usb.connect(true); h.post(tick); }
    @Override protected void onPause() { h.removeCallbacksAndMessages(null); usb.remove(this); waiting = false; super.onPause(); }
    @Override public void onBackPressed() {
        if (sheet != null) closeSheet(0);
        else if (cover != null) closeSwitcher();
        else if (detail != null) pop(0);
        else if (tab != 0) show(0);
        else super.onBackPressed();
    }

    // ------------------------------------------------------------ 骨架

    private View layout() {
        root = new FrameLayout(this);
        stage = new FrameLayout(this);
        backdrop = new GlassView.Backdrop(ui);
        ui.wall = backdrop;
        stage.addView(backdrop, new FrameLayout.LayoutParams(-1, -1));
        int width = Math.min(getResources().getDisplayMetrics().widthPixels, ui.px(560));
        for (int i = 0; i < TABS; i++) {
            roots[i] = new FrameLayout(this);
            pages[i] = scroller();
            roots[i].addView(pages[i], new FrameLayout.LayoutParams(width, -1, Gravity.CENTER_HORIZONTAL));
            stage.addView(roots[i], new FrameLayout.LayoutParams(-1, -1));
        }
        root.addView(stage, new FrameLayout.LayoutParams(-1, -1));

        // 橫屏高度不夠，寫入提示和標籤列排成一行
        land = getResources().getDisplayMetrics().widthPixels > getResources().getDisplayMetrics().heightPixels;
        dock = land ? ui.line() : ui.column();
        dock.setGravity(Gravity.CENTER);
        dock.setClipChildren(false);
        dock.setClipToPadding(false);
        // 鍵位還沒寫入時才出現，浮在標籤列上方
        sync = new GlassView(ui, stage, -1, ui.glassTop).floating();
        LinearLayout row = ui.line();
        row.setPadding(ui.px(20), ui.px(5), ui.px(5), ui.px(5));
        syncText = ui.text("", 15, ui.text, true);
        row.addView(syncText, Ui.lp(0, -2, 1));
        read = ui.button("讀回", false, this::readBack);
        GlassView.springy(read);
        row.addView(read);
        LinearLayout.LayoutParams gap = Ui.lp(-2, -2, 0);
        gap.leftMargin = ui.px(6);
        write = ui.button("寫入", true, this::send);
        GlassView.springy(write);
        row.addView(write, gap);
        sync.addView(row);
        LinearLayout.LayoutParams sp = Ui.lp(Math.min(width - ui.px(40), ui.px(340)), -2, 0);
        if (land) sp.rightMargin = ui.px(10); else sp.bottomMargin = ui.px(10);
        dock.addView(sync, sp);
        sync.setVisibility(View.GONE);
        syncShow = new Spring(.4f, .7f, .002f, v -> {
            sync.setAlpha(Math.max(0, Math.min(1, v)));
            sync.setScaleX(.86f + .14f * v);
            sync.setScaleY(.86f + .14f * v);
            sync.setTranslationY((1 - v) * ui.px(18));
        });

        dock.addView(tabBar(), Ui.lp(-2, -2, 0));
        root.addView(dock, new FrameLayout.LayoutParams(-1, -2, Gravity.BOTTOM));
        insets(0, 0, 0, 0);
        return root;
    }

    private BounceScroll scroller() {
        BounceScroll v = new BounceScroll(this);
        v.setVerticalFadingEdgeEnabled(true);             // 內容滑到狀態列下方時淡出
        v.setFadingEdgeLength(ui.px(28));
        v.setClipToPadding(false);                        // 卡片的投影會伸進左右留白，不能被裁掉
        v.setClipChildren(false);
        return v;
    }

    // ------------------------------------------------------------ 標籤列：按住會浮起一片透鏡，可以左右拖到其他分頁

    private View tabBar() {
        int tw = ui.px(92), pad = ui.px(5);
        tabFrame = new DragFrame(this);
        tabFrame.setClipChildren(false);
        bar = new GlassView(ui, stage, -1, ui.glassTop).floating();
        FrameLayout track = new FrameLayout(this);
        track.setPadding(pad, pad, pad, pad);
        track.setClipChildren(false);
        track.setClipToPadding(false);
        bar.setClipChildren(false);
        pill = new Ui.Pill(3, ui.dark ? 0x2EFFFFFF : 0x1A000000, pad, 0);   // 平常的選取底色
        track.setBackground(pill);
        items = ui.line();
        int[] icons = {R.drawable.ic_link, R.drawable.ic_tune};
        String[] names = {"控制", "設定"};
        for (int i = 0; i < TABS; i++) {
            int k = i;
            tabs[i] = ui.iconButton(icons[i], names[i], ui.text, () -> show(k));   // 只給無障礙服務用，觸控由 tabFrame 處理
            tabs[i].setBackground(null);
            items.addView(tabs[i], Ui.lp(tw, -2, 0));
        }
        // 透鏡放在圖示下面，折射的是背景照片；滑過的圖示自己放大，看起來像被透鏡放大
        lens = new GlassView(ui, stage, -1, ui.dark ? 0x00FFFFFF : 0x66FFFFFF).lens();   // 清玻璃，不提亮
        lens.setAlpha(1);                                 // 選取的分頁平常就有一片透鏡，按住時放大
        track.addView(lens, new FrameLayout.LayoutParams(tw, -1));
        track.addView(items, new FrameLayout.LayoutParams(-2, -1));   // 兩個都 MATCH_PARENT，FrameLayout 才會把透鏡量成標籤列內側的高度
        bar.addView(track);
        tabFrame.addView(bar, new FrameLayout.LayoutParams(-2, -2));

        pos = new Spring(.34f, .78f, .002f, v -> {
            pill.set(v, pill.alpha);
            lens.setTranslationX(v * tw);
            float stretch = Math.min(.16f, Math.abs(pos.velocity) * .025f);   // 移動越快拉得越長
            float base = 1 + .2f * lift.value;
            lens.setScaleX(base * (1 + stretch));
            lens.setScaleY(base * (1 - stretch * .5f));
            magnify();
            int n = Math.max(0, Math.min(TABS - 1, Math.round(v)));
            if (n != shown) {
                shown = n;
                for (int i = 0; i < TABS; i++) Ui.recolor(tabs[i], i == n ? ui.accent : ui.text);
                if (lifted) Ui.tick(tabFrame);
            }
        });
        lift = new Spring(.3f, .65f, .002f, v -> {
            pill.set(pill.pos, 0);
            lens.setScaleX(1 + .2f * v);
            lens.setScaleY(1 + .2f * v);
            magnify();
        });
        tabFrame.drag = new DragFrame.Drag() {
            float offset;
            float at(float x) { return (x - bar.getLeft() - pad - tw / 2f) / tw; }
            @Override public boolean grab(float x, float y) {
                lifted = true;
                lift.to(1);
                int k = Math.max(0, Math.min(TABS - 1, Math.round(at(x))));
                if (k != Math.round(pos.target)) pos.to(k);  // 按到別的分頁：透鏡先滑過去
                offset = pos.target - at(x);
                return true;
            }
            @Override public void move(float x, float y, float dx, float dy) {
                float t = at(x) + offset;
                if (t < 0) t = -Spring.rubber(-t * tw, bar.getWidth()) / tw;
                else if (t > TABS - 1) t = TABS - 1 + Spring.rubber((t - TABS + 1) * tw, bar.getWidth()) / tw;
                pos.to(t);
            }
            @Override public void end(float vx, float vy) {
                lifted = false;
                int k = Math.max(0, Math.min(TABS - 1, Math.round(pos.target + vx / tw * .06f)));
                pos.to(k);
                lift.to(0);
                show(k);
            }
        };
        pos.snap(tab);
        lift.snap(0);
        return tabFrame;
    }

    /** 透鏡浮起時，它正下方的圖示跟著放大。 */
    private void magnify() {
        if (lift == null || pos == null) return;
        for (int i = 0; i < TABS; i++) {
            float k = 1 + .14f * lift.value * Math.max(0, 1 - Math.abs(i - pos.value));
            tabs[i].setScaleX(k);
            tabs[i].setScaleY(k);
        }
    }

    private void insets(int l, int t, int r, int b) {
        insetTop = t;
        insetBottom = b;
        if (detail != null) { ScrollView d = (ScrollView) detail.getChildAt(0); d.setPadding(ui.px(20) + l, 0, ui.px(20) + r, 0); pad(d.getChildAt(0)); }
        for (ScrollView p : pages) { p.setPadding(ui.px(20) + l, 0, ui.px(20) + r, 0); if (p.getChildCount() > 0) pad(p.getChildAt(0)); }
        dock.setPadding(l, ui.px(12), r, Math.max(b, ui.px(8)) + ui.px(8));
    }

    /** 上下留白放在內容裡，捲動時才會從狀態列和玻璃底下穿過。 */
    private void pad(View content) { content.setPadding(0, insetTop + ui.px(land ? 8 : 20), 0, insetBottom + ui.px(land ? 96 : 164)); }

    private void show(int k) {
        int from = tab;
        boolean change = k != from;
        if (change && detail != null) dropDetail();
        if (change && cover != null) dropSwitcher();
        if (flip != null) { flip.stop(); settle(); }
        tab = k;
        for (int i = 0; i < TABS; i++) {
            roots[i].setVisibility(i == k || change && i == from ? View.VISIBLE : View.GONE);
            tabs[i].setSelected(i == k);
        }
        if (!lifted && Math.round(pos.target) != k) pos.to(k);
        if (!change) return;
        // 視差推入：新頁從標籤的方向整頁推進來，舊頁只往反方向退三成並淡出；背景圖不動（用 design/tab-motion.html 選的）
        View in = roots[k], out = roots[from];
        in.bringToFront();                               // 新頁要蓋在舊頁上面，往左切時也一樣
        float d = (k > from ? 1 : -1) * Math.max(1, root.getWidth());
        flip = new Spring(.5f, 1, .001f, p -> {
            in.setTranslationX(d * (1 - p));
            out.setTranslationX(-.3f * d * p);
            out.setAlpha(Math.max(0, 1 - p));            // 一路淡到全透明，結束時藏起來才不會突然消失
        });
        flip.snap(0);
        flip.then(this::settle).to(1);
    }

    /** 換頁動畫結束或被打斷：藏起舊分頁，全部歸位。 */
    private void settle() {
        flip = null;
        for (int i = 0; i < TABS; i++) {
            View v = roots[i];
            v.setTranslationX(0);
            v.setScaleX(1);
            v.setScaleY(1);
            v.setAlpha(1);
            v.setVisibility(i == tab ? View.VISIBLE : View.GONE);
        }
    }

    private LinearLayout page(int i) {
        LinearLayout l = ui.column();
        l.setClipChildren(false);
        pad(l);
        int y = pages[i].getScrollY();
        pages[i].removeAllViews();
        pages[i].addView(l, new FrameLayout.LayoutParams(-1, -2));
        pages[i].post(() -> pages[i].scrollTo(0, y));
        return l;
    }

    private void title(LinearLayout to, String s, View action) {
        LinearLayout row = ui.line();
        row.setPadding(ui.px(4), 0, 0, ui.px(16));
        row.setMinimumHeight(ui.px(64));
        TextView t = ui.onWall(s, 34, true);
        t.setLetterSpacing(-.01f);
        row.addView(t, Ui.lp(0, -2, 1));
        if (action != null) row.addView(action, Ui.lp(ui.px(48), ui.px(48), 0));
        to.addView(row);
    }

    private void build() {
        buildControl();
        buildSettings();
        if (cover != null) fillSwitcher();
        show(tab);
        onStatus();
    }

    private void choose(int i) { store.selected = i; store.save(); build(); }
    private void changed() { store.save(); onStatus(); }

    // ------------------------------------------------------------ 控制

    private GlassView tile(LinearLayout content) {
        GlassView g = new GlassView(ui, backdrop, 25, ui.glass);
        content.setPadding(ui.px(20), ui.px(18), ui.px(20), ui.px(18));
        g.addView(content, new FrameLayout.LayoutParams(-1, -1));
        return g;
    }

    private void buildControl() {
        LinearLayout l = page(0);
        title(l, "鍵鼠映射", null);

        LinearLayout link = ui.column();
        state = ui.text("", 22, ui.text, true);
        stateDetail = ui.text("", 15, ui.text, false);
        stateDetail.setPadding(0, ui.px(2), 0, 0);
        chain = new ChainView(ui);
        LinearLayout.LayoutParams cp = Ui.lp(-1, -2, 0);
        cp.topMargin = ui.px(18);
        link.addView(state);
        link.addView(stateDetail);
        link.addView(chain, cp);
        l.addView(tile(link), Ui.lp(-1, -2, 0));

        gameSlot = new FrameLayout(this);               // 換遊戲時新舊卡片在這裡疊著做視差推入
        gameSlot.setClipChildren(false);
        if (swap != null) swap.stop();
        gameTile = gameTile(store.current(), -1);
        gameSlot.addView(gameTile, new FrameLayout.LayoutParams(-1, -2));
        LinearLayout.LayoutParams pp = Ui.lp(-1, -2, 0);
        pp.topMargin = ui.px(12);
        l.addView(gameSlot, pp);

        boolean allowed = Settings.canDrawOverlays(this), running = OverlayService.running;
        Button start = ui.button(!allowed ? "允許顯示懸浮窗" : running ? "停止懸浮球" : "啟動懸浮球", !running, this::toggleOverlay);
        start.setTextSize(18);
        start.setMinHeight(ui.px(56));
        GlassView.springy(start);
        LinearLayout.LayoutParams sp = Ui.lp(-1, -2, 0);
        sp.topMargin = ui.px(20);
        l.addView(start, sp);
        TextView hint = ui.text(!allowed ? "懸浮球和遊戲游標要顯示在遊戲上方，需要這項權限。"
                : running ? "進入遊戲後點懸浮球，就能調整鍵位。" : "啟動後再進入遊戲。", 15, ui.text, false);
        hint.setTextColor(0xFFFFFFFF);
        hint.setShadowLayer(6 * ui.dp, 0, ui.dp, 0x73000000);
        hint.setGravity(Gravity.CENTER);
        hint.setPadding(0, ui.px(10), 0, 0);
        l.addView(hint, Ui.lp(-1, -2, 0));
    }

    // ------------------------------------------------------------ 遊戲卡片：控制頁一張，切換頁每個遊戲一張，版面相同

    /** at = -1：控制頁那張，點了打開切換頁；否則是切換頁第 at 個遊戲，點了選用。 */
    private GlassView gameTile(Profile p, int at) {
        boolean main = at < 0, on = main || at == store.selected;
        LinearLayout game = ui.column(), head = ui.line();
        head.setMinimumHeight(ui.px(36));
        if (!main && on) {
            ImageView check = ui.icon(R.drawable.ic_check, ui.accent);
            LinearLayout.LayoutParams cp = Ui.lp(ui.px(22), ui.px(22), 0);
            cp.rightMargin = ui.px(8);
            head.addView(check, cp);
        }
        TextView name = ui.text(p.name, 20, on && !main ? ui.accent : ui.text, true);
        name.setSingleLine();
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        name.setMaxWidth(ui.px(main ? 220 : 200));
        head.addView(name, Ui.lp(-2, -2, 0));
        if (main) {
            ImageView more = ui.icon(R.drawable.ic_chevron, ui.text);
            LinearLayout.LayoutParams mp = Ui.lp(ui.px(20), ui.px(20), 0);
            mp.leftMargin = ui.px(4);
            head.addView(more, mp);
        }
        head.addView(new Space(this), Ui.lp(0, 1, 1));
        if (main) {
            mode = ui.text("", 15, ui.text, false);
            mode.setPadding(ui.px(12), 0, 0, 0);
            head.addView(mode);
        } else {
            head.addView(ui.text(p.nodes.size() + " 個按鍵", 15, ui.sub, false));
            ImageView tune = ui.icon(R.drawable.ic_tune, ui.accent);
            tune.setContentDescription(p.name + " 的設定");
            tune.setBackground(ui.ripple(0, 999));
            int pad = ui.px(9);
            tune.setPadding(pad, pad, pad, pad);
            tune.setOnClickListener(v -> gameSheet(p));
            LinearLayout.LayoutParams tp = Ui.lp(ui.px(42), ui.px(42), 0);
            tp.setMargins(ui.px(4), -ui.px(8), -ui.px(10), -ui.px(8));
            head.addView(tune, tp);
        }
        game.addView(head);
        LinearLayout.LayoutParams mp = Ui.lp(-1, -2, 0);
        mp.topMargin = ui.px(14);
        game.addView(ui.clear(new MapView(ui, p), 18), mp);
        GlassView t = tile(game);
        if (main) {
            t.setOnClickListener(v -> openSwitcher());
            t.setContentDescription("目前遊戲：" + p.name + "，點一下切換遊戲");
        } else {
            t.setOnClickListener(v -> { Ui.tick(v); pick(at); });
            t.setContentDescription(p.name + (on ? "，使用中" : "，點一下使用"));
        }
        GlassView.springy(t);
        return t;
    }

    // ------------------------------------------------------------ 遊戲切換頁：縮放推入，選好後控制頁的卡片用視差推入換掉

    private void openSwitcher() {
        if (cover != null || tab != 0) return;
        FrameLayout host = roots[0];
        ScrollView under = pages[0];
        cover = new FrameLayout(this);
        cover.setClipChildren(false);
        BounceScroll sc = scroller();
        LinearLayout l = ui.column();
        l.setClipChildren(false);
        pad(l);
        l.addView(new Space(this), Ui.lp(-1, ui.px(48), 0));
        GlassView add = new GlassView(ui, backdrop, -1, ui.glassTop).floating().clear();
        add.addView(ui.icon(R.drawable.ic_plus, ui.text), new FrameLayout.LayoutParams(ui.px(24), ui.px(24), Gravity.CENTER));
        add.setContentDescription("新增遊戲");
        add.setOnClickListener(v -> ask("新增遊戲", "", n -> { Profile g = Profile.defaults(n); g.toggleCode = store.toggleCode; store.profiles.add(g); pick(store.profiles.size() - 1); }));
        GlassView.springy(add);
        title(l, "選擇遊戲", add);
        coverList = ui.column();
        coverList.setClipChildren(false);
        l.addView(coverList, Ui.lp(-1, -2, 0));
        TextView t = ui.onWall("點卡片使用這套鍵位，點右上的圖示改名、複製、刪除或調整設定。", 15, false);
        t.setPadding(ui.px(16), ui.px(12), ui.px(16), 0);
        l.addView(t);
        sc.addView(l, new FrameLayout.LayoutParams(-1, -2));
        sc.setPadding(under.getPaddingLeft(), 0, under.getPaddingRight(), 0);
        cover.addView(sc, new FrameLayout.LayoutParams(under.getLayoutParams()));
        GlassView back = new GlassView(ui, backdrop, -1, ui.glassTop).floating().clear();
        back.addView(ui.icon(R.drawable.ic_back, ui.text), new FrameLayout.LayoutParams(ui.px(24), ui.px(24), Gravity.CENTER));
        back.setContentDescription("返回");
        back.setOnClickListener(v -> closeSwitcher());
        GlassView.springy(back);
        FrameLayout.LayoutParams bp = new FrameLayout.LayoutParams(ui.px(48), ui.px(48));
        bp.leftMargin = ui.px(16) + Math.max(0, (host.getWidth() - under.getWidth()) / 2);
        bp.topMargin = insetTop + ui.px(land ? 4 : 10);
        cover.addView(back, bp);
        host.addView(cover, new FrameLayout.LayoutParams(-1, -1));
        fillSwitcher();
        // 縮放推入：切換頁從 90% 放大進來，控制頁放大到 108% 同時淡出
        zoom = zoomSpring(.85f);
        zoom.snap(0);
        zoom.to(1);
    }

    private Spring zoomSpring(float damping) {
        FrameLayout c = cover;
        ScrollView under = pages[0];
        return new Spring(.45f, damping, .001f, p -> {
            float q = Math.max(0, Math.min(1, p));
            c.setScaleX(1 - .1f * (1 - p));
            c.setScaleY(1 - .1f * (1 - p));
            c.setAlpha(q);
            under.setScaleX(1 + .08f * p);
            under.setScaleY(1 + .08f * p);
            under.setAlpha(Math.max(0, 1 - q * 1.5f));
        });
    }

    private void fillSwitcher() {
        coverList.removeAllViews();
        for (int i = 0; i < store.profiles.size(); i++) {
            LinearLayout.LayoutParams lp = Ui.lp(-1, -2, 0);
            if (i > 0) lp.topMargin = ui.px(12);
            coverList.addView(gameTile(store.profiles.get(i), i), lp);
        }
    }

    /** 關掉切換頁：反向縮放回控制頁，不回彈。 */
    private void closeSwitcher() {
        if (cover == null) return;
        FrameLayout c = cover;
        float v = zoom.value, speed = zoom.velocity;
        zoom.stop();
        zoom = zoomSpring(1);
        zoom.value = v;
        zoom.then(() -> { if (c == cover) dropSwitcher(); }).to(0, speed);
    }

    private void dropSwitcher() {
        if (zoom != null) zoom.stop();
        ((ViewGroup) cover.getParent()).removeView(cover);
        cover = null;
        coverList = null;
        View u = pages[0];
        u.setScaleX(1);
        u.setScaleY(1);
        u.setAlpha(1);
    }

    private void pick(int i) {
        boolean change = i != store.selected;
        store.selected = i;
        store.save();
        closeSwitcher();
        if (!change) return;
        buildSettings();                                // 呼出游標按鍵的衝突提示跟著遊戲變
        onStatus();
        h.postDelayed(this::swapGame, 160);             // 等控制頁浮現一點再推，才看得到
    }

    /** 視差推入：新卡片從右邊整個推進來，舊卡片往左退三成並淡出。 */
    private void swapGame() {
        if (gameSlot == null) return;
        if (swap != null) swap.stop();
        for (int k = gameSlot.getChildCount() - 1; k >= 0; k--)   // 上一次還沒推完的直接收掉
            if (gameSlot.getChildAt(k) != gameTile) gameSlot.removeViewAt(k);
        View old = gameTile;
        old.setTranslationX(0);
        old.setAlpha(1);
        View nu = gameTile(store.current(), -1);
        gameSlot.addView(nu, new FrameLayout.LayoutParams(-1, -2));
        gameTile = nu;
        onStatus();
        float w = Math.max(1, root.getWidth());
        FrameLayout slot = gameSlot;
        swap = new Spring(.5f, 1, .001f, p -> {
            nu.setTranslationX(w * (1 - p));
            old.setTranslationX(-.3f * w * p);
            old.setAlpha(Math.max(0, 1 - p));
        });
        swap.snap(0);
        swap.then(() -> slot.removeView(old)).to(1);
    }

    private void gameSheet(Profile p) {
        LinearLayout set = openSheet(p.name);
        sheetGame = p;
        if (p.lookOn) ui.lookSettings(set, p, this::changed);
        if (p.joyOn) ui.toggle(set, "Shift 奔跑", "給輪盤正上方有奔跑鈕的遊戲用。開啟後到遊戲裡的編輯畫面對準位置。", p.sprintOn, v -> { p.sprintOn = v; changed(); });
        if (p.joyOn) ui.slider(set, "奔跑時斜向角度", "%.0f°", p.sprintAngle, 0, 80, false, v -> p.sprintAngle = Math.round(v), this::changed);
        LinearLayout row = ui.line();
        Button rename = ui.button("改名", false, () -> ask("改名", p.name, s -> { p.name = s; store.save(); closeSheet(0); build(); }));
        Button copy = ui.button("複製", false, () -> {
            Profile k = new Profile();
            k.copyFrom(p);
            k.name = p.name + " 副本";
            int at = store.profiles.indexOf(p) + 1;
            store.profiles.add(at, k);
            closeSheet(0);
            choose(at);
        });
        Button delete = ui.button("刪除", false, () -> delete(p));
        delete.setTextColor(ui.danger);
        delete.setVisibility(store.profiles.size() > 1 ? View.VISIBLE : View.GONE);
        for (Button b : new Button[]{rename, copy, delete}) {
            LinearLayout.LayoutParams lp = Ui.lp(0, -2, 1);
            lp.setMargins(ui.px(3), 0, ui.px(3), 0);
            row.addView(b, lp);
        }
        row.setPadding(0, ui.px(12), 0, 0);
        set.addView(row);
    }

    private void delete(Profile g) {
        new AlertDialog.Builder(this).setTitle("刪除「" + g.name + "」？").setMessage("這套鍵位會從手機移除，無法復原。")
                .setNegativeButton("取消", null).setPositiveButton("刪除", (d, w) -> {
                    Profile now = store.current();
                    store.profiles.remove(g);
                    closeSheet(0);
                    choose(Math.max(0, store.profiles.indexOf(now)));
                }).show().getButton(AlertDialog.BUTTON_POSITIVE).setTextColor(ui.danger);
    }

    /** 按鍵盤上的鍵（板子在編輯模式才會回報按鍵），或從清單點選。左鍵要用來點畫面、滾輪沒有按住狀態，所以不能用。 */
    private void pickToggle() {
        java.util.List<Integer> codes = new java.util.ArrayList<>();
        java.util.List<String> names = new java.util.ArrayList<>();
        for (java.util.Map.Entry<Integer, String> e : Keys.ALL.entrySet())
            if (toggleAllowed(e.getKey())) { codes.add(e.getKey()); names.add(e.getValue()); }
        boolean live = usb.connected();
        AlertDialog d = new AlertDialog.Builder(this).setTitle(live ? "按一下鍵盤上要用的鍵，或從清單選" : "從清單選（接上 S3-B 後也可以直接按鍵盤）")
                .setNegativeButton("取消", null)
                .setSingleChoiceItems(names.toArray(new String[0]), codes.indexOf(store.toggleCode), (x, k) -> { x.dismiss(); setToggle(codes.get(k)); })
                .create();
        keyWait = c -> { d.dismiss(); setToggle(c); };
        d.setOnDismissListener(x -> { keyWait = null; if (usb.connected()) usb.send(UsbLink.SET_EDIT, (byte) 0); });
        d.show();
        if (live) usb.send(UsbLink.SET_EDIT, (byte) 1);
    }

    private static boolean toggleAllowed(int code) { return code != 0 && code != Keys.MOUSE_LEFT && code < 0xF5; }

    private void setToggle(int code) {
        boolean synced = usb.onBoard(store.current());
        store.setToggle(code);
        if (synced) send();                             // 板子上原本就是這份，直接更新；網頁改過時留給使用者決定
        buildSettings();
        onStatus();
        toast("按「" + Keys.name(code) + "」顯示／隱藏遊戲游標");
    }

    @Override public void onKey(int code, boolean down) {
        if (keyWait != null && down && toggleAllowed(code)) keyWait.accept(code);
    }

    // ------------------------------------------------------------ 設定

    private void buildSettings() {
        LinearLayout l = page(1);
        title(l, "設定", null);
        int[] bubble = {28, 36, 48};
        String[] sizes = {"小", "中", "大"};
        LinearLayout over = ui.card(l);
        ui.segments(over, "懸浮球大小", sizes, index(bubble, store.bubbleSize), k -> { store.bubbleSize = bubble[k]; overlayChanged(); });
        ui.slider(over, "懸浮球不透明度", "%.0f%%", store.bubbleAlpha * 100, 20, 100, false, v -> store.bubbleAlpha = v / 100, this::overlayChanged);
        ui.slider(over, "遊戲游標大小", "%.0f dp", store.cursorSize, 16, 80, false, v -> store.cursorSize = Math.round(v), this::overlayChanged);
        int[] fps = {60, 90, 120};
        ui.segments(over, "遊戲游標幀率", new String[]{"60", "90", "120"}, index(fps, store.cursorFps), k -> { store.cursorFps = fps[k]; overlayChanged(); });
        ui.note(over, "螢幕不支援的幀率會自動降到螢幕的最高刷新率。", ui.sub);
        String key = Keys.name(store.toggleCode);
        Button pick = action(over, "呼出游標的按鍵　[ " + key + " ]", ui.text, this::pickToggle);
        pick.setCompoundDrawablesRelativeWithIntrinsicBounds(null, null, chevron(), null);
        ui.note(over, "按一下顯示遊戲游標，再按一次隱藏，所有遊戲共用。鍵盤沒有 ` 鍵時改成別的鍵。", ui.sub);
        java.util.List<String> clash = new java.util.ArrayList<>();
        for (Profile g : store.profiles) if (g.uses(store.toggleCode).size() > 1) clash.add(g.name);
        if (!clash.isEmpty()) ui.note(over, "⚠ 這個鍵在「" + String.join("」「", clash) + "」也綁了別的功能，按下時會一起觸發", ui.warn);
        space(l);
        LinearLayout look = ui.card(l);
        ui.toggle(look, "降低透明度", null, store.opaque, v -> { GlassView.opaque = store.opaque = v; overlayChanged(); refresh(root); });
        space(l);
        LinearLayout help = ui.card(l);
        help(help, "開始使用", "1. 在「控制」分頁點遊戲名稱，選好鍵位。\n2. 在「控制」分頁啟動懸浮球。\n3. 進入遊戲，點懸浮球調整鍵位，最後按保存。\n\n懸浮球會擋住它下面的觸控，請拖到沒有按鍵的位置。");
        ui.divider(help);
        help(help, "遊戲游標", "按 " + key + " 顯示箭頭，再按一次隱藏。箭頭每次從同一個位置出現（預設畫面中心，可在編輯畫面拖動「游標」十字）。顯示時左鍵點擊或拖曳，移動輪盤和其他按鍵照常可用，視角暫停。按鍵可在「設定」更改。");
        ui.divider(help);
        help(help, "多功能按鍵", "在編輯畫面按「多功能」新增。短按：點一下按鍵位置。長按：手指按住不放，用鼠標拖向要選的東西（像 GTA 的武器輪盤），放開按鍵就選取。選單半徑和靈敏度在按鍵的設定裡調。");
        ui.divider(help);
        help(help, "Shift 奔跑", "在遊戲的設定裡開啟，再到編輯畫面上下拖動奔跑鈕，對準遊戲的圖示。按住 Shift 和前進鍵奔跑。");

    }

    private void space(LinearLayout l) { l.addView(new Space(this), Ui.lp(-1, ui.px(16), 0)); }

    private static void refresh(View v) {
        v.invalidate();
        if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) refresh(((ViewGroup) v).getChildAt(i));
    }

    private void help(LinearLayout to, String name, String body) {
        Button b = action(to, name, ui.text, () -> {
            TextView t = ui.text(body, 17, ui.text, false);
            t.setLineSpacing(0, 1.3f);
            t.setPadding(0, ui.px(12), 0, ui.px(12));
            push(name, t);
        });
        b.setCompoundDrawablesRelativeWithIntrinsicBounds(null, null, chevron(), null);
    }

    private android.graphics.drawable.Drawable chevron() {
        android.graphics.drawable.Drawable d = getDrawable(R.drawable.ic_chevron).mutate();
        d.setTint(ui.sub);
        return d;
    }

    // ------------------------------------------------------------ 推入頁：從右邊滑進來，往右滑或按返回鍵回去

    private void push(String name, View body) {
        if (detail != null) return;
        FrameLayout host = roots[tab];
        ScrollView under = pages[tab];
        detail = new DragFrame(this);
        detail.setClipChildren(false);
        BounceScroll sc = scroller();
        LinearLayout l = ui.column();
        pad(l);
        l.addView(new Space(this), Ui.lp(-1, ui.px(48), 0));
        title(l, name, null);
        ui.card(l).addView(body);
        sc.addView(l, new FrameLayout.LayoutParams(-1, -2));
        sc.setPadding(under.getPaddingLeft(), 0, under.getPaddingRight(), 0);
        detail.addView(sc, new FrameLayout.LayoutParams(under.getLayoutParams()));
        GlassView back = new GlassView(ui, backdrop, -1, ui.glassTop).floating().clear();
        back.addView(ui.icon(R.drawable.ic_back, ui.text), new FrameLayout.LayoutParams(ui.px(24), ui.px(24), Gravity.CENTER));
        back.setContentDescription("返回");
        back.setOnClickListener(v -> pop(0));
        GlassView.springy(back);
        FrameLayout.LayoutParams bp = new FrameLayout.LayoutParams(ui.px(48), ui.px(48));
        bp.leftMargin = ui.px(16) + Math.max(0, (host.getWidth() - under.getWidth()) / 2);
        bp.topMargin = insetTop + ui.px(land ? 4 : 10);
        detail.addView(back, bp);
        host.addView(detail, new FrameLayout.LayoutParams(-1, -1));
        float w = Math.max(1, host.getWidth());
        push = new Spring(.42f, 1, .001f, p -> {
            detail.setTranslationX((1 - p) * w);
            under.setTranslationX(-.3f * w * p);           // 下面那頁往左退三成並淡出
            under.setAlpha(1 - p);
        });
        push.snap(0);
        push.to(1);
        detail.drag = new DragFrame.Drag() {
            @Override public boolean start(float x, float y, float dx, float dy) { return dx > 0 && dx > Math.abs(dy) * 1.5f; }
            @Override public void move(float x, float y, float dx, float dy) {
                push.stop();
                push.value = Math.max(0, 1 - dx / w);
                push.velocity = 0;
                push.to(push.value, 0);
            }
            @Override public void end(float vx, float vy) {
                if (vx > 600 * ui.dp || push.value < .5f && vx > -300 * ui.dp) pop(vx); else push.to(1, -vx / w);
            }
        };
    }

    private void pop(float vx) {
        if (detail == null) return;
        DragFrame d = detail;
        float w = Math.max(1, d.getWidth());
        push.then(() -> { if (d == detail) dropDetail(); }).to(0, -vx / w);
    }

    private void dropDetail() {
        push.stop();
        ((ViewGroup) detail.getParent()).removeView(detail);
        detail = null;
        pages[tab].setTranslationX(0);
        pages[tab].setAlpha(1);
    }

    private Button action(LinearLayout to, String s, int color, Runnable r) {
        Button b = ui.plain(s, color, r);
        b.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        b.setPadding(0, 0, 0, 0);
        to.addView(b, Ui.lp(-1, -2, 0));
        return b;
    }

    private static int index(int[] a, int v) { for (int i = 0; i < a.length; i++) if (a[i] == v) return i; return 1; }

    // ------------------------------------------------------------ 底部面板

    private LinearLayout openSheet(String name) {
        boolean replace = sheet != null;
        if (replace) root.removeView(sheetFrame);
        else {
            dim = new View(this);
            dim.setBackgroundColor(0x59000000);          // 35% 壓暗
            dim.setContentDescription("關閉面板");
            dim.setOnClickListener(v -> closeSheet(0));
            root.addView(dim, new FrameLayout.LayoutParams(-1, -1));
        }
        sheetFrame = new DragFrame(this);
        sheet = new GlassView(ui, stage, 34, ui.glassTop).floating();
        sheet.setClickable(true);
        LinearLayout box = ui.column();
        View grabber = new View(this);
        grabber.setBackground(ui.round(ui.dark ? 0x66FFFFFF : 0x40000000, 3));
        LinearLayout.LayoutParams gp = Ui.lp(ui.px(36), ui.px(5), 0);
        gp.gravity = Gravity.CENTER_HORIZONTAL;
        gp.topMargin = ui.px(6);
        box.addView(grabber, gp);
        LinearLayout head = ui.line();
        head.setPadding(ui.px(22), ui.px(2), ui.px(10), ui.px(4));
        TextView t = ui.text(name, 20, ui.text, true);
        t.setMaxLines(2);
        head.addView(t, Ui.lp(0, -2, 1));
        head.addView(ui.button("完成", false, () -> closeSheet(0)));
        box.addView(head);
        LinearLayout body = ui.column();
        body.setPadding(ui.px(22), ui.px(4), ui.px(22), ui.px(22));
        BounceScroll sv = new BounceScroll(this);
        sv.setVerticalFadingEdgeEnabled(true);
        sv.addView(body);
        box.addView(sv, Ui.lp(-1, 0, 1));
        sheet.addView(box, new FrameLayout.LayoutParams(-1, -2));
        sheetFrame.addView(sheet, new FrameLayout.LayoutParams(-1, -2));
        int w = Math.min(getResources().getDisplayMetrics().widthPixels - ui.px(16), ui.px(560));
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(w, -2, Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        lp.topMargin = insetTop + ui.px(24);
        lp.bottomMargin = insetBottom + ui.px(8);
        root.addView(sheetFrame, lp);
        DragFrame f = sheetFrame;
        if (!replace) {
            float far = Math.max(root.getHeight(), getResources().getDisplayMetrics().heightPixels);
            sheetMove = new Spring(.45f, .88f, .5f, v -> {
                if (sheetFrame == null) return;
                sheetFrame.setTranslationY(v);
                float open = 1 - Math.max(0, v) / Math.max(1, sheetFrame.getHeight() > 0 ? sheetFrame.getHeight() + lp.bottomMargin : far);
                dim.setAlpha(Math.max(0, Math.min(1, open)));
                dock.setAlpha(Math.max(0, 1 - open));
            });
            sheetMove.snap(far);
            sheetMove.to(0);
        }
        // 往下拖關閉：拖標題列，或內容已捲到頂端時拖任何地方
        f.drag = new DragFrame.Drag() {
            @Override public boolean start(float x, float y, float dx, float dy) {
                return dy > 0 && dy > Math.abs(dx) && (y < head.getBottom() || sv.getScrollY() == 0);
            }
            @Override public void move(float x, float y, float dx, float dy) {
                float v = dy > 0 ? dy : -Spring.rubber(-dy, f.getHeight()) * .3f;
                sheetMove.stop();
                sheetMove.value = v;
                sheetMove.to(v, 0);
            }
            @Override public void end(float vx, float vy) {
                if (vy > 900 * ui.dp || sheetMove.value > f.getHeight() * .3f && vy > -300 * ui.dp) closeSheet(vy);
                else sheetMove.to(0, vy);
            }
        };
        return body;
    }

    private void closeSheet(float vy) {
        if (sheet == null) return;
        View f = sheetFrame, d = dim;
        sheet = null;
        sheetFrame = null;
        d.setClickable(false);
        float h = f.getHeight() + ((FrameLayout.LayoutParams) f.getLayoutParams()).bottomMargin;
        sheetMove = new Spring(.4f, 1, .5f, v -> {
            f.setTranslationY(v);
            float open = 1 - v / Math.max(1, h);
            d.setAlpha(Math.max(0, open));
            dock.setAlpha(Math.min(1, 1 - open));
        });
        sheetMove.value = f.getTranslationY();
        sheetMove.then(() -> { root.removeView(f); root.removeView(d); dock.setAlpha(1); });
        sheetMove.to(h, vy);
        if (sheetGame != null) { sheetGame = null; build(); }
    }

    // ------------------------------------------------------------ 動作

    private void toggleOverlay() {
        if (!Settings.canDrawOverlays(this)) {
            startActivity(new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:" + getPackageName())));
            return;
        }
        Intent i = new Intent(this, OverlayService.class);
        if (OverlayService.running) stopService(i); else startForegroundService(i);
        h.postDelayed(this::build, 300);
    }

    private void overlayChanged() {
        store.saveOverlay();
        if (OverlayService.running) startService(new Intent(this, OverlayService.class).setAction(OverlayService.APPEARANCE));
    }

    private void send() {
        if (!usb.connected()) { usb.connect(true); toast("S3-B 還沒連接"); return; }
        waiting = true;
        usb.sendProfile(store.current());
        h.postDelayed(() -> { if (waiting) { waiting = false; toast("S3-B 沒有回應，請再試一次"); } }, 2000);
    }

    /** 網頁改過 S3-B 的鍵位時，把板子上的那份拿回目前的遊戲。名稱和按鍵大小留著手機的。 */
    private void readBack() {
        byte[] b = usb.board();
        if (b == null || !store.current().adopt(b)) { toast("讀不懂 S3-B 上的鍵位"); return; }
        store.save();
        build();
        toast("已讀回網頁改過的鍵位");
    }

    @Override public void onProfileResult(int r) {
        if (!waiting) return;
        waiting = false;
        if (r != 1) toast(r == 2 ? "已套用，但 S3-B 存檔失敗，斷電後會丟失" : "S3-B 拒絕了這份鍵位");
    }

    @Override public void onStatus() {
        if (chain == null) return;
        String s = usb.describe();
        int cut = s.indexOf('。');
        String first = cut < 0 ? s : s.substring(0, cut), rest = cut < 0 ? "" : s.substring(cut + 1);
        int dot = first.lastIndexOf('・');
        if (dot >= 0) first = first.substring(0, dot);
        if (!first.contentEquals(state.getText())) state.setText(first);
        if (!rest.contentEquals(stateDetail.getText())) stateDetail.setText(rest);
        stateDetail.setVisibility(rest.isEmpty() ? View.GONE : View.VISIBLE);
        mode.setText(dot < 0 ? "未連線" : s.substring(dot + 1));
        chain.set(usb.links(), "連線狀況：" + s);
        boolean same = usb.onBoard(store.current());
        boolean want = usb.boardKnown() && !same || usb.connected() && !usb.boardKnown();
        if (want != syncOn) {                            // 玻璃膠囊從下方浮現，消失時縮回去
            syncOn = want;
            if (want) { sync.setVisibility(View.VISIBLE); syncShow.then(null).to(1); }
            else syncShow.then(() -> sync.setVisibility(View.GONE)).to(0);
        }
        boolean web = usb.webChanged(store.current());
        syncText.setText(web ? "網頁改過 S3-B 的鍵位" : usb.boardKnown() ? "鍵位還沒寫入 S3-B" : "正在讀取 S3-B");
        read.setVisibility(web ? View.VISIBLE : View.GONE);
    }

    private interface Text { void accept(String s); }

    private void ask(String title, String value, Text ok) {
        EditText e = new EditText(this);
        e.setText(value);
        e.setHint("遊戲名稱");
        e.setSingleLine();
        e.setSelection(value.length());
        FrameLayout box = new FrameLayout(this);
        box.setPadding(ui.px(20), ui.px(8), ui.px(20), 0);
        box.addView(e);
        new AlertDialog.Builder(this).setTitle(title).setView(box).setNegativeButton("取消", null).setPositiveButton("完成", (d, w) -> {
            String s = e.getText().toString().trim();
            if (!s.isEmpty()) ok.accept(s);
        }).show();
    }

    private void toast(String s) { Toast.makeText(this, s, Toast.LENGTH_LONG).show(); }
}
