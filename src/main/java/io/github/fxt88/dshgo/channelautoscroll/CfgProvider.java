package io.github.fxt88.dshgo.channelautoscroll;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.os.Binder;
import android.net.Uri;
import android.os.Bundle;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

/**
 * 配置桥：模块私有目录的 cas.cfg / cas.live 通过 provider 暴露给 dsh_app 进程。
 * dsh_app 进程（native hook 所在）用 ContentResolver.call 读取配置、回写动态值，
 * 避免跨进程直接读文件（SELinux 会拦）。
 */
public class CfgProvider extends ContentProvider {

    public static final String AUTH = "io.github.fxt88.dshgo.channelautoscroll.cfgprovider";

    private File file(String name) {
        return new File(getContext().getFilesDir(), name);
    }

    @Override public boolean onCreate() { return true; }

    /** 只允许 dsh-go App 进程调用，防止外部 App 读写配置/动态值。 */
    private boolean isTargetCaller() {
        try {
            int uid = Binder.getCallingUid();
            if (uid == android.os.Process.myUid()) return true;
            String[] pkgs = getContext().getPackageManager().getPackagesForUid(uid);
            if (pkgs != null) {
                for (String p : pkgs) {
                    if ("io.github.ccch1mneyyy.dsh_app".equals(p)) return true;
                }
            }
        } catch (Throwable ignored) {}
        return false;
    }

    @Override
    public Bundle call(String method, String arg, Bundle extras) {
        Bundle b = new Bundle();
        try {
            if (!isTargetCaller()) {
                b.putString("data", "");
                return b;
            }
            if ("getCfg".equals(method)) {
                b.putString("data", readFirst(file("cas.cfg")));
            } else if ("getLive".equals(method)) {
                b.putString("data", readFirst(file("cas.live")));
            } else if ("setLive".equals(method)) {
                write(file("cas.live"), arg == null ? "" : arg);
                b.putString("data", "ok");
            }
        } catch (Throwable t) {
            b.putString("data", "");
        }
        return b;
    }

    private static String readFirst(File f) {
        try {
            FileInputStream in = new FileInputStream(f);
            byte[] buf = new byte[256];
            int n = in.read(buf);
            in.close();
            if (n <= 0) return "";
            String s = new String(buf, 0, n, StandardCharsets.UTF_8).trim();
            int last = s.lastIndexOf('\n');
            return last >= 0 ? s.substring(last + 1).trim() : s;
        } catch (Throwable t) { return ""; }
    }

    private static void write(File f, String s) {
        try {
            FileOutputStream out = new FileOutputStream(f);
            out.write(s.getBytes(StandardCharsets.UTF_8));
            out.close();
        } catch (Throwable ignored) {}
    }

    @Override public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) { return null; }
    @Override public String getType(Uri uri) { return null; }
    @Override public Uri insert(Uri uri, ContentValues values) { return null; }
    @Override public int delete(Uri uri, String selection, String[] selectionArgs) { return 0; }
    @Override public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) { return 0; }
}
