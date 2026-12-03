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
    static final String EDIT = "edit", STOP = "stop";
    static boolean running;

    private final Handler h = new Handler(Looper.getMainLooper());
    private WindowManager wm;
    private DisplayManager dm;
    private Display display;
    private UsbLink usb;
    private Store store;
    private TextView bubble;
    private GameCursor cursor;
    private final Runnable expireCursor = this::hideCursor;

    private void hideCursor() {
        h.removeCallbacks(expireCursor);
        if (cursor == null) return;
        wm.removeView(cursor);
        cursor = null;
        if (editor == null) bubble.setVisibility(View.VISIBLE);
    }

    @Override public void onCursor(int flags, int x, int y) {
        if ((flags & 1) == 0 || editor != null) { hideCursor(); return; }
        boolean first = cursor == null;
        if (first) {
            cursor = new GameCursor(this);
            bubble.setVisibility(View.GONE);
        }
        int size = Math.round(28 * dp);
        WindowManager.LayoutParams lp = first ? params(size, size)
                : (WindowManager.LayoutParams) cursor.getLayoutParams();
        lp.flags |= WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE;
        lp.alpha = .75f;
        Point screen = new Point();
        display.getRealSize(screen);
        // 箭頭尖端對準觸點，靠近右下邊緣時翻轉，保持整支箭頭可見。
        int px = Math.round(x / 65535f * (screen.x - 1));
        int py = Math.round(y / 65535f * (screen.y - 1));
        boolean flipX = px + size >= screen.x, flipY = py + size >= screen.y;
        int tip = Math.round(size * 2f / 28);
        lp.x = px - (flipX ? size - tip : tip);
        lp.y = py - (flipY ? size - tip : tip);
        cursor.setScaleX(flipX ? -1 : 1);
        cursor.setScaleY(flipY ? -1 : 1);
        cursor.setPressed((flags & 2) != 0);
        cursor.invalidate();
        if (first) wm.addView(cursor, lp);
        else wm.updateViewLayout(cursor, lp);
        h.removeCallbacks(expireCursor);
        h.postDelayed(expireCursor, 1000);
    }
    private FrameLayout editor;
    private EditorView canvas;
    private LinearLayout panel;
    private ScrollView panelScroll;
    private LinearLayout panelBox;
    private final Point editSize = new Point();
    private long confirmUntil;
    private TextView status;
    private IntConsumer capture;                 // 正在等待綁定的欄位
    private Button captureButton;
    private boolean waitingResult;
    private float dp;

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            usb.connect(false);
            usb.send(UsbLink.PING);
            sendRotation();
            usb.send(UsbLink.CURSOR_ENABLE, (byte) (editor == null ? 1 : 0));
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
        GradientDrawable bg = new GradientDrawable();
        bg.setShape(GradientDrawable.OVAL);
        bg.setColor(0xFF1565C0);
        bubble.setBackground(bg);
        bubble.setAlpha(.5f);
        WindowManager.LayoutParams p = params((int) (36 * dp), (int) (36 * dp));
        p.y = (int) (60 * dp);
        bubble.setOnTouchListener(new View.OnTouchListener() {
            float sx, sy; int ox, oy; boolean moved;
            @Override public boolean onTouch(View v, MotionEvent e) {
                if (e.getAction() == MotionEvent.ACTION_DOWN) { sx = e.getRawX(); sy = e.getRawY(); ox = p.x; oy = p.y; moved = false; }
                else if (e.getAction() == MotionEvent.ACTION_MOVE) {
                    if (Math.hypot(e.getRawX() - sx, e.getRawY() - sy) > 8 * dp) moved = true;
                    if (moved) { p.x = ox + (int) (e.getRawX() - sx); p.y = oy + (int) (e.getRawY() - sy); wm.updateViewLayout(v, p); }
                } else if (e.getAction() == MotionEvent.ACTION_UP && !moved) openEditor();
                return true;
            }
        });
        wm.addView(bubble, p);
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

        editor = new FrameLayout(this);
        canvas = new EditorView(this, p, editSize.x, editSize.y, this::showPanel);
        editor.addView(canvas, new FrameLayout.LayoutParams(-1, -1));

        LinearLayout bar = new LinearLayout(this);       // 窄螢幕排成兩行
        bar.setOrientation(narrow ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
        bar.setBackgroundColor(0xCC222222);
        LinearLayout row1 = new LinearLayout(this), row2 = new LinearLayout(this);
        row1.setGravity(Gravity.CENTER_VERTICAL);
        row2.setGravity(Gravity.CENTER_VERTICAL);
        bar.addView(row1);
        bar.addView(row2);
        row2.addView(button("＋按鍵", () -> addNode(Profile.HOLD)));
        row2.addView(button("＋滑動", () -> addNode(Profile.SWIPE)));
        row2.addView(button("搖桿", () -> { p.joyOn = true; select(EditorView.JOYSTICK); }));
        row2.addView(button("視角", () -> { p.lookOn = true; select(EditorView.LOOK); }));
        row1.addView(button("保存", this::saveAndSend));
        row1.addView(button("關閉", this::closeEditor));
        FrameLayout.LayoutParams bp = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        bp.topMargin = top;
        bp.bottomMargin = bottom;
        row1.addView(button("⇅", () -> {
            bp.gravity = Gravity.CENTER_HORIZONTAL | ((bp.gravity & Gravity.BOTTOM) == Gravity.BOTTOM ? Gravity.TOP : Gravity.BOTTOM);
            bar.setLayoutParams(bp);
        }));
        status = new TextView(this);
        status.setTextColor(Color.WHITE);
        status.setTextSize(11);
        status.setMaxWidth((int) (150 * dp));
        (narrow ? row1 : row2).addView(status);
        editor.addView(bar, bp);

        panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding((int) (8 * dp), (int) (8 * dp), (int) (8 * dp), (int) (8 * dp));
        panelScroll = new ScrollView(this);
        panelScroll.addView(panel);
        panelBox = new LinearLayout(this);                // 「完成」固定在上方，不隨內容捲走
        panelBox.setOrientation(LinearLayout.VERTICAL);
        panelBox.setBackgroundColor(0xEE222222);
        panelBox.setPadding(0, top, 0, bottom);
        panelBox.addView(button("完成", () -> select(null)), new LinearLayout.LayoutParams(-1, -2));
        panelBox.addView(panelScroll, new LinearLayout.LayoutParams(-1, 0, 1));
        panelBox.setVisibility(View.GONE);
        editor.addView(panelBox, new FrameLayout.LayoutParams((int) Math.min(300 * dp, editSize.x * .85f), -1, Gravity.LEFT));

        wm.addView(editor, params(-1, -1));
        bubble.setVisibility(View.GONE);
        usb.connect(true);
        usb.send(UsbLink.SET_EDIT, (byte) 1);
        onStatus();
    }

    private int systemSize(String name) {
        int id = getResources().getIdentifier(name, "dimen", "android");
        return id > 0 ? getResources().getDimensionPixelSize(id) : (int) (28 * dp);
    }

    private void closeEditor() {
        if (editor == null) return;
        store.save();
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
        // 只有按保存才更新螢幕方向，只是打開看看不會改壞鍵位
        p.screenW = editSize.x;
        p.screenH = editSize.y;
        p.rotation = display.getRotation();
        store.save();
        if (!usb.connected()) { toast("鍵位已存在手機，但 S3-B 未連接，還沒寫入"); return; }
        waitingResult = true;
        usb.send(UsbLink.SET_PROFILE, store.current().toBytes());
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

    private void select(Object item) { canvas.selected = item; canvas.invalidate(); showPanel(item); }

    private void showPanel(Object item) {
        capture = null;
        captureButton = null;
        panel.removeAllViews();
        panelBox.setVisibility(item == null ? View.GONE : View.VISIBLE);
        if (item == null) return;
        Profile p = store.current();

        // 面板放在選中項目的另一側，避免擋住它
        float cx = item instanceof Profile.Node ? ((Profile.Node) item).x : item == EditorView.JOYSTICK ? p.joyX : p.lookX + p.lookW / 2;
        FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) panelBox.getLayoutParams();
        lp.gravity = cx < .5f ? Gravity.RIGHT : Gravity.LEFT;
        panelBox.setLayoutParams(lp);

        if (item instanceof Profile.Node) {
            Profile.Node n = (Profile.Node) item;
            keyField("按鍵", n.code, c -> n.code = c).performClick();
            label("觸發方式");
            LinearLayout row = new LinearLayout(this);
            String[] names = {"按住", "切換", "滑動"};
            for (int i = 0; i < 3; i++) {
                int t = i + 1;
                row.addView(button((n.type == t ? "● " : "") + names[i], () -> { n.type = t; select(n); }));
            }
            panel.addView(row);
            panel.addView(button("刪除這個按鍵", () -> { p.nodes.remove(n); select(null); }));
        } else if (item == EditorView.JOYSTICK) {
            String[] names = {"上", "左", "下", "右"};
            for (int i = 0; i < 4; i++) { int k = i; keyField(names[i], p.joyCodes[i], c -> p.joyCodes[k] = c); }
            panel.addView(button("Shift 奔跑：" + (p.sprintOn ? "開" : "關"), () -> { p.sprintOn = !p.sprintOn; select(item); }));
            if (p.sprintOn) label("先把綠圈對準遊戲輪盤，再上下拖動奔跑鈕對準遊戲的奔跑圖示，然後按保存。按住 Shift 和前進鍵奔跑。");
            panel.addView(button("移除搖桿", () -> { p.joyOn = false; select(null); }));
        } else {
            slider("水平靈敏度", p.sensX, v -> p.sensX = v);
            slider("垂直靈敏度", p.sensY, v -> p.sensY = v);
            label("到邊緣時的換手方式（改完要按保存）");
            LinearLayout row = new LinearLayout(this);
            String[] names = {"單指", "雙指接力", "單指穩定"};
            for (int i = 0; i < 3; i++) {
                int k = i;
                row.addView(button((p.lookMode == k ? "● " : "") + names[i], () -> { p.lookMode = k; select(item); }));
            }
            panel.addView(row);
            keyField("切換 遊戲/普通鼠標", p.toggleCode, c -> p.toggleCode = c);
            panel.addView(button("移除視角區域", () -> { p.lookOn = false; select(null); }));
        }
        label("選中上面的欄位後，直接按鍵盤，或點下面選擇（鼠標左鍵只能點選）：");
        GridLayout grid = new GridLayout(this);
        grid.setColumnCount(4);
        for (Map.Entry<Integer, String> e : Keys.ALL.entrySet()) {
            Button b = button(e.getValue(), () -> bind(e.getKey()));
            b.setMinWidth((int) (66 * dp));
            b.setMinimumWidth((int) (66 * dp));
            grid.addView(b);
        }
        panel.addView(grid);
        panelScroll.scrollTo(0, 0);
    }

    private Button keyField(String name, int code, IntConsumer set) {
        Button b = button(name + "：" + Keys.name(code), null);
        b.setOnClickListener(v -> {
            if (captureButton != null) captureButton.setTextColor(Color.WHITE);
            captureButton = b;
            b.setTextColor(Color.YELLOW);
            capture = c -> { set.accept(c); b.setText(name + "：" + Keys.name(c)); canvas.invalidate(); };
        });
        panel.addView(b);
        return b;
    }

    private void bind(int code) {
        if (capture == null) toast("請先點要綁定的欄位"); else capture.accept(code);
    }

    @Override public void onKey(int code, boolean down) {
        // 左鍵要用來操作介面，不自動綁定
        if (editor != null && capture != null && down && code != Keys.MOUSE_LEFT) capture.accept(code);
    }

    private interface FloatSet { void set(float v); }

    private void slider(String name, float value, FloatSet set) {
        TextView t = label(String.format("%s：%.2f", name, value));
        SeekBar s = new SeekBar(this);
        s.setMax(500);                                   // 0.05 .. 10，對數刻度，小靈敏度也好調
        double lo = Math.log(.05), span = Math.log(10) - lo;
        s.setProgress((int) Math.round((Math.log(value) - lo) / span * 500));
        s.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar b, int v, boolean user) {
                if (!user) return;
                float f = (float) Math.exp(lo + span * v / 500);
                set.set(f);
                t.setText(String.format("%s：%.2f", name, f));
            }
            @Override public void onStartTrackingTouch(SeekBar b) {}
            @Override public void onStopTrackingTouch(SeekBar b) {}
        });
        panel.addView(s, new LinearLayout.LayoutParams(-1, (int) (40 * dp)));
    }

    private TextView label(String s) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextColor(Color.LTGRAY);
        panel.addView(t);
        return t;
    }

    private Button button(String s, Runnable r) {
        Button b = new Button(new ContextThemeWrapper(this, android.R.style.Theme_Material));
        b.setText(s);
        b.setAllCaps(false);
        b.setTextColor(Color.WHITE);
        b.setTextSize(12);
        b.setMinWidth(0);
        b.setMinimumWidth((int) (44 * dp));
        if (r != null) b.setOnClickListener(v -> r.run());
        return b;
    }

    @Override public void onStatus() { if (!usb.connected()) hideCursor(); if (editor != null) status.setText(usb.describe()); }

    private void toast(String s) { Toast.makeText(this, s, Toast.LENGTH_LONG).show(); }
}
