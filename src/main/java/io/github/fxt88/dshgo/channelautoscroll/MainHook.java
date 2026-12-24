package io.github.fxt88.dshgo.channelautoscroll;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;

import de.robv.android.xposed.IXposedHookLoadPackage;
import de.robv.android.xposed.XposedBridge;
import de.robv.android.xposed.callbacks.XC_LoadPackage;

/**
 * dsh-go 渠道自动定位：加载 native so（Dart AOT inline hook 完成定位），
 * 并做配置双向同步：
 *   模块面板 cfg（模块私有目录，经 CfgProvider 暴露）-> dsh_app 私有 cas.cfg（native 读取）
 *   native 采集的 live（dsh_app 私有 cas.live）-> 模块私有 cas.live（面板显示）
 */
public class MainHook implements IXposedHookLoadPackage {

    private static final String TAG = "DSHGoChannelAutoScroll";
    private static final String TARGET_PKG = "io.github.ccch1mneyyy.dsh_app";
    private static final String MODULE_PKG = "io.github.fxt88.dshgo.channelautoscroll";
    private static final Uri PROVIDER = Uri.parse("content://" + CfgProvider.AUTH);
    private static final String PRIV_DIR = "/data/user/0/" + TARGET_PKG + "/files/";
    private static final String PRIV_CFG = PRIV_DIR + "cas.cfg";
    private static final String PRIV_LIVE = PRIV_DIR + "cas.live";

    private static boolean nativeLoaded = false;
    private static boolean syncStarted = false;
    private static volatile boolean trimming = false;
    private static String lastLive = "";
    private static native void nativeInstall();

    private static void tryLoadNative() {
        if (nativeLoaded) return;
        try {
            String soPath = findModuleSo();
            if (soPath == null) return;
            System.load(soPath);
            nativeLoaded = true;
            nativeInstall();
            XposedBridge.log(TAG + " native dart hook installed from " + soPath);
        } catch (Throwable t) {
            XposedBridge.log(TAG + " native load failed: " + t);
        }
    }

    private static android.content.pm.PackageManager currentPm() {
        try {
            Class<?> at = Class.forName("android.app.ActivityThread");
            Object cur = at.getMethod("currentApplication").invoke(null);
            if (cur instanceof android.content.Context) {
                return ((android.content.Context) cur).getPackageManager();
            }
        } catch (Throwable t) {}
        return null;
    }

    private static String findModuleSo() {
        try {
            android.content.pm.PackageManager pm = currentPm();
            if (pm != null) {
                android.content.pm.ApplicationInfo ai = pm.getApplicationInfo(MODULE_PKG, 0);
                if (ai != null && ai.nativeLibraryDir != null) {
                    String so = ai.nativeLibraryDir + "/libdart_hook.so";
                    if (new File(so).exists()) return so;
                }
            }
        } catch (Throwable t) {}
        try {
            BufferedReader r = new BufferedReader(new FileReader("/proc/self/maps"));
            String line;
            while ((line = r.readLine()) != null) {
                if (!line.contains(MODULE_PKG)) continue;
                int idx = line.indexOf('/');
                if (idx < 0) continue;
                String path = line.substring(idx).trim();
                int apk = path.indexOf(".apk");
                if (apk < 0) continue;
                String dir = path.substring(0, apk);
                int slash = dir.lastIndexOf('/');
                if (slash < 0) continue;
                dir = dir.substring(0, slash);
                for (String sub : new String[]{"lib/arm64/libdart_hook.so", "lib/arm64-v8a/libdart_hook.so"}) {
                    String so = dir + "/" + sub;
                    if (new File(so).exists()) return so;
                }
            }
            r.close();
        } catch (Throwable t) {}
        return null;
    }

    @Override
    public void handleLoadPackage(final XC_LoadPackage.LoadPackageParam lpparam) {
        if (lpparam == null || lpparam.processName == null) return;
        if (!lpparam.processName.equals(TARGET_PKG)
                && !lpparam.processName.startsWith(TARGET_PKG + ":")) return;
        try {
            XposedBridge.log(TAG + " hooking " + lpparam.packageName);
            final boolean isMain = TARGET_PKG.equals(lpparam.processName);
            final Handler h = new Handler(Looper.getMainLooper());
            h.postDelayed(new Runnable() {
                @Override public void run() {
                    if (!nativeLoaded) tryLoadNative();
                    if (isMain && !syncStarted) startSync();
                    if (!nativeLoaded || (isMain && !syncStarted)) h.postDelayed(this, 2000);
                }
            }, 1200);
        } catch (Throwable t) {
            XposedBridge.log(TAG + " install failed: " + Log.getStackTraceString(t));
        }
    }

