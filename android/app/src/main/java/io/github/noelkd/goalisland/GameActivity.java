package io.github.noelkd.goalisland;

import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.ApplicationExitInfo;
import android.app.NativeActivity;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.WindowManager;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.util.List;

/** The game itself is C++ (raylib). This hides the bars of the system and offers a report if the game crashed last time. */
public class GameActivity extends NativeActivity {
    static {
        System.loadLibrary("test_goals");
    }

    private File running;  // is there while the game is on the screen

    @Override
    protected void onCreate(Bundle state) {
        running = new File(getFilesDir(), "running");
        final boolean crashed = running.exists();
        final String report = crashed ? report() : null;  // before the game starts a new log
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        hideBars();
        if (crashed) offer(report);
    }

    @Override
    protected void onResume() {
        super.onResume();
        try {
            running.createNewFile();
        } catch (IOException e) {
            // then there is no report next time
        }
    }

    @Override
    protected void onPause() {
        running.delete();
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        System.exit(0);  // the game keeps its state in globals, so the next start needs a fresh process
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) hideBars();
    }

    @SuppressWarnings("deprecation")
    private void hideBars() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    private String report() {
        StringBuilder s = new StringBuilder("Goal Island on ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL)
                .append(", Android ").append(Build.VERSION.RELEASE).append(" (").append(Build.DISPLAY).append(")\n");
        if (Build.VERSION.SDK_INT >= 30) {
            ActivityManager am = getSystemService(ActivityManager.class);
            List<ApplicationExitInfo> ends = am.getHistoricalProcessExitReasons(null, 0, 1);
            for (ApplicationExitInfo e : ends)
                s.append("Ended: reason ").append(e.getReason()).append(", status ").append(e.getStatus()).append(", ")
                        .append(e.getDescription()).append(", ").append(e.getPss() / 1024).append(" MB\n");
        }
        File log = new File(getFilesDir(), "log.txt");
        byte[] b = new byte[(int) Math.min(log.length(), 16000)];
        try (FileInputStream in = new FileInputStream(log)) {
            in.skip(log.length() - b.length);
            int n = in.read(b);
            if (n > 0) s.append(new String(b, 0, n, "UTF-8"));
        } catch (IOException e) {
            s.append("no log\n");
        }
        return s.toString();
    }

    private void offer(final String report) {
        new AlertDialog.Builder(this)
                .setTitle("Goal Island stopped last time")
                .setMessage("Share a report of what happened? It holds the phone's model, its Android version and the log of the game.")
                .setPositiveButton("Share", (d, w) -> startActivity(Intent.createChooser(
                        new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, report), "Share the report")))
                .setNegativeButton("Just play", null)
                .show();
    }
}
