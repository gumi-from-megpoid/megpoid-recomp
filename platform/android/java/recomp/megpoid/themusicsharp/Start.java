package recomp.megpoid.themusicsharp;

import android.app.Activity;
import android.content.Intent;
import android.content.res.AssetManager;
import android.graphics.Color;
import android.os.Bundle;
import android.view.Gravity;
import android.view.WindowManager;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

/** Puts the game's files, which come in the app, where C can open them; then starts the game. */
public final class Start extends Activity {
    private ProgressBar bar;
    private TextView text;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        String want;
        try { want = read("files.txt"); } catch (IOException e) { want = ""; }     /* an app without the game: it says so itself */
        final String list = want;
        final File done = new File(getFilesDir(), "unpacked.txt");
        if (list.isEmpty() || list.equals(have(done))) { go(); return; }
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        show();
        new Thread(() -> {
            try {
                String why = unpack(list, done);
                runOnUiThread(() -> { if (why == null) go(); else fail(why); });
            } catch (IOException e) { runOnUiThread(() -> fail(getString(R.string.failed, e.getMessage()))); }
        }, "unpack").start();
    }

    private void go() {
        Intent game = new Intent(this, Game.class);
        if (getIntent().getExtras() != null) game.putExtras(getIntent());
        startActivity(game);
        finish();
        overridePendingTransition(0, 0);
    }

    private void fail(String why) { text.setText(why); bar.setVisibility(ProgressBar.INVISIBLE); }

    private void show() {
        float d = getResources().getDisplayMetrics().density;
        LinearLayout all = new LinearLayout(this);
        all.setOrientation(LinearLayout.VERTICAL);
        all.setGravity(Gravity.CENTER);
        ImageView icon = new ImageView(this);
        icon.setImageResource(R.mipmap.ic_launcher);
        all.addView(icon, new LinearLayout.LayoutParams((int) (112 * d), (int) (112 * d)));
        text = new TextView(this);
        text.setText(R.string.unpacking);
        text.setTextColor(Color.WHITE);
        text.setTextSize(17);
        text.setGravity(Gravity.CENTER);
        text.setPadding((int) (24 * d), (int) (22 * d), (int) (24 * d), (int) (14 * d));
        all.addView(text);
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        all.addView(bar, new LinearLayout.LayoutParams((int) (340 * d), LinearLayout.LayoutParams.WRAP_CONTENT));
        setContentView(all);
    }

    private String read(String asset) throws IOException {
        StringBuilder all = new StringBuilder();
        try (BufferedReader in = new BufferedReader(new InputStreamReader(getAssets().open(asset), StandardCharsets.UTF_8))) {
            for (String l; (l = in.readLine()) != null; ) all.append(l).append('\n');
        }
        return all.toString();
    }

    private static String have(File f) {
        try { return new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8); } catch (IOException e) { return null; }
    }

    /** Lines of files.txt: size, a tab, path. Null if all went well, or what is to be told. */
    private String unpack(String list, File done) throws IOException {
        List<String> paths = new ArrayList<>();
        List<Long> sizes = new ArrayList<>();
        long all = 0, need = 0, did = 0;
        Files.deleteIfExists(done.toPath());
        for (String l : list.split("\n")) {
            int tab = l.indexOf('\t');
            if (tab < 0) continue;                  /* the version */
            long size = Long.parseLong(l.substring(0, tab));
            String path = l.substring(tab + 1);
            paths.add(path);
            sizes.add(size);
            all += size;
            need += Math.max(0, size - new File(getFilesDir(), path).length());
        }
        long more = need + (16L << 20) - getFilesDir().getUsableSpace();
        if (more > 0) return getString(R.string.no_room, (more >> 20) + 1);
        AssetManager assets = getAssets();
        byte[] part = new byte[1 << 20];
        for (int i = 0; i < paths.size(); i++) {
            File to = new File(getFilesDir(), paths.get(i));
            File folder = to.getParentFile();
            if (folder != null) folder.mkdirs();
            try (InputStream in = assets.open(paths.get(i), AssetManager.ACCESS_STREAMING); FileOutputStream out = new FileOutputStream(to)) {
                for (int n; (n = in.read(part)) > 0; ) {
                    out.write(part, 0, n);
                    did += n;
                    bar.setProgress((int) (did * 1000 / Math.max(1, all)));
                }
            }
            if (to.length() != sizes.get(i)) throw new IOException(paths.get(i));
        }
        Files.write(done.toPath(), list.getBytes(StandardCharsets.UTF_8));
        return null;
    }
}
