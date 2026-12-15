package com.diy.keymapper;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Binder;
import android.os.ParcelFileDescriptor;
import android.os.Process;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/** 舊包名的 APP 把鍵位和設定交給新包名的 APP（見 {@link Move}）。只給用同一把金鑰簽名的 APP，只能讀。 */
public class MoveProvider extends ContentProvider {
    @Override public boolean onCreate() { return true; }

    @Override public ParcelFileDescriptor openFile(Uri u, String mode) throws FileNotFoundException {
        Context c = getContext();
        if (!"r".equals(mode) || !"/all".equals(u.getPath()) || Move.isNew(c)
                || c.getPackageManager().checkSignatures(Binder.getCallingUid(), Process.myUid()) != PackageManager.SIGNATURE_MATCH) throw new FileNotFoundException();
        File f = null;
        try {
            f = File.createTempFile("move", null, c.getCacheDir());
            try (FileOutputStream o = new FileOutputStream(f)) { o.write(Move.dump(c).getBytes(StandardCharsets.UTF_8)); }
            return ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_READ_ONLY);
        } catch (IOException e) {
            throw new FileNotFoundException(e.getMessage());
        } finally {
            if (f != null) f.delete();                    // 已經打開的照樣讀得到
        }
    }

    @Override public String getType(Uri u) { return "text/plain"; }
    @Override public Cursor query(Uri u, String[] want, String s, String[] args, String sort) { return null; }
    @Override public Uri insert(Uri u, ContentValues v) { return null; }
    @Override public int delete(Uri u, String s, String[] a) { return 0; }
    @Override public int update(Uri u, ContentValues v, String s, String[] a) { return 0; }
}
