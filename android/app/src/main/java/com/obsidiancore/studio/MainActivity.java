// SPDX-License-Identifier: MIT - Obsidian Core Studio, see LICENSE
package com.obsidiancore.studio;

import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ActivityInfo;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.MediaStore;
import android.provider.OpenableColumns;
import android.text.InputType;
import android.view.Choreographer;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.widget.Toast;
import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.appcompat.app.AlertDialog;
import androidx.appcompat.app.AppCompatActivity;
import androidx.core.content.FileProvider;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;
import org.json.JSONArray;
import org.json.JSONObject;

public class MainActivity extends AppCompatActivity implements Choreographer.FrameCallback {
    static { System.loadLibrary("obsidian_native"); }

    private static final String PREFS = "obsidian_core_prefs";
    private static final String PREF_FONT_FAMILY = "font_family";
    private static final String PREF_AI_KEY = "ai_openrouter_key";
    private static final String PREF_FONT_SIZE = "font_size";
    private static final String PREF_THEME = "theme";
    private static final String PREF_TAB_SPACES = "tab_spaces";
    private static final String PREF_LINE_NUMS = "line_numbers";
    private static final String PREF_CUSTOM_FONT = "custom_font_path";

    private ProjectStore store;
    private StudioSurfaceView surfaceView;
    private boolean surfaceReady = false;
    private boolean runningLoop = false;
    private long lastFrameNs = 0L;
    private String pendingTexProj = "";
    private String pendingTexNode = "";
    private String pendingModelProj = "";
    private String pendingModelNode = "";

    private final ActivityResultLauncher<String[]> fontPicker =
        registerForActivityResult(new ActivityResultContracts.OpenDocument(), uri -> {
            if (uri != null) importCustomFont(uri);
        });

    private final ActivityResultLauncher<String[]> texturePicker =
        registerForActivityResult(new ActivityResultContracts.OpenDocument(), uri -> {
            if (uri != null) importNodeTexture(uri);
        });

    private final ActivityResultLauncher<String[]> modelPicker =
        registerForActivityResult(new ActivityResultContracts.OpenDocument(), uri -> {
            if (uri != null) importNodeModel(uri);
        });

    private final ActivityResultLauncher<String[]> gameImportPicker =
        registerForActivityResult(new ActivityResultContracts.OpenDocument(), uri -> {
            if (uri != null) importGameArchive(uri);
        });

    private final ActivityResultLauncher<String[]> iconPicker =
        registerForActivityResult(new ActivityResultContracts.OpenDocument(), uri -> {
            if (uri != null) importAppIcon(uri);
        });

    @SuppressWarnings("deprecation")
    private void hideSystemBars() {
        WindowCompat.setDecorFitsSystemWindows(getWindow(), false);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
        View decor = getWindow().getDecorView();
        WindowInsetsControllerCompat controller = WindowCompat.getInsetsController(getWindow(), decor);
        if (controller != null) {
            controller.hide(WindowInsetsCompat.Type.systemBars());
            controller.setSystemBarsBehavior(WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        }
        decor.setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
        );
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        hideSystemBars();
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        store = new ProjectStore(this);
        ensureDefaultProjects();

        SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
        int fam = p.getInt(PREF_FONT_FAMILY, 0);
        int sz = p.getInt(PREF_FONT_SIZE, 14);
        int theme = p.getInt(PREF_THEME, 0);
        int tabs = p.getInt(PREF_TAB_SPACES, 4);
        boolean lineNums = p.getBoolean(PREF_LINE_NUMS, true);
        String customFont = p.getString(PREF_CUSTOM_FONT, "");

        List<File> list = store.projects();
        File initial = null;
        for (File f : list) {
            if (store.is3DProject(f) && (new File(f, "scripts/player.obs").isFile() || new File(f, "scripts/player.lua").isFile())) {
                initial = f;
                break;
            }
        }
        if (initial == null) {
            for (File f : list) {
                if (store.is3DProject(f)) { initial = f; break; }
            }
        }
        if (initial == null && !list.isEmpty()) initial = list.get(0);
        String initName = initial != null ? initial.getName() : "3D Игра";
        boolean is3D = initial != null && store.is3DProject(initial);

        float density = getResources().getDisplayMetrics().density;
        nativeStudioInit(store.root.getAbsolutePath(), initName, is3D, density, fam, sz, theme, tabs, lineNums, customFont);

        surfaceView = new StudioSurfaceView(this);
        setContentView(surfaceView);
    }

