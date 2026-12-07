package com.diy.keymapper;

import android.app.*;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.graphics.Point;
import android.graphics.drawable.GradientDrawable;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.view.*;
import android.widget.*;
import java.util.Map;
import java.util.function.IntConsumer;

/** 懸浮球和全螢幕編輯器。視窗不搶焦點，遊戲不會因此暫停。 */
public class OverlayService extends Service implements UsbLink.Listener {
    static final String EDIT = "edit", STOP = "stop", APPEARANCE = "appearance";
    static boolean running;

    private final Handler h = new Handler(Looper.getMainLooper());
    private WindowManager wm;
    private DisplayManager dm;
    private Display display;
    private UsbLink usb;
    private Store store;
    private TextView bubble;
    // 遊戲游標：鋪滿螢幕、不接收觸控的透明視窗，箭頭用平移移動並跟著螢幕刷新畫，不必每次重新排版視窗（那樣只有二三十幀）
    private FrameLayout cursorLayer;
    private GameCursor cursor;
    private int cursorX, cursorY, cursorFlags;
    private boolean cursorFrame;
    private final Runnable expireCursor = this::hideCursor;
    private final android.view.Choreographer.FrameCallback drawCursor = t -> { cursorFrame = false; placeCursor(); };

    private void hideCursor() {
        h.removeCallbacks(expireCursor);
        if (cursorLayer == null) return;
        wm.removeView(cursorLayer);
        cursorLayer = null;
        cursor = null;
        if (editor == null) bubble.setVisibility(View.VISIBLE);
    }

    @Override public void onCursor(int flags, int x, int y) {
        if ((flags & 1) == 0 || editor != null) { hideCursor(); return; }
        cursorX = x; cursorY = y; cursorFlags = flags;
        if (cursorLayer == null) {
            cursorLayer = new FrameLayout(this);
            cursor = new GameCursor(this);
            int size = Math.round(store.cursorSize * dp);
            cursorLayer.addView(cursor, new FrameLayout.LayoutParams(size, size));
            WindowManager.LayoutParams lp = params(-1, -1);
            lp.flags |= WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE;
            lp.alpha = .75f;                              // 不超過 0.8，Android 12 以上觸控才能穿過去到遊戲
            lp.preferredRefreshRate = store.cursorFps;
            placeCursor();
            wm.addView(cursorLayer, lp);
            bubble.setVisibility(View.GONE);
        }
        if (!cursorFrame) { cursorFrame = true; android.view.Choreographer.getInstance().postFrameCallback(drawCursor); }
        h.removeCallbacks(expireCursor);
        h.postDelayed(expireCursor, 1000);
    }