    private static Context appCtx() {
        try {
            Class<?> at = Class.forName("android.app.ActivityThread");
            Object cur = at.getMethod("currentApplication").invoke(null);
            return (cur instanceof Context) ? (Context) cur : null;
        } catch (Throwable t) { return null; }
    }

    /** 启动：监听面板保存广播 + 2 秒轮询双向同步。 */
    private static void startSync() {
        final Context ctx = appCtx();
        if (ctx == null) return;
        syncStarted = true;
        try {
            BroadcastReceiver r = new BroadcastReceiver() {
                @Override public void onReceive(Context c, Intent i) { syncCfg(c); }
            };
            IntentFilter f = new IntentFilter(SettingsActivity.CFG_CHANGED);
            if (Build.VERSION.SDK_INT >= 33) {
                ctx.registerReceiver(r, f, Context.RECEIVER_EXPORTED);
            } else {
                ctx.registerReceiver(r, f);
            }
        } catch (Throwable t) {
            XposedBridge.log(TAG + " receiver reg failed: " + t);
        }
        final Handler h = new Handler(Looper.getMainLooper());
        h.postDelayed(new Runnable() {
            @Override public void run() {
                try {
                    syncCfg(ctx);
                    syncLive(ctx);
                    if (!trimming && new File(PRIV_DIR + "dshgo_aot_probe.log").length() > 4L * 1024 * 1024) {
                        trimming = true;
                        new Thread(new Runnable() {
                            @Override public void run() {
                                try { trimProbeLog(); } finally { trimming = false; }
                            }
                        }).start();
                    }
                } catch (Throwable ignored) {}
                h.postDelayed(this, 2000);
            }
        }, 1500);
    }

    /** 模块面板 cfg -> dsh_app 私有 cas.cfg（native read_cfg 读取）。 */
    private static String lastCfg = null;

    private static void syncCfg(Context ctx) {
        try {
            Bundle b = ctx.getContentResolver().call(PROVIDER, "getCfg", null, null);
            String data = (b == null) ? "" : b.getString("data");
            if (data == null) data = "";
            if (data.equals(lastCfg)) return;
            lastCfg = data;
            writeFile(PRIV_CFG, data);
        } catch (Throwable t) {
            XposedBridge.log(TAG + " syncCfg failed: " + t);
        }
    }

    /** dsh_app 私有 cas.live（native 采集写）-> 模块面板 live。只传最后一条完整行。 */
    private static void syncLive(Context ctx) {
        try {
            String live = readLastLine(PRIV_LIVE);
            if (live == null || live.isEmpty() || live.equals(lastLive)) return;
            lastLive = live;
            ctx.getContentResolver().call(PROVIDER, "setLive", live, null);
        } catch (Throwable t) {
            XposedBridge.log(TAG + " syncLive failed: " + t);
        }
    }

    /** 读文件最后一条完整行（native 每行以 \n 结尾）。从文件末尾往前读，避免大文件只读开头。 */
    private static String readLastLine(String path) {
        try {
            File f = new File(path);
            if (!f.exists()) return "";
            long len = f.length();
            if (len <= 0) return "";
            long want = Math.min(len, 4096L);
            FileInputStream in = new FileInputStream(f);
            long skip = len - want;
            while (skip > 0) {
                long s = in.skip(skip);
                if (s <= 0) break;
                skip -= s;
            }
            byte[] buf = new byte[(int) want];
            int n = in.read(buf);
            in.close();
            if (n <= 0) return "";
            String s = new String(buf, 0, n, StandardCharsets.UTF_8);
            int end = s.lastIndexOf('\n');
            if (end < 0) return s.trim();
            String head = s.substring(0, end);
            int start = head.lastIndexOf('\n');
            return (start < 0 ? head : head.substring(start + 1)).trim();
        } catch (Throwable t) { return ""; }
    }

    /** probe 日志超过 4MB 时保留最后 512KB，防止无限增长。 */
    private static void trimProbeLog() {
        try {
            File f = new File(PRIV_DIR + "dshgo_aot_probe.log");
            long len = f.length();
            if (len <= 4L * 1024 * 1024) return;
            long keep = 512L * 1024;
            byte[] buf = new byte[(int) keep];
            RandomAccessFile raf = new RandomAccessFile(f, "rw");
            raf.seek(len - keep);
            raf.readFully(buf);
            raf.setLength(0);
            raf.write(buf);
            raf.close();
        } catch (Throwable ignored) {}
    }

    private static void writeFile(String path, String s) {
        try {
            FileOutputStream out = new FileOutputStream(new File(path));
            out.write(s.getBytes(StandardCharsets.UTF_8));
            out.close();
        } catch (Throwable t) {
            XposedBridge.log(TAG + " write " + path + " failed: " + t);
        }
    }

}