    private void ensureDefaultProjects() {
        store.upgradeLegacySdk();
        store.upgradeLegacySnakeIfUntouched();
        List<File> list = store.projects();
        boolean has3DJoystick = false, hasSnake = false;
        for (File f : list) {
            if (store.is3DProject(f) && (new File(f, "scripts/player.obs").isFile() || new File(f, "scripts/player.lua").isFile())) {
                has3DJoystick = true;
            }
            if (f.getName().contains("Змейка")) hasSnake = true;
        }
        try {
            if (!has3DJoystick) store.create3DScratchProject("3D Игра");
            if (!hasSnake) store.createSnakeProject("Змейка");
        } catch (Exception ignored) {
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        hideSystemBars();
        if (!runningLoop) {
            runningLoop = true;
            lastFrameNs = 0L;
            Choreographer.getInstance().postFrameCallback(this);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemBars();
    }

    @Override
    protected void onPause() {
        runningLoop = false;
        Choreographer.getInstance().removeFrameCallback(this);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        runningLoop = false;
        Choreographer.getInstance().removeFrameCallback(this);
        nativeVulkanDestroy();
        nativeStudioDestroy();
        super.onDestroy();
    }

    @Override
    public void doFrame(long frameTimeNanos) {
        if (!runningLoop) return;
        // Post the next frame FIRST. nativeVulkanDraw() blocks inside present until the next
        // vertical sync, and posting the callback after that point schedules it for the sync
        // after the one we just missed - which pins the whole app to 30 Hz on a 60 Hz screen.
        Choreographer.getInstance().postFrameCallback(this);
        float dt = 0.016f;
        if (lastFrameNs != 0L) {
            dt = Math.max(0.001f, Math.min(0.05f, (frameTimeNanos - lastFrameNs) / 1_000_000_000.0f));
        }
        lastFrameNs = frameTimeNanos;
        nativeStudioStep(dt);
        if (surfaceReady) nativeVulkanDraw();
    }

    private void importCustomFont(Uri uri) {
        try (InputStream in = getContentResolver().openInputStream(uri)) {
            if (in == null) return;
            File dir = new File(getFilesDir(), "fonts");
            if (!dir.exists()) dir.mkdirs();
            File dst = new File(dir, "custom_font.ttf");
            try (FileOutputStream out = new FileOutputStream(dst)) {
                byte[] buf = new byte[16384];
                int n;
                while ((n = in.read(buf)) >= 0) out.write(buf, 0, n);
            }
            nativeStudioSetCustomFont(dst.getAbsolutePath());
        } catch (Exception ignored) {
        }
    }

    @SuppressWarnings("unused")
    public void nativeCbSetKeyboard(boolean show) {
        runOnUiThread(() -> {
            if (surfaceView == null) return;
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm == null) return;
            if (show) {
                surfaceView.requestFocus();
                imm.showSoftInput(surfaceView, InputMethodManager.SHOW_IMPLICIT);
            } else {
                imm.hideSoftInputFromWindow(surfaceView.getWindowToken(), 0);
                hideSystemBars();
            }
        });
    }

    private String queryDisplayName(Uri uri) {
        try (Cursor c = getContentResolver().query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                String n = c.getString(0);
                if (n != null) return n;
            }
        } catch (Exception ignored) {
        }
        return "";
    }

