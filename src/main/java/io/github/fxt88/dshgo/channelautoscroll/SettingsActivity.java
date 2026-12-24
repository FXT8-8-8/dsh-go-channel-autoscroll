package io.github.fxt88.dshgo.channelautoscroll;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.Window;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.view.inputmethod.InputMethodManager;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

/** LSPosed 模块设置面板：显示模块图标，可覆盖总宽 / 渠道宽 / 渠道数，留空即动态。 */
public class SettingsActivity extends Activity {

    public static final String CFG_CHANGED = "io.github.fxt88.dshgo.channelautoscroll.CFG_CHANGED";

    private EditText totalEdit, widthEdit, countEdit;
    private TextView liveText, totalHint, widthHint, countHint;
    private volatile boolean running = true;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.parseColor("#12151c"));
        root.setPadding(48, 110, 48, 48);

        int iconId = getResources().getIdentifier("ic_launcher", "mipmap", getPackageName());
        if (iconId != 0) {
            ImageView icon = new ImageView(this);
            icon.setImageResource(iconId);
            int size = (int) (getResources().getDisplayMetrics().density * 72);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(size, size);
            lp.gravity = Gravity.CENTER_HORIZONTAL;
            lp.bottomMargin = 24;
            icon.setLayoutParams(lp);
            root.addView(icon);
        }

        root.addView(title("DSH Go渠道自动定位"));
        root.addView(sub("数值留空为动态；填写后覆盖估算参数，单位 px"));

        liveText = sub("当前动态值：加载中…");
        root.addView(liveText);

        String[] cfg = readFirstLine(cfgFile()).split("\\|");
        totalEdit = field(root, "总渠道宽度（px）", cfg.length >= 1 ? cfg[0] : "");
        totalHint = hint(root);
        widthEdit = field(root, "单个渠道宽度（px）", cfg.length >= 2 ? cfg[1] : "");
        widthHint = hint(root);
        countEdit = field(root, "渠道数量", cfg.length >= 3 ? cfg[2] : "");
        countHint = hint(root);
        refreshLive();

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(0, 32, 0, 0);
        Button save = new Button(this);
        save.setText("保存");
        save.setLayoutParams(new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        save.setOnClickListener(v -> {
            String s = num(totalEdit) + "|" + num(widthEdit) + "|" + num(countEdit);
            write(cfgFile(), s);
            notifyChanged();
            hideKeyboard();
            String warn = rangeWarn(num(totalEdit), num(widthEdit), num(countEdit));
            if (warn != null) {
                Toast.makeText(this, "已保存，数值偏差太大，\n位置可能不准。", Toast.LENGTH_LONG).show();
            } else {
                Toast.makeText(this, "已保存：" + s, Toast.LENGTH_SHORT).show();
            }
        });
        Button reset = new Button(this);
        reset.setText("恢复动态");
        reset.setLayoutParams(new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        reset.setOnClickListener(v -> {
            write(cfgFile(), "||");
            totalEdit.setText(""); widthEdit.setText(""); countEdit.setText("");
            notifyChanged();
            Toast.makeText(this, "已恢复动态", Toast.LENGTH_SHORT).show();
        });
        row.addView(save);
        row.addView(reset);
        root.addView(row);

        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setStatusBarColor(Color.parseColor("#12151c"));
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR);
        setContentView(root);
    }

    @Override
    protected void onDestroy() {
        running = false;
        super.onDestroy();
    }

    private void refreshLive() {
        if (!running) return;
        String[] live = readFirstLine(liveFile()).split("\\|");
        String t = live.length >= 3 ? live[0] : "—";
        String w = live.length >= 3 ? live[1] : "—";
        String c = live.length >= 3 ? live[2] : "—";
        liveText.setText("当前动态值：总宽 " + t + " · 渠道宽 " + w + " · 渠道数 " + c);
        updateHints(live);
        new Handler(Looper.getMainLooper()).postDelayed(this::refreshLive, 3000);
    }

    private void updateHints(String[] live) {
        if (live.length < 3) {
            totalHint.setText("先打开一次模型选择面板");
            widthHint.setText("先打开一次模型选择面板");
            countHint.setText("先打开一次模型选择面板");
            return;
        }
        try {
            double t = Double.parseDouble(live[0]);
            double w = Double.parseDouble(live[1]);
            double c = Double.parseDouble(live[2]);
            totalHint.setText("建议 " + Math.round(t * 0.8) + " ~ " + Math.round(t * 1.2));
            widthHint.setText("建议 " + Math.round(w * 0.8) + " ~ " + Math.round(w * 1.2));
            countHint.setText("建议 " + Math.round(c));
        } catch (Throwable ignored) {
            totalHint.setText("");
            widthHint.setText("");
            countHint.setText("");
        }
    }

    /** 返回第一个超出建议范围的字段名，全部在范围内或无动态值时返回 null。 */
    private String rangeWarn(String st, String sw, String sc) {
        try {
            String[] live = readFirstLine(liveFile()).split("\\|");
            if (live.length < 3) return null;
            double t = Double.parseDouble(live[0]);
            double w = Double.parseDouble(live[1]);
            double c = Double.parseDouble(live[2]);
            if (!st.isEmpty()) {
                double v = Double.parseDouble(st);
                if (v < t * 0.8 || v > t * 1.2) return "总渠道宽度";
            }
            if (!sw.isEmpty()) {
                double v = Double.parseDouble(sw);
                if (v < w * 0.8 || v > w * 1.2) return "单个渠道宽度";
            }
            if (!sc.isEmpty()) {
                double v = Double.parseDouble(sc);
                if (Math.abs(v - c) > 0.5) return "渠道数量";
            }
        } catch (Throwable ignored) {}
        return null;
    }

    private void hideKeyboard() {
        try {
            View cur = getCurrentFocus();
            if (cur != null) cur.clearFocus();
            InputMethodManager imm = (InputMethodManager) getSystemService(INPUT_METHOD_SERVICE);
            if (imm != null && cur != null) imm.hideSoftInputFromWindow(cur.getWindowToken(), 0);
        } catch (Throwable ignored) {}
    }

    private TextView hint(LinearLayout parent) {
        TextView t = new TextView(this);
        t.setTextColor(Color.parseColor("#66748c"));
        t.setTextSize(12);
        t.setPadding(4, 4, 0, 10);
        parent.addView(t);
        return t;
    }

    private void notifyChanged() {
        try {
            sendBroadcast(new Intent(CFG_CHANGED));
        } catch (Throwable ignored) {}
    }

    private File cfgFile() { return new File(getFilesDir(), "cas.cfg"); }
    private File liveFile() { return new File(getFilesDir(), "cas.live"); }

    private TextView title(String s) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextColor(Color.WHITE);
        t.setTextSize(22);
        t.setTypeface(null, Typeface.BOLD);
        t.setGravity(Gravity.CENTER_HORIZONTAL);
        t.setPadding(0, 0, 0, 16);
        return t;
    }

    private TextView sub(String s) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextColor(Color.parseColor("#9aa6bd"));
        t.setTextSize(13);
        t.setPadding(0, 8, 0, 20);
        return t;
    }

    private EditText field(LinearLayout parent, String label, String initial) {
        TextView t = new TextView(this);
        t.setText(label);
        t.setTextColor(Color.parseColor("#d5deee"));
        t.setTextSize(14);
        t.setPadding(0, 12, 0, 6);
        parent.addView(t);
        EditText e = new EditText(this);
        e.setHint("动态");
        e.setText(initial);
        e.setInputType(android.text.InputType.TYPE_CLASS_NUMBER | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL);
        e.setTextColor(Color.WHITE);
        e.setHintTextColor(Color.parseColor("#66748c"));
        e.setBackgroundColor(Color.parseColor("#1e2430"));
        e.setPadding(24, 20, 24, 20);
        parent.addView(e);
        return e;
    }

    private static String num(EditText e) {
        String s = e.getText().toString().trim();
        if (s.isEmpty()) return "";
        try {
            double v = Double.parseDouble(s);
            return v > 0 ? s : "";
        } catch (NumberFormatException ex) {
            return "";
        }
    }

    /** 读最后一条完整行（忽略尾部截断片段）。 */
    private static String readFirstLine(File f) {
        try {
            FileInputStream in = new FileInputStream(f);
            byte[] b = new byte[4096];
            int n = in.read(b);
            in.close();
            if (n <= 0) return "";
            String s = new String(b, 0, n, StandardCharsets.UTF_8);
            int end = s.lastIndexOf('\n');
            if (end < 0) return s.trim();
            String head = s.substring(0, end);
            int start = head.lastIndexOf('\n');
            return (start < 0 ? head : head.substring(start + 1)).trim();
        } catch (Throwable ignored) {
            return "";
        }
    }

    private static void write(File f, String s) {
        try {
            FileOutputStream out = new FileOutputStream(f);
            out.write(s.getBytes(StandardCharsets.UTF_8));
            out.close();
        } catch (Throwable ignored) {}
    }
}
