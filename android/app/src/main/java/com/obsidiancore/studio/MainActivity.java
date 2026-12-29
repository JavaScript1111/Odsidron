package com.obsidiancore.studio;

import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import android.widget.ViewFlipper;
import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.annotation.NonNull;
import androidx.appcompat.app.AlertDialog;
import androidx.appcompat.app.AppCompatActivity;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import com.google.android.material.button.MaterialButton;
import java.io.File;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

public class MainActivity extends AppCompatActivity {
    private static final String PREFS_NAME = "obsidian_ai_prefs";

    private SharedPreferences prefs;
    private final ExecutorService netExec = Executors.newCachedThreadPool();
    private final ExecutorService aiExec = Executors.newSingleThreadExecutor();
    private final AgentRuntime agent = new AgentRuntime();

    private ViewFlipper flipper;
    private Button[] navButtons = new Button[4];

    // Minimal header
    private TextView headerTitleText;

    // Chat tab
    private RecyclerView chatRecycler;
    private ChatAdapter chatAdapter;
    private EditText chatInput;
    private Button sendStopBtn;
    private EffortSliderView effortSlider;
    private volatile boolean aiBusy = false;
    private int statusPos = -1;
    private volatile boolean writingShown = false;
    private boolean autoScrollEnabled = true;
    private boolean userTouchingChat = false;

    // Repos tab
    private EditText tokenInput;
    private TextView accountText;
    private EditText repoFilterInput;
    private EditText manualRepoInput;
    private EditText manualBranchInput;
    private LinearLayout repoListBox;
    private TextView repoChangesText;
    private final List<String> fetchedRepos = new ArrayList<>();

    // Models tab
    private TextView activeModelInfoText;
    private TextView downloadStatusText;
    private ProgressBar downloadProgress;
    private Button cancelDownloadBtn;
    private LinearLayout localModelsBox;
    private EditText customUrlInput;
    private Button ctxBtn, threadsBtn, tempBtn, coolBtn;
    private final AtomicBoolean downloadCancel = new AtomicBoolean(false);
    private volatile boolean downloading = false;

    // Engine tab (native Obsidron / Vulkan runtime)
    private LinearLayout engineProjectsBox;
    private ProjectStore engineStore;

    // Actions & Bash tab
    private LinearLayout workflowsBox;
    private LinearLayout runsBox;
    private EditText bashInput;
    private TextView bashOutputText;

    // Active state
    private RepoWorkspace activeWorkspace;
    private String activeOwner = "";
    private String activeRepo = "";
    private String activeBranch = "main";
    private String selectedModelPathOrUri = "";
    private boolean selectedModelIsUri = false;
    private String selectedModelName = "";
    private int nCtx = 2048;
    private int nThreads = 4;
    private float temperature = 0.15f;
    private int coolDelayMs = 0;

    private final ActivityResultLauncher<String[]> modelPicker =
        registerForActivityResult(new ActivityResultContracts.OpenDocument(), this::onPickedModelUri);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = getSharedPreferences(PREFS_NAME, MODE_PRIVATE);

        activeOwner = prefs.getString("active_owner", "");
        activeRepo = prefs.getString("active_repo", "");
        activeBranch = prefs.getString("active_branch", "main");
        selectedModelPathOrUri = prefs.getString("selected_model_path", "");
        selectedModelIsUri = prefs.getBoolean("selected_model_is_uri", false);
        selectedModelName = prefs.getString("selected_model_name", "");
        int defaultThreads = Math.min(4, Math.max(2, Runtime.getRuntime().availableProcessors() / 2));
        nCtx = prefs.getInt("n_ctx", 2048);
        nThreads = prefs.getInt("n_threads", defaultThreads);
        temperature = prefs.getFloat("temperature", 0.15f);
        coolDelayMs = prefs.getInt("cool_delay_ms", 0);

        if (!activeOwner.isEmpty() && !activeRepo.isEmpty()) {
            activeWorkspace = new RepoWorkspace(repoDirFor(activeOwner, activeRepo));
        }

