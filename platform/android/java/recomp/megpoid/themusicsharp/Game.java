package recomp.megpoid.themusicsharp;

import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.net.wifi.WifiManager;
import android.os.Bundle;
import android.util.Log;

import org.libsdl.app.SDLActivity;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;

/** The game itself: C, in libmain.so. */
public final class Game extends SDLActivity {
    private WifiManager.MulticastLock lock;

    @Override protected String[] getLibraries() { return new String[] { "SDL3", "main" }; }

    @Override protected String[] getArguments() {
        /* For tests, in builds that may be debugged only: am start -n .../.Start --es env "A=1;B=2" */
        String env = getIntent().getStringExtra("env");
        if (env != null && (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0) for (String one : env.split(";")) {
            int at = one.indexOf('=');
            if (at > 0) nativeSetenv(one.substring(0, at), one.substring(at + 1));
        }
        return new String[0];
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        /* Rooms on the same network are found by broadcast, which phones do not listen to by themselves. */
        try {
            lock = ((WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE)).createMulticastLock("rooms");
            lock.acquire();
        } catch (RuntimeException e) { Log.w("megpoid", e); }
    }

    @Override protected void onDestroy() {
        if (lock != null && lock.isHeld()) lock.release();
        super.onDestroy();
    }

    /** For src/port/http_android.c: three digits of the status and then the answer, or null if there was none. */
    static byte[] http(String method, String url, String bearer, byte[] body, int most) {
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL(url).openConnection();
            c.setConnectTimeout(15000);
            c.setReadTimeout(15000);
            c.setInstanceFollowRedirects(false);
            c.setUseCaches(false);
            c.setRequestMethod(method);
            c.setRequestProperty("User-Agent", "megpoid");
            if (bearer != null) c.setRequestProperty("Authorization", "Bearer " + bearer);
            if (body != null) {
                c.setDoOutput(true);
                c.setRequestProperty("Content-Type", "text/plain; charset=utf-8");
                c.setFixedLengthStreamingMode(body.length);
                c.getOutputStream().write(body);
            }
            int status = c.getResponseCode();
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            out.write(String.valueOf(status).getBytes(StandardCharsets.US_ASCII));
            InputStream in = status < 400 ? c.getInputStream() : c.getErrorStream();
            byte[] part = new byte[8192];
            for (int n, left = most; in != null && left > 0 && (n = in.read(part, 0, Math.min(left, part.length))) > 0; left -= n) out.write(part, 0, n);
            return out.toByteArray();
        } catch (IOException | RuntimeException e) {
            Log.w("megpoid", e);
            return null;
        } finally { if (c != null) c.disconnect(); }
    }
}