    /** 箭頭尖端對準觸點，靠近右下邊緣時翻轉，保持整支箭頭可見。 */
    private void placeCursor() {
        if (cursor == null) return;
        Point screen = new Point();
        display.getRealSize(screen);
        int size = cursor.getLayoutParams().width;
        float px = cursorX / 65535f * (screen.x - 1), py = cursorY / 65535f * (screen.y - 1);
        boolean flipX = px + size >= screen.x, flipY = py + size >= screen.y;
        float tip = size * 2f / 28;
        cursor.setTranslationX(px - (flipX ? size - tip : tip));
        cursor.setTranslationY(py - (flipY ? size - tip : tip));
        cursor.setScaleX(flipX ? -1 : 1);
        cursor.setScaleY(flipY ? -1 : 1);
        boolean pressed = (cursorFlags & 2) != 0;
        if (cursor.isPressed() != pressed) { cursor.setPressed(pressed); cursor.invalidate(); }
    }
    private FrameLayout editor;
    private EditorView canvas;
    private LinearLayout panel;
    private ScrollView panelScroll;
    private GlassView panelBox;
    private final Point editSize = new Point();
    private long confirmUntil;
    private TextView status;
    private IntConsumer capture;                 // 正在等待綁定的欄位
    private Button captureButton;
    private LinearLayout undo;
    private View picker;
    private TextView panelTitle;
    private LinearLayout bar;
    private Spring barShow, panelShow;                   // 工具列和面板的出現／收起
    private int panelSide = Gravity.LEFT;
    private final Map<Button, Runnable> fields = new java.util.LinkedHashMap<>();   // 面板上的按鍵欄位 -> 重畫
    private final java.util.ArrayDeque<String> history = new java.util.ArrayDeque<>();
    private String last;
    private Ui ui;
    private boolean waitingResult;
    private float dp;

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            usb.poll();
            sendRotation();
            usb.send(UsbLink.CURSOR_ENABLE, (byte) (editor == null ? 1 : 0));
            usb.send(UsbLink.CURSOR_RATE, (byte) store.cursorFps);
            if (editor != null) usb.send(UsbLink.SET_EDIT, (byte) 1);
            h.postDelayed(this, 1000);
        }
    };

    private final DisplayManager.DisplayListener rotation = new DisplayManager.DisplayListener() {
        @Override public void onDisplayAdded(int id) {}
        @Override public void onDisplayRemoved(int id) {}
        @Override public void onDisplayChanged(int id) {
            if (id != Display.DEFAULT_DISPLAY) return;
            sendRotation();
            refreshBubble();
            Point now = new Point();
            display.getRealSize(now);
            if (editor != null && !now.equals(editSize)) { closeEditor(); openEditor(); }   // 編輯中轉屏：重新排版
        }
    };

    private void sendRotation() { usb.send(UsbLink.SET_ROTATION, (byte) display.getRotation()); }

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public void onCreate() {
        super.onCreate();
        running = true;
        dp = getResources().getDisplayMetrics().density;
        ui = new Ui(new ContextThemeWrapper(this, android.R.style.Theme_Material), true);   // 疊在遊戲上，固定深色
        ui.overGame = true;
        wm = (WindowManager) getSystemService(WINDOW_SERVICE);
        dm = (DisplayManager) getSystemService(DISPLAY_SERVICE);
        display = dm.getDisplay(Display.DEFAULT_DISPLAY);
        usb = UsbLink.get(this);
        store = Store.get(this);
        NotificationManager nm = (NotificationManager) getSystemService(NOTIFICATION_SERVICE);
        nm.createNotificationChannel(new NotificationChannel("run", "鍵鼠映射", NotificationManager.IMPORTANCE_LOW));
        startForeground(1, new Notification.Builder(this, "run").setSmallIcon(R.drawable.icon).setContentTitle("鍵鼠映射執行中")
                .addAction(action("打開/關閉編輯", EDIT, 1)).addAction(action("停止", STOP, 2)).build());
        showBubble();
        usb.add(this);
        dm.registerDisplayListener(rotation, h);
        h.post(tick);
        h.postDelayed(this::sendRotation, 500);
    }

    private Notification.Action action(String text, String act, int id) {
        PendingIntent pi = PendingIntent.getService(this, id, new Intent(this, OverlayService.class).setAction(act), PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Action.Builder(null, text, pi).build();
    }

    @Override public int onStartCommand(Intent i, int f, int id) {
        String a = i == null ? null : i.getAction();
        if (STOP.equals(a)) stopSelf();
        else if (APPEARANCE.equals(a)) { hideCursor(); refreshBubble(); }
        else if (EDIT.equals(a)) { if (editor != null) closeEditor(); else openEditor(); }
        return START_NOT_STICKY;
    }

    @Override public void onDestroy() {
        hideCursor();
        usb.send(UsbLink.CURSOR_ENABLE, (byte) 0);
        closeEditor();
        usb.send(UsbLink.SET_ROTATION, (byte) store.current().rotation);   // 之後沒人通知方向，恢復成保存時的方向
        h.removeCallbacksAndMessages(null);
        dm.unregisterDisplayListener(rotation);
        usb.remove(this);
        if (bubble != null) wm.removeView(bubble);
        running = false;
        super.onDestroy();
    }

    private WindowManager.LayoutParams params(int w, int hh) {
        WindowManager.LayoutParams p = new WindowManager.LayoutParams(w, hh, WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN
                        | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS, PixelFormat.TRANSLUCENT);
        p.gravity = Gravity.TOP | Gravity.LEFT;
        if (Build.VERSION.SDK_INT >= 30) {
            p.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
            p.setFitInsetsTypes(0);
        } else if (Build.VERSION.SDK_INT >= 28) {
            p.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        }
        return p;
    }

    private void showBubble() {
        bubble = new TextView(this);
        bubble.setText("鍵");
        bubble.setTextColor(Color.WHITE);
        bubble.setGravity(Gravity.CENTER);
        bubble.setContentDescription("編輯鍵位");
        Spring press = new Spring(.3f, .6f, .001f, k -> { bubble.setScaleX(k); bubble.setScaleY(k); });
        press.value = 1;
        GradientDrawable bg = new GradientDrawable();
        bg.setShape(GradientDrawable.OVAL);
        bg.setColor(0xE61B66C9);
        bg.setStroke(Math.max(1, Math.round(dp)), 0x99FFFFFF);
        bubble.setBackground(bg);
        WindowManager.LayoutParams p = params(1, 1);
        bubble.setOnTouchListener(new View.OnTouchListener() {
            float sx, sy; int ox, oy; boolean moved;
            @Override public boolean onTouch(View v, MotionEvent e) {
                if (e.getAction() == MotionEvent.ACTION_DOWN) { sx = e.getRawX(); sy = e.getRawY(); ox = p.x; oy = p.y; moved = false; press.to(.88f); }
                else if (e.getAction() == MotionEvent.ACTION_MOVE) {
                    if (Math.hypot(e.getRawX() - sx, e.getRawY() - sy) > 8 * dp) moved = true;
                    if (moved) {
                        Point free = bubbleSpace(p.width);
                        p.x = Math.max(0, Math.min(free.x, ox + (int) (e.getRawX() - sx)));
                        p.y = Math.max(0, Math.min(free.y, oy + (int) (e.getRawY() - sy)));
                        store.bubbleX = p.x / (float) free.x;
                        store.bubbleY = p.y / (float) free.y;
                        wm.updateViewLayout(v, p);
                    }
                } else if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) {
                    press.to(1);
                    if (e.getAction() == MotionEvent.ACTION_CANCEL) return true;
                    if (moved) store.saveOverlay(); else openEditor();
                }
                return true;
            }
        });
        styleBubble(p);
        wm.addView(bubble, p);
    }

    private Point bubbleSpace(int size) {
        Point s = new Point();
        display.getRealSize(s);
        return new Point(Math.max(1, s.x - size), Math.max(1, s.y - size));
    }

    /** 套用大小、不透明度和記住的位置。 */
    private void styleBubble(WindowManager.LayoutParams p) {
        p.width = p.height = Math.round(store.bubbleSize * dp);
        Point free = bubbleSpace(p.width);
        p.x = Math.round(store.bubbleX * free.x);
        p.y = Math.round(store.bubbleY * free.y);
        bubble.setTextSize(android.util.TypedValue.COMPLEX_UNIT_PX, p.width * .42f);
        bubble.setAlpha(store.bubbleAlpha);
    }

    private void refreshBubble() {
        WindowManager.LayoutParams p = (WindowManager.LayoutParams) bubble.getLayoutParams();
        styleBubble(p);
        wm.updateViewLayout(bubble, p);
    }

    // ------------------------------------------------------------ 編輯器

    private void openEditor() {
        if (editor != null) return;
        hideCursor();
        Profile p = store.current();
        display.getRealSize(editSize);
        boolean narrow = editSize.x < 620 * dp;
        // 狀態列和導航列在懸浮窗上層，會搶走觸控，所以按鈕要避開
        int top = systemSize("status_bar_height"), bottom = systemSize("navigation_bar_height");
        if (editSize.x < editSize.y) toast("目前是直屏。橫屏遊戲請先進入遊戲畫面再編輯");
        else if (usb.webChanged(p)) toast("S3-B 的鍵位在網頁改過，和這裡不同。要用網頁的版本，先在 APP 控制頁按「讀回」");

        history.clear();
        last = snapshot(p);
        editor = new FrameLayout(this);
        canvas = new EditorView(this, p, editSize.x, editSize.y, this::select, this::commit);
        editor.addView(canvas, new FrameLayout.LayoutParams(-1, -1));
        ui.wall = canvas;                                // 取不到遊戲畫面，玻璃只折射編輯畫布上的按鍵圈，遊戲直接透過來

        bar = ui.column();
        bar.setGravity(Gravity.CENTER_HORIZONTAL);
        LinearLayout tools = ui.line(), main = ui.line();
        tools.addView(ui.iconButton(R.drawable.ic_plus, "按鍵", ui.text, () -> addNode(Profile.HOLD)));
        tools.addView(ui.iconButton(R.drawable.ic_swipe, "滑動", ui.text, () -> addNode(Profile.SWIPE)));
        tools.addView(ui.iconButton(R.drawable.ic_game, "多功能", ui.text, () -> addNode(Profile.MENU)));
        tools.addView(ui.iconButton(R.drawable.ic_stick, "輪盤", ui.text, () -> { p.joyOn = true; select(EditorView.JOYSTICK); }));
        tools.addView(ui.iconButton(R.drawable.ic_eye, "視角", ui.text, () -> { p.lookOn = true; select(EditorView.LOOK); }));
        undo = ui.iconButton(R.drawable.ic_undo, "復原", ui.text, this::undo);
        FrameLayout.LayoutParams bp = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        bp.topMargin = top + ui.px(4);
        bp.bottomMargin = bottom + ui.px(4);
        LinearLayout flip = ui.iconButton(R.drawable.ic_flip, "換邊", ui.text, () -> {
            int before = bar.getTop();
            bp.gravity = Gravity.CENTER_HORIZONTAL | ((bp.gravity & Gravity.BOTTOM) == Gravity.BOTTOM ? Gravity.TOP : Gravity.BOTTOM);
            bar.setLayoutParams(bp);
            // 排版完、畫出來之前，先放回原位再用彈簧滑過去
            bar.getViewTreeObserver().addOnPreDrawListener(new ViewTreeObserver.OnPreDrawListener() {
                @Override public boolean onPreDraw() {
                    bar.getViewTreeObserver().removeOnPreDrawListener(this);
                    Spring slide = new Spring(.5f, .8f, .5f, bar::setTranslationY);
                    slide.snap(before - bar.getTop());
                    slide.to(0);
                    return true;
                }
            });
        });
        flip.setContentDescription("把工具列移到畫面另一側");
        main.addView(undo);
        main.addView(flip);
        main.addView(ui.iconButton(R.drawable.ic_close, "關閉", ui.text, this::closeEditor));
        Button save = ui.button("保存", true, this::saveAndSend);
        GlassView.springy(save);
        LinearLayout.LayoutParams vp = Ui.lp(-2, -2, 0);
        vp.leftMargin = ui.px(6);
        main.addView(save, vp);
        // 新增工具和編輯動作各一組玻璃；窄螢幕排成兩行
        LinearLayout rows = narrow ? ui.column() : ui.line();
        rows.setGravity(Gravity.CENTER);
        for (LinearLayout group : new LinearLayout[]{tools, main}) {
            group.setPadding(ui.px(5), ui.px(3), ui.px(5), ui.px(3));
            GlassView g = new GlassView(ui, canvas, -1, ui.glassTop).floating();
            g.addView(group, new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER_VERTICAL));
            LinearLayout.LayoutParams gp = Ui.lp(-2, -2, 0);
            gp.setMargins(ui.px(4), ui.px(3), ui.px(4), ui.px(3));
            rows.addView(g, gp);
        }
        bar.addView(rows, Ui.lp(-2, -2, 0));
        status = ui.text("", 13, ui.text, false);         // 一切正常時不顯示
        status.setGravity(Gravity.CENTER);
        status.setMaxWidth(Math.min(editSize.x - ui.px(32), ui.px(480)));
        status.setPadding(ui.px(14), ui.px(5), ui.px(14), ui.px(5));
        ui.glass(status, 16, ui.glassTop);
        LinearLayout.LayoutParams tp = Ui.lp(-2, -2, 0);
        tp.topMargin = ui.px(3);
        bar.addView(status, tp);
        editor.addView(bar, bp);

        // 浮動面板：高度跟著內容，少擋一點遊戲畫面
        panel = ui.column();
        panel.setPadding(ui.px(18), 0, ui.px(18), ui.px(18));
        panelScroll = new BounceScroll(this);
        panelScroll.setVerticalFadingEdgeEnabled(true);
        panelScroll.addView(panel);
        panelBox = new GlassView(ui, canvas, 28, ui.glassTop).floating();
        panelBox.setClickable(true);                      // 點到空白處不要穿透到畫布
        LinearLayout box = ui.column(), head = ui.line();
        head.setPadding(ui.px(18), ui.px(6), ui.px(6), 0);
        panelTitle = ui.text("", 19, ui.text, true);
        head.addView(panelTitle, Ui.lp(0, -2, 1));
        head.addView(ui.button("完成", false, () -> select(null)));
        box.addView(head);
        box.addView(panelScroll, Ui.lp(-1, 0, 1));
        panelBox.addView(box, new FrameLayout.LayoutParams(-1, -2));
        panelBox.setVisibility(View.GONE);
        FrameLayout.LayoutParams pp = new FrameLayout.LayoutParams((int) Math.min(320 * dp, editSize.x * .85f), -2, Gravity.LEFT | Gravity.CENTER_VERTICAL);
        pp.setMargins(ui.px(12), Math.max(top, ui.px(8)), ui.px(12), Math.max(bottom, ui.px(8)));
        editor.addView(panelBox, pp);
        barShow = new Spring(.42f, .78f, .002f, v -> {
            bar.setAlpha(Math.max(0, Math.min(1, v)));
            bar.setScaleX(.9f + .1f * v);
            bar.setScaleY(.9f + .1f * v);
            boolean bottomBar = (((FrameLayout.LayoutParams) bar.getLayoutParams()).gravity & Gravity.BOTTOM) == Gravity.BOTTOM;
            bar.setPivotY(bottomBar ? bar.getHeight() : 0);
            bar.setVisibility(v <= .01f && barShow != null && barShow.target == 0 ? View.INVISIBLE : View.VISIBLE);
        });
        panelShow = new Spring(.42f, .82f, .002f, v -> {
            panelBox.setAlpha(Math.max(0, Math.min(1, v)));
            panelBox.setScaleX(.92f + .08f * v);
            panelBox.setScaleY(.92f + .08f * v);
            panelBox.setPivotX(panelSide == Gravity.LEFT ? 0 : panelBox.getWidth());
            panelBox.setPivotY(panelBox.getHeight() / 2f);
            panelBox.setTranslationX((1 - v) * ui.px(20) * (panelSide == Gravity.LEFT ? -1 : 1));
        });
        barShow.snap(0);
        barShow.to(1);                                   // 打開編輯器時工具列浮現

        wm.addView(editor, params(-1, -1));
        bubble.setVisibility(View.GONE);
        usb.connect(true);
        usb.send(UsbLink.SET_EDIT, (byte) 1);
        commit();
    }

    private int systemSize(String name) {
        int id = getResources().getIdentifier(name, "dimen", "android");
        return id > 0 ? getResources().getDimensionPixelSize(id) : (int) (28 * dp);
    }

    private void closeEditor() {
        if (editor == null) return;
        ui.wall = null;
        store.save();
        if (usb.boardKnown() && !usb.onBoard(store.current())) toast("修改已存在手機，還沒寫入 S3-B。按「保存」才會生效");
        usb.send(UsbLink.SET_EDIT, (byte) 0);
        wm.removeView(editor);
        editor = null;
        capture = null;
        bubble.setVisibility(View.VISIBLE);
    }

    private void saveAndSend() {
        Profile p = store.current();
        boolean portrait = editSize.x < editSize.y;
        if (portrait && p.screenW > p.screenH && android.os.SystemClock.elapsedRealtime() > confirmUntil) {
            confirmUntil = android.os.SystemClock.elapsedRealtime() + 5000;
            toast("這套鍵位是橫屏用的。要改成直屏用，請在 5 秒內再按一次保存");
            return;
        }
        commit();
        // 只有按保存才更新螢幕方向，只是打開看看不會改壞鍵位
        p.screenW = editSize.x;
        p.screenH = editSize.y;
        p.rotation = display.getRotation();
        last = snapshot(p);                              // 螢幕方向不算一步可復原的修改
        store.save();
        if (!usb.connected()) { toast("鍵位已存在手機，但 S3-B 未連接，還沒寫入"); return; }
        waitingResult = true;
        usb.sendProfile(p);
        h.postDelayed(() -> { if (waitingResult) { waitingResult = false; toast("S3-B 沒有回應，請再按一次保存"); } }, 2000);
    }

    @Override public void onProfileResult(int r) {
        if (!waitingResult) return;
        waitingResult = false;
        toast(r == 1 ? "已寫入 S3-B" : r == 2 ? "已套用，但 S3-B 存檔失敗，斷電後會丟失" : "S3-B 拒絕了這份鍵位");
    }

    private void addNode(int type) {
        Profile p = store.current();
        if (p.nodes.size() >= Profile.MAX_NODES) { toast("最多 " + Profile.MAX_NODES + " 個按鍵"); return; }
        Profile.Node n = new Profile.Node(type, 0, .5f, .5f);
        p.nodes.add(n);
        select(n);
    }

    private void select(Object item) { commit(); canvas.selected = item; canvas.invalidate(); showPanel(item); }

    // ---- 復原：每次改完和上一份比較，不同就記下

    private static String snapshot(Profile p) {
        try { return Store.toJson(p).toString(); } catch (org.json.JSONException e) { throw new IllegalStateException(e); }
    }

    private void commit() {
        String now = snapshot(store.current());
        if (!now.equals(last)) {
            history.push(last);
            if (history.size() > 100) history.removeLast();
            last = now;
        }
        undo.setEnabled(!history.isEmpty());
        undo.setAlpha(history.isEmpty() ? .4f : 1);
        onStatus();
    }

    private void undo() {
        commit();
        if (history.isEmpty()) return;
        last = history.pop();
        try { store.current().copyFrom(Store.fromJson(new org.json.JSONObject(last))); }
        catch (org.json.JSONException e) { throw new IllegalStateException(e); }
        select(null);                                    // 節點物件已換新，關掉面板
    }

    // ---- 面板

    private void showPanel(Object item) {
        capture = null;
        captureButton = null;
        picker = null;
        fields.clear();
        panel.removeAllViews();
        boolean was = panelBox.getVisibility() == View.VISIBLE && panelShow.target == 1;
        barShow.to(item == null ? 1 : 0);                // 面板會蓋住工具列，先收起來
        if (item == null) {
            panelShow.then(() -> { if (panelShow.target == 0) panelBox.setVisibility(View.GONE); }).to(0);
            return;
        }
        panelBox.setVisibility(View.VISIBLE);
        Profile p = store.current();

        // 面板放在選中項目的另一側，避免擋住它
        float cx = item instanceof Profile.Node ? ((Profile.Node) item).x : item == EditorView.JOYSTICK ? p.joyX
                : item == EditorView.CURSOR ? p.cursorX : p.lookX + p.lookW / 2;
        FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) panelBox.getLayoutParams();
        int side = cx < .5f ? Gravity.RIGHT : Gravity.LEFT;
        lp.gravity = Gravity.CENTER_VERTICAL | side;
        panelBox.setLayoutParams(lp);
        if (!was || side != panelSide) { panelSide = side; panelShow.then(null).snap(0); panelShow.to(1); }
        panelTitle.setText(item instanceof Profile.Node ? "按鍵" : item == EditorView.JOYSTICK ? "移動輪盤" : item == EditorView.CURSOR ? "游標" : "視角");
        float screenH = editSize.y;

        if (item instanceof Profile.Node) {
            Profile.Node n = (Profile.Node) item;
            Button key = keyField("按鍵", n.code, c -> n.code = c);
            ui.segments(panel, "觸發方式", new String[]{"按住", "切換", "滑動", "多功能"}, n.type - 1,
                    k -> { n.type = k + 1; canvas.invalidate(); commit(); h.post(() -> { if (canvas != null && canvas.selected == n) showPanel(n); }); });
            ui.note(panel, n.type == Profile.MENU ? "短按：點一下這個位置。長按：手指按住不放，用鼠標拖向要選的東西（像武器輪盤），放開按鍵就選取。"
                    : "按住：跟著按鍵按下和放開。切換：按一下按住，再按一下放開。滑動：從按鍵滑到藍色圓點。多功能：短按點擊，長按用鼠標選擇。", ui.sub);
            Runnable again = () -> h.post(() -> { if (canvas != null && canvas.selected == n) showPanel(n); });
            boolean wheel = n.code == 0xF5 || n.code == 0xF6;
            if (n.type == Profile.HOLD && !wheel) {
                ui.segments(panel, "按下後", new String[]{"按住", "點後按住", "連點", "放開才點"}, n.mode,
                        k -> { n.mode = k; commit(); again.run(); });
                ui.note(panel, MODE_NOTES[n.mode], ui.sub);
                if (n.mode == Profile.MODE_REPEAT)
                    ui.slider(panel, "連點間隔", "%.0f ms", n.repeatMs, Profile.REPEAT_MIN, 1000, true, v -> n.repeatMs = Math.round(v), this::commit);
                if (n.mode != Profile.MODE_TAP_RELEASE) {
                    ui.slider(panel, "按住多久才生效", "%.0f ms", n.holdMs, 0, 1000, false, v -> n.holdMs = Math.round(v / 10) * 10, this::commit);
                    ui.note(panel, "按住超過這個時間才開始動作，提早放開就不算。0 = 立刻。", ui.sub);
                }
            }
            float shortSide = Math.min(editSize.x, editSize.y);
            ui.slider(panel, "按鍵大小", "%.0f dp", n.size * shortSide * 2 / dp, 16, 120, false,
                    v -> { n.size = v * dp / 2 / shortSide; canvas.invalidate(); }, this::commit);
            ui.slider(panel, "落點隨機範圍", "%.0f px", n.radius, 1, 30, false, v -> n.radius = Math.round(v), this::commit);
            ui.note(panel, "每次按下的位置在按鍵中心這個半徑內隨機，以遊戲畫面像素計算。預設 5。", ui.sub);
            if (n.type == Profile.MENU) {
                ui.slider(panel, "選單半徑", "%.0f dp", n.menuR * screenH / dp, 30, 400, false,
                        v -> { n.menuR = v * dp / screenH; canvas.invalidate(); }, this::commit);
                ui.slider(panel, "選單靈敏度", "%.2f", n.menuSens, .2f, 5, true, v -> n.menuSens = v, this::commit);
                ui.note(panel, "虛線圓是長按後手指能移動的範圍，手指不會超出這個圓。", ui.sub);
            }
            remove("刪除這個按鍵", () -> p.nodes.remove(n));
            if (n.code == 0) key.performClick();          // 新按鍵直接等待綁定
        } else if (item == EditorView.JOYSTICK) {
            String[] names = {"上", "左", "下", "右"};
            for (int i = 0; i < 4; i++) { int k = i; keyField(names[i], p.joyCodes[i], c -> p.joyCodes[k] = c); }
            ui.toggle(panel, "Shift 奔跑", "先把綠圈對準遊戲輪盤，再上下拖動奔跑鈕對準遊戲的奔跑圖示。按住 Shift 和前進鍵奔跑。", p.sprintOn,
                    v -> { p.sprintOn = v; canvas.invalidate(); commit(); h.post(() -> { if (canvas != null) showPanel(EditorView.JOYSTICK); }); });
            if (p.sprintOn) {
                ui.slider(panel, "奔跑時斜向角度", "%.0f°", p.sprintAngle, 0, 80, false, v -> p.sprintAngle = Math.round(v), this::commit);
                ui.note(panel, "奔跑中按左或右鍵，手指繞輪盤中心往側邊轉這個角度。斜跑時停下來，就調小一點。", ui.sub);
            }
            ui.toggle(panel, "輪盤位置隨機", "給浮動輪盤的遊戲用：每次按下方向鍵，輪盤中心在虛線框內隨機。固定輪盤的遊戲不要開，按到圈外會沒反應。", p.joyRangeOn,
                    v -> { p.joyRangeOn = v; if (v) p.fitRange(); canvas.invalidate(); commit();
                           h.post(() -> { if (canvas != null) showPanel(EditorView.JOYSTICK); }); });
            if (p.joyRangeOn) ui.note(panel, "拖動虛線框移動，拖右下角的點改大小。框比輪盤小時，輪盤固定在框的中心。", ui.sub);
            remove("移除移動輪盤", () -> p.joyOn = false);
        } else if (item == EditorView.CURSOR) {
            ui.note(panel, "按「" + Keys.name(p.toggleCode) + "」顯示遊戲游標，再按一次隱藏。游標每次都從這個十字出現，拖動十字可以改位置。按鍵在 APP 的「設定」更改。", ui.text);
            Button center = ui.button("放回畫面中心", false, () -> { p.cursorX = p.cursorY = .5f; canvas.invalidate(); commit(); });
            LinearLayout.LayoutParams lp2 = Ui.lp(-1, -2, 0);
            lp2.topMargin = ui.px(10);
            panel.addView(center, lp2);
        } else {
            ui.lookSettings(panel, p, this::commit);
            remove("移除視角區域", () -> p.lookOn = false);
        }
        panelScroll.scrollTo(0, 0);
    }

    private static final String[] MODE_NOTES = {
        "按鍵按下時手指按住，放開就抬起。",
        "按下先點一下，再按住到放開。適合要點兩下並按住的按鈕。",
        "按住期間一直點，放開就停。",
        "按住時不動作，放開按鍵時才點一下。",
    };

    /** 可以復原，所以不再跳確認視窗。 */
    private void remove(String name, Runnable r) {
        Button b = ui.button(name, false, () -> { r.run(); select(null); toast("已移除，按「復原」可以找回"); });
        b.setTextColor(ui.danger);
        LinearLayout.LayoutParams lp = Ui.lp(-1, -2, 0);
        lp.topMargin = lp.bottomMargin = ui.px(12);
        panel.addView(b, lp);
    }

    /** 點一下開始等待，按鍵盤或從下方選，綁定一次就結束，之後誤按不會改掉。 */
    private Button keyField(String name, int code, IntConsumer set) {
        LinearLayout box = ui.column();
        Button b = ui.button(name + "　" + Keys.name(code), false, null);
        b.setTextColor(ui.text);
        TextView note = ui.text("", 14, ui.warn, false);
        LinearLayout.LayoutParams lp = Ui.lp(-1, -2, 0);
        lp.topMargin = ui.px(6);
        box.addView(b, lp);
        box.addView(note);
        panel.addView(box);
        int[] now = {code};
        Runnable show = () -> {
            java.util.List<String> u = store.current().uses(now[0]);
            b.setText(name + "　" + Keys.name(now[0]));
            b.setTextColor(ui.text);
            note.setText("⚠ 同時用於：" + String.join("、", u));
            note.setVisibility(u.size() > 1 ? View.VISIBLE : View.GONE);
        };
        show.run();
        fields.put(b, show);
        b.setOnClickListener(v -> {
            boolean again = captureButton == b;
            endCapture();
            if (again) return;                           // 再點一次取消
            captureButton = b;
            b.setText(name + "　請按鍵盤或點選");
            b.setTextColor(ui.accent);
            capture = c -> { set.accept(c); now[0] = c; endCapture(); canvas.invalidate(); commit(); };
            picker = keyPicker();
            box.addView(picker);
        });
        return b;
    }

    private void endCapture() {
        if (picker != null) ((ViewGroup) picker.getParent()).removeView(picker);
        picker = null;
        capture = null;
        captureButton = null;
        for (Runnable r : fields.values()) r.run();       // 重複提示可能影響其他欄位
    }

    private View keyPicker() {
        LinearLayout all = ui.column();
        ui.note(all, "鼠標左鍵要用來操作畫面，只能在這裡點選。", ui.sub);
        for (Map.Entry<String, int[]> g : Keys.GROUPS.entrySet()) {
            TextView t = ui.text(g.getKey(), 14, ui.sub, true);
            t.setPadding(0, ui.px(8), 0, ui.px(2));
            all.addView(t);
            GridLayout grid = new GridLayout(ui.c);
            grid.setColumnCount(4);
            for (int code : g.getValue()) {
                Button b = ui.button(Keys.name(code), false, () -> { if (capture != null) capture.accept(code); });
                b.setTextColor(ui.text);
                b.setTextSize(14);
                b.setPadding(0, 0, 0, 0);
                GridLayout.LayoutParams gp = new GridLayout.LayoutParams(GridLayout.spec(GridLayout.UNDEFINED), GridLayout.spec(GridLayout.UNDEFINED, 1f));
                gp.width = 0;
                gp.setMargins(ui.px(2), ui.px(2), ui.px(2), ui.px(2));
                grid.addView(b, gp);
            }
            all.addView(grid, Ui.lp(-1, -2, 0));
        }
        return all;
    }

    @Override public void onKey(int code, boolean down) {
        // 左鍵要用來操作介面，不自動綁定
        if (editor != null && capture != null && down && code != Keys.MOUSE_LEFT) capture.accept(code);
    }

    @Override public void onStatus() { if (!usb.connected()) hideCursor(); if (editor != null) showStatus(); }

    private void showStatus() {
        boolean unsaved = usb.boardKnown() && !usb.onBoard(store.current());
        String t = (usb.links() < 3 ? usb.describe() : "") + (unsaved ? (usb.links() < 3 ? "\n" : "") + "有修改還沒保存到 S3-B" : "");
        status.setText(t);
        status.setVisibility(t.isEmpty() ? View.GONE : View.VISIBLE);
    }

    private void toast(String s) { Toast.makeText(this, s, Toast.LENGTH_LONG).show(); }
}
