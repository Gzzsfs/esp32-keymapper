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
import android.widget.*;

public class MainActivity extends Activity implements UsbLink.Listener {
    private final Handler h = new Handler(Looper.getMainLooper());
    private UsbLink usb;
    private Store store;
    private TextView status;
    private RadioGroup list;
    private Button start;
    private boolean waiting;

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            usb.connect(false);
            usb.send(UsbLink.PING);
            onStatus();
            h.postDelayed(this, 1000);
        }
    };

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        usb = UsbLink.get(this);
        store = Store.get(this);
        int pad = (int) (16 * getResources().getDisplayMetrics().density);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(pad, pad, pad, pad);
        status = new TextView(this);
        status.setTextSize(16);
        status.setPadding(0, 0, 0, pad);
        root.addView(status);
        list = new RadioGroup(this);
        root.addView(list);
        button(root, "新增遊戲", () -> ask("遊戲名稱", "", s -> { store.profiles.add(Profile.defaults(s)); choose(store.profiles.size() - 1); }));
        button(root, "改名", () -> ask("遊戲名稱", store.current().name, s -> { store.current().name = s; store.save(); refresh(); }));
        button(root, "刪除", () -> {
            if (store.profiles.size() == 1) { toast("至少保留一個"); return; }
            new AlertDialog.Builder(this).setMessage("刪除「" + store.current().name + "」的鍵位？").setNegativeButton("取消", null)
                    .setPositiveButton("刪除", (d, w) -> { store.profiles.remove(store.selected); choose(0); }).show();
        });
        button(root, "把選中的鍵位寫入 S3-B", this::send);
        start = button(root, "", this::toggleOverlay);
        TextView help = new TextView(this);
        help.setText("用法：選擇遊戲 → 啟動懸浮球 → 進入遊戲 → 點懸浮球編輯 → 保存。\n"
                + "遊戲輪盤上方有奔跑鈕時：編輯中點搖桿，開啟 Shift 奔跑，再上下拖動奔跑鈕對準。\n"
                + "啟動懸浮球並關閉編輯後，按住左 Alt 顯示遊戲游標，左鍵點擊或拖曳，放開 Alt 恢復視角。左 Alt 請勿另行綁定。\n"
                + "遊戲中按 ` 鍵（Esc 下方）切換遊戲模式和普通鼠標。\n"
                + "懸浮球會擋住它下面的觸控，請拖到沒有按鍵的位置。");
        help.setPadding(0, pad, 0, 0);
        root.addView(help);
        ScrollView sv = new ScrollView(this);
        sv.addView(root);
        setContentView(sv);
        if (Build.VERSION.SDK_INT >= 33) requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, 1);
        refresh();
    }

    @Override protected void onResume() { super.onResume(); usb.add(this); usb.connect(true); h.post(tick); refresh(); }
    @Override protected void onPause() { h.removeCallbacksAndMessages(null); usb.remove(this); waiting = false; super.onPause(); }

    private void choose(int i) { store.selected = i; store.save(); refresh(); }

    private void refresh() {
        list.setOnCheckedChangeListener(null);
        list.removeAllViews();
        for (int i = 0; i < store.profiles.size(); i++) {
            RadioButton r = new RadioButton(this);
            r.setId(i + 1);
            r.setText(store.profiles.get(i).name);
            r.setTextSize(18);
            list.addView(r);
        }
        list.check(store.selected + 1);
        list.setOnCheckedChangeListener((g, id) -> { if (id > 0) { store.selected = id - 1; store.save(); } });
        start.setText(!Settings.canDrawOverlays(this) ? "授予懸浮窗權限" : OverlayService.running ? "停止懸浮球" : "啟動懸浮球");
    }

    private void toggleOverlay() {
        if (!Settings.canDrawOverlays(this)) {
            startActivity(new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:" + getPackageName())));
            return;
        }
        Intent i = new Intent(this, OverlayService.class);
        if (OverlayService.running) stopService(i); else startForegroundService(i);
        h.postDelayed(this::refresh, 300);
    }

    private void send() {
        if (!usb.connected()) { usb.connect(true); toast("S3-B 未連接"); return; }
        waiting = true;
        usb.send(UsbLink.SET_PROFILE, store.current().toBytes());
        h.postDelayed(() -> { if (waiting) { waiting = false; toast("S3-B 沒有回應，請再試一次"); } }, 2000);
    }

    @Override public void onProfileResult(int r) {
        if (!waiting) return;
        waiting = false;
        toast(r == 1 ? "已寫入 S3-B" : r == 2 ? "已套用，但存檔失敗" : "S3-B 拒絕了這份鍵位");
    }

    @Override public void onStatus() { status.setText(usb.describe()); }

    private interface Text { void accept(String s); }

    private void ask(String title, String value, Text ok) {
        EditText e = new EditText(this);
        e.setText(value);
        e.setSingleLine();
        new AlertDialog.Builder(this).setTitle(title).setView(e).setNegativeButton("取消", null).setPositiveButton("確定", (d, w) -> {
            String s = e.getText().toString().trim();
            if (!s.isEmpty()) ok.accept(s);
        }).show();
    }

    private Button button(LinearLayout root, String s, Runnable r) {
        Button b = new Button(this);
        b.setText(s);
        b.setAllCaps(false);
        b.setOnClickListener(v -> r.run());
        root.addView(b);
        return b;
    }

    private void toast(String s) { Toast.makeText(this, s, Toast.LENGTH_LONG).show(); }
}