    private void importNodeModel(Uri uri) {
        if (pendingModelProj.isEmpty()) return;
        try {
            File projDir = new File(store.root, pendingModelProj);
            File dir = new File(projDir, "assets");
            if (!dir.exists()) dir.mkdirs();
            byte[] data;
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                if (in == null) return;
                data = in.readAllBytes();
            }
            boolean isGlb = data.length >= 4 && data[0] == 'g' && data[1] == 'l' && data[2] == 'T' && data[3] == 'F';
            String dname = queryDisplayName(uri).toLowerCase();
            if (!isGlb && dname.endsWith(".glb")) isGlb = true;
            String ext = isGlb ? ".glb" : ".gltf";
            String base = "model_" + System.currentTimeMillis();
            if (!dname.isEmpty()) {
                int dot = dname.lastIndexOf('.');
                String stem = (dot > 0 ? dname.substring(0, dot) : dname).replaceAll("[^a-zA-Z0-9_-]", "_");
                if (!stem.isEmpty()) base = stem + "_" + (System.currentTimeMillis() % 10000);
            }
            String relPath = "assets/" + base + ext;
            File dst = new File(projDir, relPath);
            try (OutputStream out = new FileOutputStream(dst)) {
                out.write(data);
            }
            nativeStudioApplyModel(pendingModelNode, relPath);
        } catch (Exception ignored) {
        }
    }

    private void importNodeTexture(Uri uri) {
        if (pendingTexProj.isEmpty() || pendingTexNode.isEmpty()) return;
        try {
            File projDir = new File(store.root, pendingTexProj);
            File dir = new File(projDir, "assets");
            if (!dir.exists()) dir.mkdirs();
            String mime = getContentResolver().getType(uri);
            String ext = (mime != null && (mime.contains("jpeg") || mime.contains("jpg"))) ? ".jpg" : ".png";
            String relPath = "assets/tex_" + System.currentTimeMillis() + ext;
            File dst = new File(projDir, relPath);
            try (InputStream in = getContentResolver().openInputStream(uri);
                 OutputStream out = new FileOutputStream(dst)) {
                if (in == null) return;
                byte[] buf = new byte[8192];
                int n;
                while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            }
            nativeStudioApplyTexture(pendingTexNode, relPath);
        } catch (Exception ignored) {
        }
    }

    @SuppressWarnings("unused")
    public void nativeCbOpenFontPicker() {
        runOnUiThread(() -> fontPicker.launch(new String[]{"*/*"}));
    }

    @SuppressWarnings("unused")
    public void nativeCbOpenTexturePicker(String projectName, String nodeId) {
        pendingTexProj = projectName != null ? projectName : "";
        pendingTexNode = nodeId != null ? nodeId : "";
        runOnUiThread(() -> texturePicker.launch(new String[]{"image/*"}));
    }

    @SuppressWarnings("unused")
    public void nativeCbOpenModelPicker(String projectName, String nodeId) {
        pendingModelProj = projectName != null ? projectName : "";
        pendingModelNode = nodeId != null ? nodeId : "";
        runOnUiThread(() -> modelPicker.launch(new String[]{"*/*"}));
    }

    // ---------------------------------------------------------------------
    // AI assistant (OpenRouter). The key stays in SharedPreferences on the device
    // and is only used as the Authorization header of the request it authorises.
    // ---------------------------------------------------------------------
    @SuppressWarnings("unused")
    public String nativeCbLoadAiKey() {
        return getSharedPreferences(PREFS, MODE_PRIVATE).getString(PREF_AI_KEY, "");
    }

    @SuppressWarnings("unused")
    public void nativeCbSaveAiKey(String key) {
        getSharedPreferences(PREFS, MODE_PRIVATE).edit()
            .putString(PREF_AI_KEY, key == null ? "" : key.trim()).apply();
    }

    @SuppressWarnings("unused")
    public void nativeCbAiChat(String key, String model, String messagesJson) {
        new Thread(() -> {
            HttpURLConnection conn = null;
            try {
                if (key == null || key.trim().isEmpty()) throw new IllegalStateException("OpenRouter key is empty");
                JSONObject body = new JSONObject();
                body.put("model", model == null || model.trim().isEmpty()
                        ? "deepseek/deepseek-chat-v3-0324:free" : model.trim());
                body.put("messages", new JSONArray(messagesJson));
                body.put("temperature", 0.3);
                body.put("max_tokens", 2600);
                body.put("stream", true);
                // Let OpenRouter pick the fastest provider for this model.
                body.put("provider", new JSONObject().put("sort", "throughput"));

                conn = (HttpURLConnection) new URL("https://openrouter.ai/api/v1/chat/completions").openConnection();
                conn.setRequestMethod("POST");
                conn.setConnectTimeout(20000);
                conn.setReadTimeout(180000);
                conn.setRequestProperty("Authorization", "Bearer " + key.trim());
                conn.setRequestProperty("Content-Type", "application/json");
                conn.setRequestProperty("Accept", "text/event-stream");
                conn.setRequestProperty("HTTP-Referer", "https://github.com/JavaScript1111/Odsidron");
                conn.setRequestProperty("X-Title", "Obsidian Core Studio");
                conn.setDoOutput(true);
                try (OutputStream os = conn.getOutputStream()) {
                    os.write(body.toString().getBytes(StandardCharsets.UTF_8));
                }
                int code = conn.getResponseCode();
                if (code >= 400) {
                    throw new IllegalStateException("HTTP " + code + ": " + readAll(conn.getErrorStream()));
                }
                // Server-sent events: every "data:" line carries a content delta, so the chat can
                // show progress instead of freezing until the whole answer is finished.
                StringBuilder full = new StringBuilder();
                StringBuilder raw = new StringBuilder();
                long lastPush = 0;
                try (BufferedReader br = new BufferedReader(
                        new InputStreamReader(conn.getInputStream(), StandardCharsets.UTF_8))) {
                    String line;
                    while ((line = br.readLine()) != null) {
                        if (raw.length() < 200000) raw.append(line).append('\n');
                        if (!line.startsWith("data:")) continue;
                        String data = line.substring(5).trim();
                        if (data.isEmpty() || data.equals("[DONE]")) {
                            if (data.equals("[DONE]")) break;
                            continue;
                        }
                        JSONObject chunk;
                        try {
                            chunk = new JSONObject(data);
                        } catch (Exception ignored) {
                            continue;
                        }
                        JSONArray choices = chunk.optJSONArray("choices");
                        if (choices == null || choices.length() == 0) continue;
                        JSONObject delta = choices.getJSONObject(0).optJSONObject("delta");
                        if (delta == null) continue;
                        String piece = delta.optString("content", "");
                        if (piece.isEmpty()) continue;
                        full.append(piece);
                        long now = System.currentTimeMillis();
                        if (now - lastPush > 150) {
                            lastPush = now;
                            nativeStudioAiStream(full.toString());
                        }
                    }
                }
                if (full.length() == 0) {
                    // Some providers ignore "stream" and answer with one JSON document.
                    String text = raw.toString().trim();
                    if (text.startsWith("{")) {
                        try {
                            JSONObject whole = new JSONObject(text);
                            JSONArray ch = whole.optJSONArray("choices");
                            if (ch != null && ch.length() > 0) {
                                JSONObject msg = ch.getJSONObject(0).optJSONObject("message");
                                if (msg != null) full.append(msg.optString("content", ""));
                            }
                        } catch (Exception ignored) {
                        }
                    }
                }
                if (full.length() == 0) throw new IllegalStateException("The model returned an empty answer");
                nativeStudioAiResult(true, full.toString());
            } catch (Exception e) {
                nativeStudioAiResult(false, describeAiError(e));
            } finally {
                if (conn != null) conn.disconnect();
            }
        }, "ObsidianAi").start();
    }

    private static String readAll(InputStream is) throws Exception {
        StringBuilder sb = new StringBuilder();
        if (is != null) {
            try (BufferedReader br = new BufferedReader(new InputStreamReader(is, StandardCharsets.UTF_8))) {
                String line;
                while ((line = br.readLine()) != null) sb.append(line).append('\n');
            }
        }
        return sb.toString().trim();
    }

    @SuppressWarnings("unused")
    public void nativeCbAiModels(String key) {
        new Thread(() -> {
            try {
                if (key == null || key.trim().isEmpty()) throw new IllegalStateException("OpenRouter key is empty");
                String raw = openRouter("https://openrouter.ai/api/v1/models", "GET", null, key.trim());
                JSONObject json = new JSONObject(raw);
                JSONArray data = json.optJSONArray("data");
                // The catalogue has ~800 entries and most of them are paid: picking one of those
                // gives 402/404 and looks like "half of the models are missing". Keep only the
                // free tier (":free") so every row in the picker is actually usable.
                java.util.TreeSet<String> free = new java.util.TreeSet<>();
                java.util.TreeSet<String> all = new java.util.TreeSet<>();
                if (data != null) {
                    for (int i = 0; i < data.length(); i++) {
                        String id = data.getJSONObject(i).optString("id", "");
                        if (id.isEmpty()) continue;
                        if (id.endsWith(":free")) free.add(id);
                        all.add(id);
                    }
                }
                java.util.TreeSet<String> pick = free.isEmpty() ? all : free;
                StringBuilder sb = new StringBuilder();
                int n = 0;
                for (String id : pick) {
                    if (n++ >= 400) break;
                    if (sb.length() > 0) sb.append('\n');
                    sb.append(id);
                }
                nativeStudioAiModels(sb.toString());
            } catch (Exception e) {
                nativeStudioAiModels("");
                nativeStudioAiResult(false, describeAiError(e));
            }
        }, "ObsidianAiModels").start();
    }

    private static String describeAiError(Exception e) {
        String msg = e.getMessage() != null ? e.getMessage() : e.toString();
        if (msg.contains("401") || msg.toLowerCase(Locale.US).contains("unauthorized")) {
            return "Key rejected (401). Check the OpenRouter key.";
        }
        if (msg.contains("402")) return "OpenRouter: not enough credits on this key.";
        if (msg.contains("429")) return "OpenRouter: rate limited, try again in a moment.";
        if (msg.contains("404")) return "Model or provider not found (404). Pick another model with the chip above the chat.";
        if (msg.length() > 400) msg = msg.substring(0, 400) + "...";
        return msg;
    }

    private static String openRouter(String url, String method, String body, String key) throws Exception {
        HttpURLConnection conn = (HttpURLConnection) new URL(url).openConnection();
        conn.setRequestMethod(method);
        conn.setConnectTimeout(20000);
        conn.setReadTimeout(120000);
        conn.setRequestProperty("Authorization", "Bearer " + key);
        conn.setRequestProperty("Content-Type", "application/json");
        conn.setRequestProperty("HTTP-Referer", "https://github.com/JavaScript1111/Odsidron");
        conn.setRequestProperty("X-Title", "Obsidian Core Studio");
        if (body != null) {
            conn.setDoOutput(true);
            try (OutputStream os = conn.getOutputStream()) {
                os.write(body.getBytes(StandardCharsets.UTF_8));
            }
        }
        int code = conn.getResponseCode();
        InputStream is = code >= 400 ? conn.getErrorStream() : conn.getInputStream();
        StringBuilder sb = new StringBuilder();
        if (is != null) {
            try (BufferedReader br = new BufferedReader(new InputStreamReader(is, StandardCharsets.UTF_8))) {
                String line;
                while ((line = br.readLine()) != null) sb.append(line).append('\n');
            }
        }
        conn.disconnect();
        if (code >= 400) throw new IllegalStateException("HTTP " + code + ": " + sb.toString().trim());
        return sb.toString();
    }

    @SuppressWarnings("unused")
    public void nativeCbOpenIconPicker() {
        runOnUiThread(() -> iconPicker.launch(new String[]{"image/*"}));
    }

    private void importAppIcon(Uri uri) {
        try {
            File dir = new File(getFilesDir(), "icons");
            if (!dir.exists()) dir.mkdirs();
            String mime = getContentResolver().getType(uri);
            String ext = (mime != null && (mime.contains("jpeg") || mime.contains("jpg"))) ? ".jpg" : ".png";
            File dst = new File(dir, "icon_" + System.currentTimeMillis() + ext);
            try (InputStream in = getContentResolver().openInputStream(uri);
                 OutputStream out = new FileOutputStream(dst)) {
                if (in == null) return;
                byte[] buf = new byte[8192];
                int n;
                while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            }
            nativeStudioSetAppIcon(dst.getAbsolutePath());
        } catch (Exception e) {
            Toast.makeText(this, "Icon not imported: " + e.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    @SuppressWarnings("unused")
    public void nativeCbBuildApk(String projectName, String appName, boolean is3D, String pkgId,
                                 String versionName, int versionCode, String iconPath,
                                 String keyAlias, String keyPass) {
        new Thread(() -> {
            try {
                File projDir = new File(store.root, projectName);
                String safeName = (appName != null && !appName.trim().isEmpty() ? appName.trim() : projectName)
                    .replaceAll("[^a-zA-Z0-9._-]", "_");
                if (safeName.isEmpty()) safeName = "ObsidianGame";
                File outApk = new File(new File(getFilesDir(), "exports"),
                    safeName + "-" + versionCode + ".apk");
                ApkBuilder.BuildOptions opts = new ApkBuilder.BuildOptions();
                opts.appName = appName;
                opts.packageId = pkgId;
                opts.versionName = versionName;
                opts.versionCode = versionCode;
                opts.iconPath = iconPath;
                opts.keyAlias = keyAlias;
                opts.keyPassword = keyPass;
                ApkBuilder.BuildResult res = ApkBuilder.buildFromApp(
                    MainActivity.this, projDir, projectName, is3D, outApk, opts);
                double mb = res.apkFile.length() / (1024.0 * 1024.0);
                String msg = String.format(Locale.US,
                    "APK ready: %s (%.2f MB, %d scripts compiled, %d files, %s +%d)",
                    res.apkFile.getName(), mb, res.compiledScripts, res.totalFiles,
                    versionName, versionCode);
                nativeStudioApkResult(true, msg);
                runOnUiThread(() -> showApkBuiltDialog(res, appName));
            } catch (Exception e) {
                String err = "APK build failed: " + (e.getMessage() != null ? e.getMessage() : e.toString());
                nativeStudioApkResult(false, err);
                runOnUiThread(() -> new AlertDialog.Builder(MainActivity.this)
                    .setTitle("APK Build Failed")
                    .setMessage(err)
                    .setPositiveButton("OK", (d, w) -> hideSystemBars())
                    .setOnDismissListener(d -> hideSystemBars())
                    .show());
            }
        }, "ObsidianApkBuilder").start();
    }

    private void showApkBuiltDialog(ApkBuilder.BuildResult res, String appName) {
        double mb = res.apkFile.length() / (1024.0 * 1024.0);
        String summary = String.format(Locale.US,
            "App: %s\nPackage: %s\nScripts compiled: %d\nAssets & files: %d\nSize: %.2f MB\nPath: %s",
            appName, res.packageId, res.compiledScripts, res.totalFiles, mb, res.apkFile.getAbsolutePath());
        Uri apkUri = FileProvider.getUriForFile(this, "com.obsidiancore.studio.fileprovider", res.apkFile);

        // The app deliberately does not install packages itself (that needs the
        // REQUEST_INSTALL_PACKAGES permission, which makes the installer warn that the
        // app may harm the device). The APK is saved to Downloads and installed from
        // the file manager / share sheet instead.
        new AlertDialog.Builder(this)
            .setTitle("APK Built Successfully")
            .setMessage(summary)
            .setPositiveButton("Save to Downloads", (d, w) -> saveApkToDownloads(res.apkFile))
            .setNeutralButton("Share", (d, w) -> {
                Intent share = new Intent(Intent.ACTION_SEND);
                share.setType("application/vnd.android.package-archive");
                share.putExtra(Intent.EXTRA_STREAM, apkUri);
                share.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                startActivity(Intent.createChooser(share, "Export " + res.apkFile.getName()));
            })
            .setNegativeButton("Close", (d, w) -> hideSystemBars())
            .setOnDismissListener(d -> hideSystemBars())
            .show();
    }

    private void saveApkToDownloads(File apkFile) {
        String name = apkFile.getName();
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                ContentValues values = new ContentValues();
                values.put(MediaStore.Downloads.DISPLAY_NAME, name);
                values.put(MediaStore.Downloads.MIME_TYPE, "application/vnd.android.package-archive");
                values.put(MediaStore.Downloads.IS_PENDING, 1);
                Uri item = getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
                if (item == null) throw new java.io.IOException("cannot create Downloads entry");
                try (InputStream in = new FileInputStream(apkFile);
                     OutputStream out = getContentResolver().openOutputStream(item)) {
                    if (out == null) throw new java.io.IOException("cannot open Downloads stream");
                    byte[] buf = new byte[65536];
                    int n;
                    while ((n = in.read(buf)) >= 0) out.write(buf, 0, n);
                }
                values.clear();
                values.put(MediaStore.Downloads.IS_PENDING, 0);
                getContentResolver().update(item, values, null, null);
                Toast.makeText(this, "Saved to Downloads/" + name, Toast.LENGTH_LONG).show();
            } else {
                File dir = getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS);
                if (dir == null) dir = new File(getFilesDir(), "exports");
                if (!dir.exists()) dir.mkdirs();
                File dst = new File(dir, name);
                try (InputStream in = new FileInputStream(apkFile);
                     OutputStream out = new FileOutputStream(dst)) {
                    byte[] buf = new byte[65536];
                    int n;
                    while ((n = in.read(buf)) >= 0) out.write(buf, 0, n);
                }
                Toast.makeText(this, "Saved to " + dst.getAbsolutePath(), Toast.LENGTH_LONG).show();
            }
        } catch (Exception e) {
            Toast.makeText(this, "Save failed: " + e.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    @SuppressWarnings("unused")
    public void nativeCbSetOrientation(boolean portrait) {
        runOnUiThread(() -> setRequestedOrientation(
            portrait ? ActivityInfo.SCREEN_ORIENTATION_PORTRAIT
                     : ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE));
    }

    // ---------------------------------------------------------------------
    // Game archive: a project folder packed into a .obsgame zip (save) and
    // unpacked back into the projects folder (import).
    // ---------------------------------------------------------------------
    @SuppressWarnings("unused")
    public void nativeCbSaveGame(String projectName) {
        new Thread(() -> {
            try {
                File proj = new File(store.root, projectName);
                if (!proj.isDirectory()) throw new IllegalStateException("project not found");
                File out = new File(getCacheDir(), projectName + ".obsgame");
                int files = zipFolder(proj, out);
                String saved = saveToDownloads(out, projectName + ".obsgame");
                nativeStudioGameResult(true, "Saved " + files + " files to " + saved);
            } catch (Exception e) {
                nativeStudioGameResult(false, "Save failed: " + e.getMessage());
            }
        }, "ObsidianSaveGame").start();
    }

    @SuppressWarnings("unused")
    public void nativeCbImportGame() {
        runOnUiThread(() -> gameImportPicker.launch(new String[]{
            "application/zip", "application/x-zip-compressed", "application/octet-stream", "*/*"}));
    }

    private static int zipFolder(File dir, File out) throws Exception {
        int count = 0;
        String base = dir.getParentFile().getAbsolutePath() + "/";
        try (ZipOutputStream zos = new ZipOutputStream(new java.io.BufferedOutputStream(new FileOutputStream(out)))) {
            ArrayList<File> stack = new ArrayList<>();
            stack.add(dir);
            while (!stack.isEmpty()) {
                File cur = stack.remove(stack.size() - 1);
                File[] kids = cur.listFiles();
                if (kids == null) continue;
                for (File f : kids) {
                    String name = f.getName();
                    if (name.equals("_ai_backup") || name.equals(".play_lock") || name.equals("crash.log")) continue;
                    if (f.isDirectory()) {
                        stack.add(f);
                    } else {
                        String rel = f.getAbsolutePath().substring(base.length());
                        ZipEntry e = new ZipEntry(rel);
                        e.setTime(f.lastModified());
                        zos.putNextEntry(e);
                        try (FileInputStream in = new FileInputStream(f)) {
                            byte[] buf = new byte[65536];
                            int n;
                            while ((n = in.read(buf)) >= 0) zos.write(buf, 0, n);
                        }
                        zos.closeEntry();
                        count++;
                    }
                }
            }
        }
        return count;
    }

    private String saveToDownloads(File src, String name) throws Exception {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            ContentValues values = new ContentValues();
            values.put(MediaStore.Downloads.DISPLAY_NAME, name);
            values.put(MediaStore.Downloads.MIME_TYPE, "application/zip");
            values.put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/ObsidianGames");
            values.put(MediaStore.Downloads.IS_PENDING, 1);
            Uri item = getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
            if (item == null) throw new IllegalStateException("cannot create Downloads entry");
            try (OutputStream os = getContentResolver().openOutputStream(item);
                 InputStream in = new FileInputStream(src)) {
                byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) >= 0) os.write(buf, 0, n);
            }
            values.clear();
            values.put(MediaStore.Downloads.IS_PENDING, 0);
            getContentResolver().update(item, values, null, null);
            return "Downloads/ObsidianGames/" + name;
        }
        File dir = getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS);
        if (dir == null) dir = new File(getFilesDir(), "exports");
        if (!dir.exists()) dir.mkdirs();
        File dst = new File(dir, name);
        try (InputStream in = new FileInputStream(src);
             OutputStream out = new FileOutputStream(dst)) {
            byte[] buf = new byte[65536];
            int n;
            while ((n = in.read(buf)) >= 0) out.write(buf, 0, n);
        }
        return dst.getAbsolutePath();
    }

    private void importGameArchive(Uri uri) {
        new Thread(() -> {
            String baseName = "Imported";
            try {
                String display = null;
                try (Cursor c = getContentResolver().query(uri, null, null, null, null)) {
                    if (c != null && c.moveToFirst()) {
                        int idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                        if (idx >= 0) display = c.getString(idx);
                    }
                }
                if (display != null) {
                    baseName = display.replaceAll("\\.obsgame$", "").replaceAll("\\.zip$", "");
                }
                baseName = baseName.replaceAll("[^A-Za-z0-9_\\-]", "_");
                if (baseName.isEmpty()) baseName = "Imported";
                File target = new File(store.root, baseName);
                int suffix = 2;
                while (target.exists()) target = new File(store.root, baseName + "_" + (suffix++));
                if (!target.mkdirs()) throw new IllegalStateException("cannot create project folder");

                int files = 0;
                String strippedRoot = null;
                ArrayList<String> names = new ArrayList<>();
                try (ZipInputStream zis = new ZipInputStream(
                        new java.io.BufferedInputStream(getContentResolver().openInputStream(uri)))) {
                    ZipEntry e;
                    byte[] buf = new byte[65536];
                    while ((e = zis.getNextEntry()) != null) {
                        String name = e.getName().replace('\\', '/');
                        if (name.startsWith("/")) name = name.substring(1);
                        if (name.contains("..")) { zis.closeEntry(); continue; }
                        if (e.isDirectory()) { zis.closeEntry(); continue; }
                        names.add(name);
                        if (strippedRoot == null) {
                            int slash = name.indexOf('/');
                            strippedRoot = slash > 0 ? name.substring(0, slash) : "";
                        }
                    }
                }
                // Second pass: real extraction (ZipInputStream must be reopened).
                try (ZipInputStream zis = new ZipInputStream(
                        new java.io.BufferedInputStream(getContentResolver().openInputStream(uri)))) {
                    ZipEntry e;
                    byte[] buf = new byte[65536];
                    while ((e = zis.getNextEntry()) != null) {
                        String name = e.getName().replace('\\', '/');
                        if (name.startsWith("/")) name = name.substring(1);
                        if (name.contains("..") || e.isDirectory()) { zis.closeEntry(); continue; }
                        if (!strippedRoot.isEmpty() && name.startsWith(strippedRoot + "/")) {
                            name = name.substring(strippedRoot.length() + 1);
                        }
                        File dst = new File(target, name);
                        File parent = dst.getParentFile();
                        if (parent != null && !parent.exists() && !parent.mkdirs())
                            throw new IllegalStateException("cannot create " + parent.getName());
                        try (OutputStream os = new FileOutputStream(dst)) {
                            int n;
                            while ((n = zis.read(buf)) >= 0) os.write(buf, 0, n);
                        }
                        files++;
                        zis.closeEntry();
                    }
                }
                if (!new File(target, "main.obs").exists() && !new File(target, "main.lua").exists()) {
                    store.delete(target);
                    throw new IllegalStateException("archive has no main.obs");
                }
                nativeStudioGameResult(true, target.getName() + " (" + files + " files)");
            } catch (Exception e) {
                nativeStudioGameResult(false, "Import failed: " + e.getMessage());
            }
        }, "ObsidianImportGame").start();
    }

    @SuppressWarnings("unused")
    public void nativeCbCreateProject(String kind, String name) {
        try {
            if ("3d_scratch".equals(kind)) store.create3DScratchProject(name);
            else if ("3d".equals(kind) || "3d_example".equals(kind)) store.create3DProject(name);
            else store.createProject(name);
        } catch (Exception ignored) {
        }
    }

    @SuppressWarnings("unused")
    public void nativeCbRenameProject(String oldName, String newName) {
        try {
            File target = new File(store.root, oldName);
            if (target.isDirectory()) store.rename(target, newName);
        } catch (Exception ignored) {
        }
    }

    @SuppressWarnings("unused")
    public void nativeCbDeleteProject(String name) {
        try {
            File target = new File(store.root, name);
            if (target.isDirectory()) store.delete(target);
        } catch (Exception ignored) {
        }
    }

    @SuppressWarnings("unused")
    public String[] nativeCbListProjects() {
        List<File> list = store.projects();
        String[] out = new String[list.size()];
        for (int i = 0; i < list.size(); i++) {
            File f = list.get(i);
            out[i] = f.getName() + "|" + (store.is3DProject(f) ? "3d" : "2d");
        }
        return out;
    }

    @SuppressWarnings("unused")
    public void nativeCbSavePrefs(int fam, int sz, int theme, int tabs, boolean lineNums, String customFont) {
        getSharedPreferences(PREFS, MODE_PRIVATE).edit()
            .putInt(PREF_FONT_FAMILY, fam)
            .putInt(PREF_FONT_SIZE, sz)
            .putInt(PREF_THEME, theme)
            .putInt(PREF_TAB_SPACES, tabs)
            .putBoolean(PREF_LINE_NUMS, lineNums)
            .putString(PREF_CUSTOM_FONT, customFont == null ? "" : customFont)
            .apply();
    }

    private final class StudioSurfaceView extends SurfaceView implements SurfaceHolder.Callback {
        StudioSurfaceView(Context ctx) {
            super(ctx);
            setFocusable(true);
            setFocusableInTouchMode(true);
            getHolder().addCallback(this);
        }

        @Override
        public void surfaceCreated(SurfaceHolder holder) {
            int w = getWidth(), h = getHeight();
            if (w > 0 && h > 0) {
                surfaceReady = nativeVulkanCreate(holder.getSurface(), w, h);
            }
        }

        @Override
        public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
            if (width <= 0 || height <= 0) return;
            if (surfaceReady) {
                nativeVulkanResize(width, height);
            } else {
                surfaceReady = nativeVulkanCreate(holder.getSurface(), width, height);
            }
        }

        @Override
        public void surfaceDestroyed(SurfaceHolder holder) {
            surfaceReady = false;
            nativeVulkanDestroy();
        }

        @Override
        public boolean onTouchEvent(MotionEvent ev) {
            int n = ev.getPointerCount();
            int[] ids = new int[n];
            float[] xs = new float[n];
            float[] ys = new float[n];
            for (int i = 0; i < n; i++) {
                ids[i] = ev.getPointerId(i);
                xs[i] = ev.getX(i);
                ys[i] = ev.getY(i);
            }
            nativeStudioTouch(ev.getActionMasked(), ev.getActionIndex(), ids, xs, ys);
            return true;
        }

        @Override
        public boolean onCheckIsTextEditor() {
            return true;
        }

        @Override
        public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
            outAttrs.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
            outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_ACTION_DONE;
            return new BaseInputConnection(this, false) {
                @Override
                public boolean commitText(CharSequence text, int newCursorPosition) {
                    if (text != null && text.length() > 0) nativeStudioTextInput(text.toString());
                    return true;
                }

                @Override
                public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                    for (int i = 0; i < beforeLength; i++) nativeStudioKeyCode(KeyEvent.KEYCODE_DEL);
                    return true;
                }

                @Override
                public boolean sendKeyEvent(KeyEvent event) {
                    if (event.getAction() == KeyEvent.ACTION_DOWN) {
                        int code = event.getKeyCode();
                        if (code == KeyEvent.KEYCODE_DEL || code == KeyEvent.KEYCODE_ENTER || code == KeyEvent.KEYCODE_TAB ||
                            (code >= KeyEvent.KEYCODE_DPAD_UP && code <= KeyEvent.KEYCODE_DPAD_RIGHT)) {
                            nativeStudioKeyCode(code);
                            return true;
                        }
                        int ch = event.getUnicodeChar();
                        if (ch > 0) {
                            nativeStudioTextInput(new String(Character.toChars(ch)));
                            return true;
                        }
                    }
                    return super.sendKeyEvent(event);
                }
            };
        }

        @Override
        public boolean onKeyDown(int keyCode, KeyEvent event) {
            if (keyCode == KeyEvent.KEYCODE_DEL || keyCode == KeyEvent.KEYCODE_ENTER || keyCode == KeyEvent.KEYCODE_TAB ||
                (keyCode >= KeyEvent.KEYCODE_DPAD_UP && keyCode <= KeyEvent.KEYCODE_DPAD_RIGHT)) {
                nativeStudioKeyCode(keyCode);
                return true;
            }
            int ch = event.getUnicodeChar();
            if (ch > 0) {
                nativeStudioTextInput(new String(Character.toChars(ch)));
                return true;
            }
            return super.onKeyDown(keyCode, event);
        }

        @Override
        public boolean onKeyMultiple(int keyCode, int repeatCount, KeyEvent event) {
            if (keyCode == KeyEvent.KEYCODE_UNKNOWN && event.getCharacters() != null) {
                nativeStudioTextInput(event.getCharacters());
                return true;
            }
            return super.onKeyMultiple(keyCode, repeatCount, event);
        }
    }

    private native void nativeStudioInit(String projectsRoot, String initialProj, boolean is3D,
                                         float density, int fam, int sz, int theme, int tabs,
                                         boolean lineNums, String customFont);
    private static native void nativeStudioStep(float dt);
    private static native void nativeStudioTouch(int action, int pointerIndex, int[] ids, float[] xs, float[] ys);
    private static native void nativeStudioTextInput(String utf8);
    private static native void nativeStudioKeyCode(int keyCode);
    private static native void nativeStudioSetCustomFont(String path);
    private static native void nativeStudioApplyTexture(String nodeId, String relPath);
    private static native void nativeStudioSetAppIcon(String absPath);
    private static native void nativeStudioAiResult(boolean ok, String content);
    private static native void nativeStudioAiModels(String list);
    private static native void nativeStudioAiStream(String partial);
    private static native void nativeStudioGameResult(boolean ok, String message);
    private static native void nativeStudioApplyModel(String nodeId, String relPath);
    private static native void nativeStudioApkResult(boolean ok, String msg);
    private static native void nativeStudioDestroy();

    private static native boolean nativeVulkanCreate(Surface surface, int width, int height);
    private static native void nativeVulkanResize(int width, int height);
    private static native void nativeVulkanDraw();
    private static native void nativeVulkanDestroy();
}