        buildUi();
        refreshHeader();
        refreshLocalModelsList();
        refreshRepoChangesUi();

        if (!prefs.getString("github_token", "").isEmpty()) {
            verifyTokenAndLoadRepos(true);
        }
        // Auto-load previously selected model silently so user can start chatting right away
        if (!selectedModelPathOrUri.isEmpty() && !LlamaEngine.nativeIsLoaded()) {
            loadSelectedModel(true);
        }
    }

    @Override
    protected void onDestroy() {
        agent.abort();
        downloadCancel.set(true);
        netExec.shutdownNow();
        aiExec.shutdownNow();
        super.onDestroy();
    }

    private float dp(float v) {
        return v * getResources().getDisplayMetrics().density;
    }

    private int dpInt(float v) {
        return Math.round(dp(v));
    }

    // Restored after the GitHub tab removal: switches the pager page and highlights the button.
    // Page order is Chat, Repos(local workspace), Models, Engine - the Actions page is gone.
    private void switchTab(int idx) {
        if (flipper == null) return;
        if (idx < 0 || idx >= flipper.getChildCount()) idx = 0;
        flipper.setDisplayedChild(idx);
        for (int i = 0; i < navButtons.length; i++) {
            Button b = navButtons[i];
            if (b == null) continue;
            b.setTextColor(i == idx ? Color.WHITE : Color.rgb(148, 163, 184));
            b.setTypeface(null, i == idx ? android.graphics.Typeface.BOLD
                                        : android.graphics.Typeface.NORMAL);
        }
    }

    private File repoDirFor(String owner, String repo) {
        String safe = (owner + "__" + repo).replaceAll("[^a-zA-Z0-9._-]", "_");
        return new File(new File(getFilesDir(), "repos"), safe);
    }

    // -------------------------------------------------------------------------
    // UI Construction (Clean Minimal Monochrome)
    // -------------------------------------------------------------------------
    private void buildUi() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(0xFF101010);
        root.setFitsSystemWindows(true);

        // Clean single-line header
        LinearLayout topBar = new LinearLayout(this);
        topBar.setOrientation(LinearLayout.HORIZONTAL);
        topBar.setGravity(Gravity.CENTER_VERTICAL);
        topBar.setBackgroundColor(0xFF161616);
        topBar.setPadding(dpInt(12), dpInt(8), dpInt(12), dpInt(8));

        headerTitleText = new TextView(this);
        headerTitleText.setTextColor(Color.WHITE);
        headerTitleText.setTypeface(Typeface.DEFAULT_BOLD);
        headerTitleText.setTextSize(14f);
        headerTitleText.setOnClickListener(v -> {
            if (activeOwner.isEmpty()) switchTab(1);
            else if (selectedModelName.isEmpty()) switchTab(2);
        });
        topBar.addView(headerTitleText, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        TextView clearBtn = new TextView(this);
        clearBtn.setText("New Chat");
        clearBtn.setTextSize(12f);
        clearBtn.setTextColor(0xFFB8B8B8);
        clearBtn.setPadding(dpInt(8), dpInt(4), dpInt(4), dpInt(4));
        clearBtn.setOnClickListener(v -> {
            agent.clearHistory();
            chatAdapter.clear();
            statusPos = -1;
            writingShown = false;
            autoScrollEnabled = true;
        });
        topBar.addView(clearBtn);

        root.addView(topBar, new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        root.addView(divider());

        flipper = new ViewFlipper(this);
        flipper.addView(buildChatTab());
        flipper.addView(buildReposTab());
        flipper.addView(buildModelsTab());
        flipper.addView(buildEngineTab());
        root.addView(flipper, new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        root.addView(divider());

        LinearLayout navBar = new LinearLayout(this);
        navBar.setOrientation(LinearLayout.HORIZONTAL);
        navBar.setBackgroundColor(0xFF161616);
        navBar.setPadding(dpInt(6), dpInt(6), dpInt(6), dpInt(6));
        String[] titles = {"Chat", "Repos", "Models", "Engine"};
        for (int i = 0; i < titles.length; i++) {
            final int idx = i;
            Button b = new MaterialButton(this);
            b.setText(titles[i]);
            b.setAllCaps(false);
            b.setTextSize(12.5f);
            b.setTextColor(Color.WHITE);
            b.setPadding(dpInt(4), dpInt(6), dpInt(4), dpInt(6));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, dpInt(40), 1f);
            lp.setMargins(dpInt(3), 0, dpInt(3), 0);
            b.setLayoutParams(lp);
            b.setOnClickListener(v -> switchTab(idx));
            navButtons[i] = b;
            navBar.addView(b);
        }
        root.addView(navBar, new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        setContentView(root);
        switchTab(0);
    }

    private View buildChatTab() {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);

        chatRecycler = new RecyclerView(this);
        chatRecycler.setLayoutManager(new LinearLayoutManager(this));
        chatRecycler.setItemAnimator(null);
        chatAdapter = new ChatAdapter();
        chatRecycler.setAdapter(chatAdapter);
        chatRecycler.addOnScrollListener(new RecyclerView.OnScrollListener() {
            @Override
            public void onScrollStateChanged(@NonNull RecyclerView rv, int newState) {
                if (newState == RecyclerView.SCROLL_STATE_DRAGGING) {
                    userTouchingChat = true;
                    autoScrollEnabled = false;
                } else if (newState == RecyclerView.SCROLL_STATE_IDLE) {
                    userTouchingChat = false;
                    autoScrollEnabled = isRecyclerAtBottom();
                }
            }

            @Override
            public void onScrolled(@NonNull RecyclerView rv, int dx, int dy) {
                if (dy < 0) {
                    autoScrollEnabled = false;
                } else if (!userTouchingChat && rv.getScrollState() == RecyclerView.SCROLL_STATE_IDLE && isRecyclerAtBottom()) {
                    autoScrollEnabled = true;
                }
            }
        });
        box.addView(chatRecycler, new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        box.addView(divider());

        LinearLayout composer = new LinearLayout(this);
        composer.setOrientation(LinearLayout.HORIZONTAL);
        composer.setGravity(Gravity.BOTTOM);
        composer.setBackgroundColor(0xFF181818);
        composer.setPadding(dpInt(10), dpInt(8), dpInt(10), dpInt(8));

        chatInput = styledEdit("Message...");
        chatInput.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE);
        chatInput.setMinLines(1);
        chatInput.setMaxLines(5);
        composer.addView(chatInput, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        composer.addView(spaceW(8));

        sendStopBtn = primaryBtn("Send", v -> onSendOrStopClicked());
        composer.addView(sendStopBtn);

        box.addView(composer, new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return box;
    }

    // GitHub support was removed: the assistant works on the local workspace only.
    private View buildReposTab() {
        ScrollView sv = new ScrollView(this);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dpInt(12), dpInt(12), dpInt(12), dpInt(16));

        effortSlider = new EffortSliderView(this,
                prefs.getInt("effort_stop", 1), prefs.getString("active_model_name", "local model"));
        effortSlider.setOnStopChanged(stop -> {
            prefs.edit().putInt("effort_stop", stop).apply();
            AgentRuntime.maxTokensOverride = EffortSliderView.tokensFor(stop);
        });
        box.addView(effortSlider, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        box.addView(sectionTitle("Local workspace"));
        box.addView(infoText("GitHub is not connected. The AI edits the files of the active "
            + "workspace on this device only."));
        box.addView(spaceH(10));
        manualRepoInput = styledEdit("workspace name");
        manualRepoInput.setText(activeRepo);
        box.addView(manualRepoInput);
        manualBranchInput = styledEdit("branch label (local)");
        manualBranchInput.setText(activeBranch);
        box.addView(manualBranchInput);
        box.addView(spaceH(8));
        box.addView(primaryBtn("Open workspace", v -> {
            String name = manualRepoInput.getText().toString().trim();
            if (name.isEmpty()) { toast("Enter a workspace name"); return; }
            selectAndSyncRepo("local", name, manualBranchInput.getText().toString().trim());
        }));
        repoChangesText = infoText("");
        box.addView(repoChangesText);
        sv.addView(box);
        return sv;
    }

    private void verifyTokenAndLoadRepos(boolean silent) {
        // GitHub removed: local workspace only.
    }

    private void renderRepoList() {
        // GitHub removed: local workspace only.
    }

    private void selectAndSyncRepo(String owner, String repo, String branch) {
        activeOwner = owner;
        activeRepo = repo;
        activeBranch = branch == null || branch.isEmpty() ? "local" : branch;
        if (activeWorkspace == null) activeWorkspace = new RepoWorkspace(repoDirFor(activeOwner, activeRepo));
        prefs.edit().putString("active_owner", activeOwner)
             .putString("active_repo", activeRepo)
             .putString("active_branch", activeBranch).apply();
        refreshHeader();
    }

    private void syncActiveRepo() {
        if (activeWorkspace == null && !activeRepo.isEmpty())
            activeWorkspace = new RepoWorkspace(repoDirFor(activeOwner, activeRepo));
    }

    private void refreshRepoChangesUi() {
        // GitHub removed: local workspace only.
    }

    private void openRepoFileBrowser() {
        // GitHub removed: local workspace only.
    }

    private void showFileViewerDialog(String relPath) {
        try {
            String content = activeWorkspace.readFile(relPath, 1, 250);
            TextView tv = new TextView(this);
            tv.setText(content);
            tv.setTypeface(Typeface.MONOSPACE);
            tv.setTextSize(11.5f);
            tv.setTextColor(Color.WHITE);
            tv.setPadding(dpInt(14), dpInt(10), dpInt(14), dpInt(10));
            tv.setTextIsSelectable(true);
            ScrollView sv = new ScrollView(this);
            sv.addView(tv);
            new AlertDialog.Builder(this)
                .setTitle(relPath)
                .setView(sv)
                .setPositiveButton("Ask AI", (d, w) -> {
                    switchTab(0);
                    chatInput.setText("Check " + relPath);
                })
                .setNegativeButton("Close", null)
                .show();
        } catch (Exception e) {
            toast("Read error: " + e.getMessage());
        }
    }

    // GitHub Actions support was removed together with the GitHub connection.
    private View buildActionsTab() {
        LinearLayout box = new LinearLayout(this);
        box.setPadding(dpInt(12), dpInt(12), dpInt(12), dpInt(16));
        box.addView(infoText("GitHub Actions is not available: this build is local-only."));
        return box;
    }

   private void runManualBash() {
        if (activeWorkspace == null || !activeWorkspace.repoRoot.isDirectory()) {
            toast("Select a repository first");
            return;
        }
        String cmd = bashInput.getText().toString().trim();
        if (cmd.isEmpty()) return;
        bashOutputText.setText("$ " + cmd + "\n...");
        netExec.execute(() -> {
            String out = activeWorkspace.runBash(cmd);
            runOnUiThread(() -> {
                bashOutputText.setText("$ " + cmd + "\n" + out);
                refreshRepoChangesUi();
            });
        });
    }

    // -------------------------------------------------------------------------
    // Models Management
    // -------------------------------------------------------------------------
    private void onPickedModelUri(Uri uri) {
        if (uri == null) return;
        try {
            getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (Exception ignored) {
        }
        String name = "model.gguf";
        long size = 0;
        try (Cursor c = getContentResolver().query(uri, null, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                int ni = c.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                int si = c.getColumnIndex(OpenableColumns.SIZE);
                if (ni >= 0) name = c.getString(ni);
                if (si >= 0) size = c.getLong(si);
            }
        } catch (Exception ignored) {
        }
        try (InputStream in = getContentResolver().openInputStream(uri)) {
            if (in == null || !LlamaEngine.isGMagicValid(in)) {
                toast("Not a valid GGUF file");
                return;
            }
        } catch (Exception e) {
            toast("Cannot read file: " + e.getMessage());
            return;
        }
        ModelCatalog.addPickedUriModel(prefs, name, uri.toString(), size);
        selectModel(name, uri.toString(), true);
        refreshLocalModelsList();
        loadSelectedModel(false);
    }

    private void startModelDownload(String url, String filename) {
        if (downloading) {
            toast("Download already in progress");
            return;
        }
        downloading = true;
        downloadCancel.set(false);
        downloadProgress.setVisibility(View.VISIBLE);
        downloadProgress.setProgress(0);
        downloadStatusText.setVisibility(View.VISIBLE);
        downloadStatusText.setText("Downloading...");
        cancelDownloadBtn.setVisibility(View.VISIBLE);

        netExec.execute(() -> {
            try {
                File out = ModelCatalog.downloadModel(this, url, filename, downloadCancel, (dl, tot, txt) ->
                    runOnUiThread(() -> {
                        downloadStatusText.setText(txt);
                        if (tot > 0) downloadProgress.setProgress((int) Math.min(100, (dl * 100L) / tot));
                    })
                );
                runOnUiThread(() -> {
                    downloading = false;
                    downloadProgress.setVisibility(View.GONE);
                    downloadStatusText.setVisibility(View.GONE);
                    cancelDownloadBtn.setVisibility(View.GONE);
                    selectModel(out.getName(), out.getAbsolutePath(), false);
                    refreshLocalModelsList();
                    loadSelectedModel(false);
                });
            } catch (Exception e) {
                runOnUiThread(() -> {
                    downloading = false;
                    downloadProgress.setVisibility(View.GONE);
                    cancelDownloadBtn.setVisibility(View.GONE);
                    downloadStatusText.setText("Download failed: " + e.getMessage());
                });
            }
        });
    }

    private void selectModel(String name, String pathOrUri, boolean isUri) {
        selectedModelName = name;
        selectedModelPathOrUri = pathOrUri;
        selectedModelIsUri = isUri;
        prefs.edit()
            .putString("selected_model_name", name)
            .putString("selected_model_path", pathOrUri)
            .putBoolean("selected_model_is_uri", isUri)
            .apply();
        refreshHeader();
    }

    private void loadSelectedModel(boolean silent) {
        if (selectedModelPathOrUri.isEmpty()) {
            if (!silent) toast("Select a GGUF model first");
            return;
        }
        if (activeModelInfoText != null) activeModelInfoText.setText("Loading " + selectedModelName + "...");
        aiExec.execute(() -> {
            String res;
            if (selectedModelIsUri) {
                res = LlamaEngine.loadFromUri(getContentResolver(), Uri.parse(selectedModelPathOrUri), nCtx, nThreads);
            } else {
                res = LlamaEngine.loadFromFile(selectedModelPathOrUri, nCtx, nThreads);
            }
            runOnUiThread(() -> {
                refreshHeader();
                if (activeModelInfoText != null) {
                    activeModelInfoText.setText(res.startsWith("OK:") ? selectedModelName : res);
                }
                if (!silent) toast(res.startsWith("OK:") ? "Loaded " + selectedModelName : res);
            });
        });
    }

    private void refreshLocalModelsList() {
        if (localModelsBox == null) return;
        localModelsBox.removeAllViews();
        List<ModelCatalog.LocalModel> list = ModelCatalog.listLocalModels(this, prefs);
        if (list.isEmpty()) {
            localModelsBox.addView(infoText("No local models yet."));
            return;
        }
        for (ModelCatalog.LocalModel m : list) {
            boolean selected = m.pathOrUri.equals(selectedModelPathOrUri);
            LinearLayout card = cardContainer();
            String sz = m.sizeBytes > 0 ? String.format(Locale.US, " (%.1f MB)", m.sizeBytes / (1024.0 * 1024.0)) : "";
            card.addView(infoText((selected ? "● " : "") + m.name + sz));

            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setPadding(0, dpInt(4), 0, 0);
            row.addView(smallBtn("Use", v -> {
                selectModel(m.name, m.pathOrUri, m.isUri);
                refreshLocalModelsList();
                loadSelectedModel(false);
            }));
            row.addView(spaceW(6));
            row.addView(smallBtn("Remove", v -> {
                if (selected && LlamaEngine.nativeIsLoaded()) LlamaEngine.unload();
                ModelCatalog.removeLocalModel(prefs, m);
                if (selected) selectModel("", "", false);
                refreshLocalModelsList();
            }));
            card.addView(row);
            localModelsBox.addView(card);
        }
    }

    private void refreshHeader() {
        if (!activeOwner.isEmpty() && !activeRepo.isEmpty()) {
            headerTitleText.setText(activeOwner + "/" + activeRepo);
        } else if (!selectedModelName.isEmpty()) {
            headerTitleText.setText(selectedModelName);
        } else {
            headerTitleText.setText("Obsidian AI");
        }
    }

    // -------------------------------------------------------------------------
    // View Helpers
    // -------------------------------------------------------------------------
    private TextView sectionTitle(String text) {
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setTextColor(Color.WHITE);
        tv.setTypeface(Typeface.DEFAULT_BOLD);
        tv.setTextSize(14f);
        tv.setPadding(0, dpInt(4), 0, dpInt(6));
        return tv;
    }

    private TextView infoText(String text) {
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setTextColor(0xFFDCDCDC);
        tv.setTextSize(12.5f);
        tv.setPadding(0, dpInt(2), 0, dpInt(4));
        return tv;
    }

    private EditText styledEdit(String hint) {
        EditText et = new EditText(this);
        et.setHint(hint);
        et.setHintTextColor(0xFF9E9E9E);
        et.setTextColor(Color.WHITE);
        et.setTextSize(13.5f);
        et.setPadding(dpInt(10), dpInt(8), dpInt(10), dpInt(8));
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(0xFF1E1E1E);
        gd.setCornerRadius(dp(6));
        gd.setStroke(dpInt(1), 0xFF424242);
        et.setBackground(gd);
        return et;
    }

    private Button primaryBtn(String label, View.OnClickListener l) {
        MaterialButton b = new MaterialButton(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(12.5f);
        b.setTextColor(Color.WHITE);
        b.setBackgroundColor(0xFF4A4A4A);
        b.setOnClickListener(l);
        return b;
    }

    private Button smallBtn(String label, View.OnClickListener l) {
        MaterialButton b = new MaterialButton(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(12f);
        b.setTextColor(Color.WHITE);
        b.setBackgroundColor(0xFF2E2E2E);
        b.setMinHeight(dpInt(34));
        b.setPadding(dpInt(10), dpInt(4), dpInt(10), dpInt(4));
        b.setOnClickListener(l);
        return b;
    }

    private LinearLayout cardContainer() {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dpInt(10), dpInt(8), dpInt(10), dpInt(8));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.setMargins(0, dpInt(4), 0, dpInt(4));
        card.setLayoutParams(lp);
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(0xFF1A1A1A);
        gd.setCornerRadius(dp(8));
        gd.setStroke(dpInt(1), 0xFF383838);
        card.setBackground(gd);
        return card;
    }

    private View divider() {
        View v = new View(this);
        v.setBackgroundColor(0xFF303030);
        v.setLayoutParams(new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Math.max(1, dpInt(1))));
        return v;
    }

    private View spaceW(float dpVal) {
        View v = new View(this);
        v.setLayoutParams(new LinearLayout.LayoutParams(dpInt(dpVal), 1));
        return v;
    }

    private View spaceH(float dpVal) {
        View v = new View(this);
        v.setLayoutParams(new LinearLayout.LayoutParams(1, dpInt(dpVal)));
        return v;
    }

    private void toast(String msg) {
        Toast.makeText(this, msg, Toast.LENGTH_LONG).show();
    }

    private static final class SimpleTextWatcher implements android.text.TextWatcher {
        interface OnChange { void onChanged(String s); }
        private final OnChange cb;
        SimpleTextWatcher(OnChange cb) { this.cb = cb; }
        @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
        @Override public void onTextChanged(CharSequence s, int start, int before, int count) {}
        @Override public void afterTextChanged(android.text.Editable s) { cb.onChanged(s.toString()); }
    }
}
