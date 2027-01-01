package com.obsidiancore.studio;

import android.content.ContentValues;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.media.MediaScannerConnection;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.MediaStore;
import android.provider.OpenableColumns;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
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
import com.obsidiancore.sd.SdEngine;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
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
    private Button[] navButtons = new Button[5];

    // Minimal header
    private TextView headerTitleText;

    // Images tab
    private Button imageBackendFreeBtn, imageBackendOrBtn, imageBackendLocalBtn, imageGenerateBtn;
    private EditText imagePromptInput, imageKeyInput, imageSizeInput;
    private TextView imageSizeText, imageStatusText, imageModelText;
    private TextView imageLocalModelText, imageLocalStatusText;
    private ImageView imagePreview;
    private LinearLayout imageModelsBox, imageKeyBox, imageCloudBox, imageLocalBox;
    private LinearLayout imageLocalModelsBox, imageLocalDownloadBox;
    private ProgressBar imageLocalProgress;
    private Button imageLocalStepsBtn, imageLocalCfgBtn, imageLocalCancelBtn;
    private String imageBackend = "free";
    private boolean imageExactPixels;
    private int imageW = 1024, imageH = 1024;
    private int imageLocalSteps = 20;
    private float imageLocalCfg = 7.0f;
    private String imageModelFree = "", imageModelOr = "";
    private String imageLocalModelPath = "", loadedImageModelPath = "";
    private boolean imageLocalDownloading;
    private final AtomicBoolean imageLocalCancel = new AtomicBoolean(false);
    private final ExecutorService sdExec = Executors.newSingleThreadExecutor();
    private byte[] lastImageBytes;

    // Chat tab
    private RecyclerView chatRecycler;
    private ChatAdapter chatAdapter;
    private EditText chatInput;
    private Button sendStopBtn;
    private EffortSliderView effortSlider;
    private volatile boolean aiBusy = false;
    private int statusPos = -1;
    private int streamPos = -1;
    private volatile boolean streamActive;
    private final StringBuilder streamBuf = new StringBuilder();
    private long lastStreamPostNs;
    private volatile boolean writingShown = false;
    private boolean autoScrollEnabled = true;
    private boolean userTouchingChat = false;

    // Repos tab
    private EditText manualRepoInput;
    private EditText manualBranchInput;
    private LinearLayout repoListBox;
    private TextView repoChangesText;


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
    private float temperature = 0.70f;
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
        AgentRuntime.contextTokens = nCtx;
        nThreads = prefs.getInt("n_threads", defaultThreads);
        temperature = prefs.getFloat("temperature", 0.70f);
        if (temperature < 0.25f) {
            // Older builds shipped 0.15/0.0, which made the model replay the same answer.
            temperature = 0.70f;
            prefs.edit().putFloat("temperature", temperature).apply();
        }
        coolDelayMs = prefs.getInt("cool_delay_ms", 0);

        if (!activeOwner.isEmpty() && !activeRepo.isEmpty()) {
            activeWorkspace = new RepoWorkspace(repoDirFor(activeOwner, activeRepo));
        }

        buildUi();
        refreshHeader();
        refreshLocalModelsList();
        refreshRepoChangesUi();

        if (false) {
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
        sdExec.shutdownNow();
        SdEngine.unload();
        super.onDestroy();
    }

    private float dp(float v) {
        return v * getResources().getDisplayMetrics().density;
    }

    private int dpInt(float v) {
        return Math.round(dp(v));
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
            if (activeOwner.isEmpty()) switchTab(2);
            else if (selectedModelName.isEmpty()) switchTab(3);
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
            streamPos = -1;
            streamActive = false;
            writingShown = false;
            autoScrollEnabled = true;
        });
        topBar.addView(clearBtn);

        root.addView(topBar, new LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        root.addView(divider());

        flipper = new ViewFlipper(this);
        flipper.addView(buildChatTab());
        flipper.addView(buildImagesTab());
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
        String[] titles = {"Chat", "Images", "Workspace", "Models", "Engine"};
        for (int i = 0; i < titles.length; i++) {
            final int idx = i;
            // five tabs must fit one row on a phone
            Button b = flatButton(titles[i], 0xFF242424,
                    titles.length > 4 ? 11.5f : 12.5f, v -> switchTab(idx));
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

    // GitHub is gone: this page is the local workspace the assistant edits.
    private View buildReposTab() {
        ScrollView sv = new ScrollView(this);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dpInt(12), dpInt(12), dpInt(12), dpInt(16));

        effortSlider = new EffortSliderView(this,
                prefs.getInt("effort_stop", 1), prefs.getString("active_model_name", "local model"));
        effortSlider.setOnStopChanged(stop -> {
            prefs.edit().putInt("effort_stop", stop).apply();
            AgentRuntime.effortStop = stop;
            AgentRuntime.maxTokensOverride = EffortSliderView.tokensFor(stop);
            updateEffortCardNote();
        });
        updateEffortCardNote();
        box.addView(effortSlider, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        box.addView(sectionTitle("Local workspace"));
        box.addView(infoText("GitHub is not connected. The AI edits files on this device only."));
        box.addView(spaceH(10));
        box.addView(sectionTitle("Workspace"));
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
            openLocalWorkspace(name, manualBranchInput.getText().toString().trim());
        }));
        repoChangesText = infoText("");
        box.addView(repoChangesText);
        sv.addView(box);
        return sv;
    }

    private void openLocalWorkspace(String name, String branch) {
        activeOwner = "local";
        activeRepo = name;
        activeBranch = branch == null || branch.isEmpty() ? "local" : branch;
        activeWorkspace = new RepoWorkspace(repoDirFor(activeOwner, activeRepo));
        prefs.edit().putString("active_owner", activeOwner)
             .putString("active_repo", activeRepo)
             .putString("active_branch", activeBranch).apply();
        refreshHeader();
        refreshRepoChangesUi();
    }

    private void syncActiveRepo() {
        if (activeWorkspace == null && !activeRepo.isEmpty())
            activeWorkspace = new RepoWorkspace(repoDirFor(activeOwner, activeRepo));
    }

    private void refreshRepoChangesUi() {
        if (repoChangesText == null || activeWorkspace == null) return;
        try {
            RepoWorkspace.Meta m = activeWorkspace.loadMeta();
            repoChangesText.setText(m == null ? "" : ("baseline: " + m.owner + "/" + m.repo +
                    " @" + m.branch + " " + m.headSha));
        } catch (Exception e) {
            repoChangesText.setText("");
        }
    }

    private View buildModelsTab() {
        ScrollView sv = new ScrollView(this);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dpInt(12), dpInt(12), dpInt(12), dpInt(16));

        box.addView(sectionTitle("Model"));
        activeModelInfoText = infoText("No model selected");
        box.addView(activeModelInfoText);

        LinearLayout paramRow = new LinearLayout(this);
        paramRow.setOrientation(LinearLayout.HORIZONTAL);
        paramRow.setPadding(0, dpInt(6), 0, dpInt(6));
        ctxBtn = smallBtn("Ctx: " + nCtx, v -> {
            nCtx = (nCtx == 1024) ? 2048 : (nCtx == 2048 ? 4096 : 1024);
            prefs.edit().putInt("n_ctx", nCtx).apply();
            AgentRuntime.contextTokens = nCtx;
            ctxBtn.setText("Ctx: " + nCtx);
        });
        threadsBtn = smallBtn("Threads: " + nThreads, v -> {
            nThreads = (nThreads == 2) ? 3 : (nThreads == 3 ? 4 : (nThreads == 4 ? 6 : 2));
            prefs.edit().putInt("n_threads", nThreads).apply();
            threadsBtn.setText("Threads: " + nThreads);
        });
        tempBtn = smallBtn(String.format(Locale.US, "T:%.2f", temperature), v -> {
            // 0.40 -> 0.70 -> 0.90 -> 0.40: every stop is genuinely non-greedy.
            temperature = (temperature < 0.55f) ? 0.70f : (temperature < 0.85f ? 0.90f : 0.40f);
            prefs.edit().putFloat("temperature", temperature).apply();
            tempBtn.setText(String.format(Locale.US, "T:%.2f", temperature));
            updateEffortCardNote();
        });
        coolBtn = smallBtn(coolDelayMs > 0 ? "Cool" : "Turbo", v -> {
            coolDelayMs = (coolDelayMs > 0) ? 0 : 2;
            prefs.edit().putInt("cool_delay_ms", coolDelayMs).apply();
            coolBtn.setText(coolDelayMs > 0 ? "Cool" : "Turbo");
        });
        paramRow.addView(ctxBtn);
        paramRow.addView(spaceW(4));
        paramRow.addView(threadsBtn);
        paramRow.addView(spaceW(4));
        paramRow.addView(tempBtn);
        paramRow.addView(spaceW(4));
        paramRow.addView(coolBtn);
        box.addView(paramRow);

        LinearLayout loadRow = new LinearLayout(this);
        loadRow.setOrientation(LinearLayout.HORIZONTAL);
        loadRow.setPadding(0, dpInt(4), 0, dpInt(8));
        loadRow.addView(primaryBtn("Load", v -> loadSelectedModel(false)));
        loadRow.addView(spaceW(6));
        loadRow.addView(smallBtn("Unload", v -> {
            LlamaEngine.unload();
            refreshHeader();
            activeModelInfoText.setText(selectedModelName.isEmpty() ? "No model selected" : selectedModelName);
        }));
        loadRow.addView(spaceW(6));
        loadRow.addView(smallBtn("Pick .gguf", v -> modelPicker.launch(new String[]{"*/*"})));
        box.addView(loadRow);

        box.addView(sectionTitle("Local Models"));
        localModelsBox = new LinearLayout(this);
        localModelsBox.setOrientation(LinearLayout.VERTICAL);
        box.addView(localModelsBox);

        box.addView(spaceH(12));
        box.addView(sectionTitle("Download Model"));

        downloadProgress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        downloadProgress.setMax(100);
        downloadProgress.setVisibility(View.GONE);
        box.addView(downloadProgress);

        LinearLayout dlStatusRow = new LinearLayout(this);
        dlStatusRow.setOrientation(LinearLayout.HORIZONTAL);
        dlStatusRow.setGravity(Gravity.CENTER_VERTICAL);
        downloadStatusText = infoText("");
        downloadStatusText.setVisibility(View.GONE);
        cancelDownloadBtn = smallBtn("Cancel", v -> downloadCancel.set(true));
        cancelDownloadBtn.setVisibility(View.GONE);
        dlStatusRow.addView(downloadStatusText, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        dlStatusRow.addView(cancelDownloadBtn);
        box.addView(dlStatusRow);

        customUrlInput = styledEdit("https://huggingface.co/.../model.gguf");
        box.addView(customUrlInput);
        LinearLayout customRow = new LinearLayout(this);
        customRow.setOrientation(LinearLayout.HORIZONTAL);
        customRow.setPadding(0, dpInt(6), 0, dpInt(10));
        customRow.addView(primaryBtn("Download URL", v -> {
            String u = customUrlInput.getText().toString().trim();
            if (u.isEmpty()) { toast("Enter GGUF URL"); return; }
            startModelDownload(u, "");
        }));
        box.addView(customRow);

        for (ModelCatalog.CatalogEntry ce : ModelCatalog.CATALOG) {
            LinearLayout card = cardContainer();
            TextView t = new TextView(this);
            t.setText(ce.title);
            t.setTextColor(Color.WHITE);
            t.setTypeface(Typeface.DEFAULT_BOLD);
            t.setTextSize(14f);
            TextView sub = new TextView(this);
            sub.setText(ce.subtitle);
            sub.setTextColor(0xFFC8C8C8);
            sub.setTextSize(12f);
            sub.setPadding(0, dpInt(2), 0, dpInt(6));
            card.addView(t);
            card.addView(sub);
            card.addView(smallBtn("Download", v -> startModelDownload(ce.url, ce.filename)));
            box.addView(card);
        }

        sv.addView(box);
        return sv;
    }

    private void switchTab(int idx) {
        flipper.setDisplayedChild(idx);
        for (int i = 0; i < navButtons.length; i++) {
            setFlatFill(navButtons[i], i == idx ? 0xFF4A4A4A : 0xFF242424);
        }
        if (idx == 1) {
            if ("local".equals(imageBackend)) {
                refreshLocalImageModels();
            } else if (imageModelsBox != null && imageModelsBox.getChildCount() == 0) {
                refreshImageModels();
            }
        }
        if (idx == 2) refreshRepoChangesUi();
        if (idx == 3) refreshLocalModelsList();
        if (idx == 4) refreshEngineProjects();
    }

    // -------------------------------------------------------------------------
    // Images tab: text -> picture, either in the cloud or fully on the device
    // -------------------------------------------------------------------------
    private static final String[] IMAGE_CACHE_FREE = {"image_models_free", "image_model_free"};
    private static final String[] IMAGE_CACHE_OR = {"image_models_or", "image_model_or"};

    private View buildImagesTab() {
        imageBackend = prefs.getString("image_backend", "free");
        imageExactPixels = prefs.getBoolean("image_exact_pixels", false);
        imageW = ImageGen.clampDimension(prefs.getInt("image_w", 1024));
        imageH = ImageGen.clampDimension(prefs.getInt("image_h", 1024));
        imageModelFree = prefs.getString("image_model_free", "");
        imageModelOr = prefs.getString("image_model_or", "");
        imageLocalModelPath = prefs.getString("image_local_model", "");
        imageLocalSteps = prefs.getInt("image_local_steps", 20);
        imageLocalCfg = prefs.getFloat("image_local_cfg", 7.0f);

        ScrollView sv = new ScrollView(this);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dpInt(12), dpInt(12), dpInt(12), dpInt(16));

        box.addView(sectionTitle("Image generation"));
        box.addView(infoText("Local runs on this device (no key, slow but private). "
                + "Free needs no key. OpenRouter uses your own key."));

        LinearLayout backendRow = new LinearLayout(this);
        backendRow.setOrientation(LinearLayout.HORIZONTAL);
        imageBackendLocalBtn = smallBtn("Local", v -> setImageBackend("local"));
        imageBackendFreeBtn = smallBtn("Free (no key)", v -> setImageBackend("free"));
        imageBackendOrBtn = smallBtn("OpenRouter", v -> setImageBackend("openrouter"));
        backendRow.addView(imageBackendLocalBtn);
        backendRow.addView(spaceW(6));
        backendRow.addView(imageBackendFreeBtn);
        backendRow.addView(spaceW(6));
        backendRow.addView(imageBackendOrBtn);
        box.addView(backendRow);

        // ---- OpenRouter key -------------------------------------------------
        imageKeyBox = new LinearLayout(this);
        imageKeyBox.setOrientation(LinearLayout.VERTICAL);
        imageKeyInput = styledEdit("OpenRouter key (sk-or-...)");
        imageKeyInput.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        imageKeyInput.setText(prefs.getString("openrouter_key", ""));
        imageKeyBox.addView(imageKeyInput);
        LinearLayout keyRow = new LinearLayout(this);
        keyRow.setOrientation(LinearLayout.HORIZONTAL);
        keyRow.addView(smallBtn("Save key", v -> {
            prefs.edit().putString("openrouter_key", imageKeyInput.getText().toString().trim()).apply();
            toast("Key saved on this device");
            refreshImageModels();
        }));
        keyRow.addView(spaceW(6));
        keyRow.addView(smallBtn("Load models", v -> refreshImageModels()));
        imageKeyBox.addView(keyRow);
        box.addView(imageKeyBox);

        // ---- cloud model picker (free / openrouter) --------------------------
        imageCloudBox = new LinearLayout(this);
        imageCloudBox.setOrientation(LinearLayout.VERTICAL);
        imageCloudBox.addView(sectionTitle("Model for images"));
        imageModelText = infoText("");
        imageCloudBox.addView(imageModelText);
        HorizontalScrollView modelScroll = new HorizontalScrollView(this);
        modelScroll.setHorizontalScrollBarEnabled(false);
        imageModelsBox = new LinearLayout(this);
        imageModelsBox.setOrientation(LinearLayout.HORIZONTAL);
        imageModelsBox.setPadding(0, dpInt(4), 0, dpInt(4));
        modelScroll.addView(imageModelsBox);
        imageCloudBox.addView(modelScroll);
        LinearLayout modelRow = new LinearLayout(this);
        modelRow.setOrientation(LinearLayout.HORIZONTAL);
        modelRow.addView(smallBtn("Refresh", v -> refreshImageModels()));
        modelRow.addView(spaceW(6));
        modelRow.addView(smallBtn("Other id...", v -> showImageModelDialog()));
        modelRow.addView(spaceW(6));
        modelRow.addView(smallBtn("Exact px", v -> toggleExactPixels()));
        imageCloudBox.addView(modelRow);
        box.addView(imageCloudBox);

        // ---- local models ----------------------------------------------------
        imageLocalBox = new LinearLayout(this);
        imageLocalBox.setOrientation(LinearLayout.VERTICAL);
        imageLocalBox.addView(sectionTitle("Local image models"));
        imageLocalModelText = infoText("");
        imageLocalBox.addView(imageLocalModelText);

        imageLocalModelsBox = new LinearLayout(this);
        imageLocalModelsBox.setOrientation(LinearLayout.VERTICAL);
        imageLocalBox.addView(imageLocalModelsBox);

        imageLocalDownloadBox = new LinearLayout(this);
        imageLocalDownloadBox.setOrientation(LinearLayout.VERTICAL);
        imageLocalBox.addView(imageLocalDownloadBox);

        imageLocalProgress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        imageLocalProgress.setMax(100);
        imageLocalProgress.setVisibility(View.GONE);
        imageLocalBox.addView(imageLocalProgress);

        LinearLayout localStatusRow = new LinearLayout(this);
        localStatusRow.setOrientation(LinearLayout.HORIZONTAL);
        localStatusRow.setGravity(Gravity.CENTER_VERTICAL);
        imageLocalStatusText = infoText("");
        imageLocalStatusText.setVisibility(View.GONE);
        Button localCancelBtn = smallBtn("Cancel", v -> imageLocalCancel.set(true));
        localCancelBtn.setVisibility(View.GONE);
        imageLocalCancelBtn = localCancelBtn;
        localStatusRow.addView(imageLocalStatusText,
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        localStatusRow.addView(localCancelBtn);
        imageLocalBox.addView(localStatusRow);

        LinearLayout localParamRow = new LinearLayout(this);
        localParamRow.setOrientation(LinearLayout.HORIZONTAL);
        localParamRow.setPadding(0, dpInt(6), 0, dpInt(2));
        imageLocalStepsBtn = smallBtn("Steps: " + imageLocalSteps, v -> cycleLocalSteps());
        imageLocalCfgBtn = smallBtn(String.format(Locale.US, "CFG: %.1f", imageLocalCfg),
                v -> cycleLocalCfg());
        localParamRow.addView(imageLocalStepsBtn);
        localParamRow.addView(spaceW(6));
        localParamRow.addView(imageLocalCfgBtn);
        localParamRow.addView(spaceW(6));
        localParamRow.addView(smallBtn("Unload", v -> unloadLocalImageModel()));
        imageLocalBox.addView(localParamRow);
        box.addView(imageLocalBox);

        // ---- resolution ------------------------------------------------------
        box.addView(sectionTitle("Resolution"));
        imageSizeText = infoText("");
        box.addView(imageSizeText);
        HorizontalScrollView sizeScroll = new HorizontalScrollView(this);
        sizeScroll.setHorizontalScrollBarEnabled(false);
        LinearLayout sizeRow = new LinearLayout(this);
        sizeRow.setOrientation(LinearLayout.HORIZONTAL);
        sizeRow.setPadding(0, dpInt(4), 0, dpInt(4));
        for (int[] preset : ImageGen.PRESETS) {
            final int pw = preset[0];
            final int ph = preset[1];
            sizeRow.addView(smallBtn(pw + "x" + ph, v -> applyImageSize(pw, ph)));
            sizeRow.addView(spaceW(6));
        }
        sizeScroll.addView(sizeRow);
        box.addView(sizeScroll);

        imageSizeInput = styledEdit("custom size, e.g. 1024x1536");
        imageSizeInput.setText(ImageGen.sizeString(imageW, imageH));
        box.addView(imageSizeInput);
        LinearLayout sizeApplyRow = new LinearLayout(this);
        sizeApplyRow.setOrientation(LinearLayout.HORIZONTAL);
        sizeApplyRow.addView(smallBtn("Apply size", v -> {
            int[] parsed = ImageGen.parseSize(imageSizeInput.getText().toString());
            if (parsed == null) {
                toast("Use WxH, e.g. 1024x1536");
                return;
            }
            applyImageSize(parsed[0], parsed[1]);
        }));
        sizeApplyRow.addView(spaceW(6));
        sizeApplyRow.addView(smallBtn("Square 1024", v -> applyImageSize(1024, 1024)));
        sizeApplyRow.addView(spaceW(6));
        sizeApplyRow.addView(smallBtn("Square 512", v -> applyImageSize(512, 512)));
        box.addView(sizeApplyRow);

        // ---- prompt ----------------------------------------------------------
        box.addView(sectionTitle("Prompt"));
        imagePromptInput = styledEdit("a red panda astronaut, studio lighting");
        imagePromptInput.setGravity(Gravity.TOP);
        imagePromptInput.setMinLines(3);
        imagePromptInput.setInputType(InputType.TYPE_CLASS_TEXT
                | InputType.TYPE_TEXT_FLAG_MULTI_LINE
                | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        box.addView(imagePromptInput);

        LinearLayout goRow = new LinearLayout(this);
        goRow.setOrientation(LinearLayout.HORIZONTAL);
        goRow.setGravity(Gravity.CENTER_VERTICAL);
        imageGenerateBtn = primaryBtn("Generate image", v -> generateImage());
        goRow.addView(imageGenerateBtn);
        imageStatusText = infoText("");
        LinearLayout.LayoutParams statusLp = new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        statusLp.setMargins(dpInt(8), 0, 0, 0);
        goRow.addView(imageStatusText, statusLp);
        box.addView(goRow);

        imagePreview = new ImageView(this);
        imagePreview.setAdjustViewBounds(true);
        imagePreview.setScaleType(ImageView.ScaleType.FIT_CENTER);
        imagePreview.setMinimumHeight(dpInt(200));
        imagePreview.setBackgroundColor(0xFF141414);
        LinearLayout.LayoutParams previewLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        previewLp.setMargins(0, dpInt(8), 0, dpInt(8));
        box.addView(imagePreview, previewLp);

        LinearLayout saveRow = new LinearLayout(this);
        saveRow.setOrientation(LinearLayout.HORIZONTAL);
        saveRow.addView(smallBtn("Save to gallery", v -> saveLastImage(true)));
        saveRow.addView(spaceW(6));
        saveRow.addView(smallBtn("Share", v -> shareLastImage()));
        box.addView(saveRow);

        sv.addView(box);

        applyImageBackendUi();
        renderImageModelChips(cachedImageModels());
        refreshLocalImageModels();
        updateImageSizeLabel();
        setImageBusy(false, "");
        return sv;
    }

    private void setImageBackend(String backend) {
        imageBackend = backend;
        prefs.edit().putString("image_backend", backend).apply();
        applyImageBackendUi();
        if ("local".equals(backend)) {
            refreshLocalImageModels();
        } else {
            renderImageModelChips(cachedImageModels());
            refreshImageModels();
        }
    }

    private boolean isCloudBackend() {
        return !"local".equals(imageBackend);
    }

    private void applyImageBackendUi() {
        boolean local = "local".equals(imageBackend);
        boolean openRouter = "openrouter".equals(imageBackend);
        setFlatFill(imageBackendLocalBtn, local ? 0xFF3B82F6 : 0xFF242424);
        setFlatFill(imageBackendFreeBtn, "free".equals(imageBackend) ? 0xFF3B82F6 : 0xFF242424);
        setFlatFill(imageBackendOrBtn, openRouter ? 0xFF3B82F6 : 0xFF242424);
        if (imageKeyBox != null) imageKeyBox.setVisibility(openRouter ? View.VISIBLE : View.GONE);
        if (imageCloudBox != null) imageCloudBox.setVisibility(local ? View.GONE : View.VISIBLE);
        if (imageLocalBox != null) imageLocalBox.setVisibility(local ? View.VISIBLE : View.GONE);
        updateImageModelLabel();
        updateImageSizeLabel();
    }

    // ---- cloud model picker ------------------------------------------------

    private String currentImageModel() {
        return "openrouter".equals(imageBackend) ? imageModelOr : imageModelFree;
    }

    private String imageCacheKey(int which) {
        return "openrouter".equals(imageBackend) ? IMAGE_CACHE_OR[which] : IMAGE_CACHE_FREE[which];
    }

    private List<ImageGen.ModelOption> cachedImageModels() {
        List<ImageGen.ModelOption> list = ImageGen.modelsFromJson(prefs.getString(imageCacheKey(0), ""));
        if (list.isEmpty() && !"openrouter".equals(imageBackend)) {
            list = ImageGen.fallbackPollinationsModels();
        }
        return list;
    }

    private void renderImageModelChips(List<ImageGen.ModelOption> models) {
        if (imageModelsBox == null) return;
        imageModelsBox.removeAllViews();
        String selected = currentImageModel();
        if (models.isEmpty()) {
            imageModelsBox.addView(infoText("No models cached yet - press Refresh or use \"Other id...\""));
            updateImageModelLabel();
            return;
        }
        int shown = 0;
        for (ImageGen.ModelOption model : models) {
            if (shown >= 40) break;
            shown++;
            Button chip = smallBtn(model.label(), v -> selectImageModel(model.id));
            chip.setTextSize(11.5f);
            setFlatFill(chip, model.id.equals(selected) ? 0xFF3B82F6 : 0xFF242424);
            imageModelsBox.addView(chip);
            imageModelsBox.addView(spaceW(6));
        }
        updateImageModelLabel();
    }

    private void selectImageModel(String id) {
        if (id == null) return;
        String trimmed = id.trim();
        if ("openrouter".equals(imageBackend)) {
            imageModelOr = trimmed;
            prefs.edit().putString(IMAGE_CACHE_OR[1], trimmed).apply();
        } else {
            imageModelFree = trimmed;
            prefs.edit().putString(IMAGE_CACHE_FREE[1], trimmed).apply();
        }
        renderImageModelChips(cachedImageModels());
    }

    private void updateImageModelLabel() {
        if (imageModelText == null) return;
        if (!isCloudBackend()) {
            imageModelText.setText("");
            return;
        }
        String model = currentImageModel();
        imageModelText.setText(model.isEmpty()
                ? "No image model selected"
                : ("openrouter".equals(imageBackend) ? "OpenRouter · " : "Free · ") + model
                    + (imageExactPixels ? " · exact pixels" : ""));
    }

    private void toggleExactPixels() {
        imageExactPixels = !imageExactPixels;
        prefs.edit().putBoolean("image_exact_pixels", imageExactPixels).apply();
        updateImageSizeLabel();
        updateImageModelLabel();
        toast(imageExactPixels
                ? "Asking for exact pixels (falls back to a tier if the provider refuses)"
                : "Asking by aspect ratio + resolution tier");
    }

    private void showImageModelDialog() {
        final EditText input = styledEdit("model id, e.g. google/gemini-2.5-flash-image");
        input.setText(currentImageModel());
        new AlertDialog.Builder(this)
            .setTitle("Image model id")
            .setView(input)
            .setPositiveButton("Use", (dialog, which) -> selectImageModel(input.getText().toString()))
            .setNegativeButton("Cancel", null)
            .show();
    }

    private void refreshImageModels() {
        final boolean openRouter = "openrouter".equals(imageBackend);
        if (!isCloudBackend()) return;
        final String apiKey = prefs.getString("openrouter_key", "").trim();
        if (openRouter && apiKey.isEmpty()) {
            if (imageModelText != null) imageModelText.setText("Add an OpenRouter key to load its image models");
            return;
        }
        if (imageModelText != null) imageModelText.setText("Loading image models...");
        netExec.execute(() -> {
            String error = null;
            List<ImageGen.ModelOption> models;
            try {
                models = openRouter
                        ? ImageGen.fetchOpenRouterImageModels(apiKey)
                        : ImageGen.fetchPollinationsModels();
            } catch (Exception e) {
                models = new ArrayList<>();
                error = e.getMessage() == null ? e.toString() : e.getMessage();
            }
            if (models.isEmpty() && !openRouter) {
                models = ImageGen.fallbackPollinationsModels();
            }
            final List<ImageGen.ModelOption> fetched = models;
            final String failure = error;
            final String cacheKey = openRouter ? IMAGE_CACHE_OR[0] : IMAGE_CACHE_FREE[0];
            if (failure == null && !fetched.isEmpty()) {
                prefs.edit().putString(cacheKey, ImageGen.modelsToJson(fetched)).apply();
            }
            runOnUiThread(() -> {
                if (openRouter != "openrouter".equals(imageBackend)) return;
                if (!fetched.isEmpty()) renderImageModelChips(fetched);
                if (imageModelText == null) return;
                if (failure != null && fetched.isEmpty()) {
                    imageModelText.setText("Models unavailable: " + failure);
                } else if (failure != null) {
                    imageModelText.setText(fetched.size() + " cached models (refresh failed: " + failure + ")");
                } else {
                    imageModelText.setText(fetched.size() + " image models");
                }
            });
        });
    }

    // ---- local image models ------------------------------------------------

    private void refreshLocalImageModels() {
        if (imageLocalModelsBox == null) return;
        imageLocalModelsBox.removeAllViews();
        imageLocalDownloadBox.removeAllViews();

        List<File> installed = SdModels.installed(this);
        if (installed.isEmpty()) {
            imageLocalModelsBox.addView(infoText("Nothing downloaded yet - pick a model below."));
            imageLocalModelPath = "";
        }
        for (File file : installed) {
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            boolean selected = file.getAbsolutePath().equals(imageLocalModelPath);
            Button pick = smallBtn(file.getName() + "  (" + SdModels.humanSize(file.length()) + ")",
                    v -> selectLocalImageModel(file));
            pick.setTextSize(11.5f);
            setFlatFill(pick, selected ? 0xFF3B82F6 : 0xFF242424);
            row.addView(pick, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
            row.addView(spaceW(6));
            row.addView(smallBtn("Delete", v -> deleteLocalImageModel(file)));
            imageLocalModelsBox.addView(row);
            imageLocalModelsBox.addView(spaceH(4));
        }

        TextView dlTitle = sectionTitle("Download a model");
        imageLocalDownloadBox.addView(dlTitle);
        boolean anyMissing = false;
        for (SdModels.ImageModel model : SdModels.CATALOG) {
            if (SdModels.isInstalled(this, model)) continue;
            anyMissing = true;
            Button dl = smallBtn("Download " + model.title + "  (" + SdModels.humanSize(model.bytes) + ")",
                    v -> startLocalImageModelDownload(model));
            dl.setTextSize(11.5f);
            imageLocalDownloadBox.addView(dl);
            imageLocalDownloadBox.addView(infoText(model.subtitle));
            imageLocalDownloadBox.addView(spaceH(4));
        }
        if (!anyMissing) {
            imageLocalDownloadBox.addView(infoText("All catalogue models are downloaded."));
        }

        if (!imageLocalModelPath.isEmpty() && !new File(imageLocalModelPath).isFile()) {
            imageLocalModelPath = "";
            prefs.edit().putString("image_local_model", "").apply();
        }
        if (imageLocalModelPath.isEmpty() && !installed.isEmpty()) {
            selectLocalImageModel(installed.get(0));
            return;
        }
        updateLocalModelLabel();
    }

    private void updateLocalModelLabel() {
        if (imageLocalModelText == null) return;
        if (imageLocalModelPath.isEmpty()) {
            imageLocalModelText.setText("No local image model selected");
            return;
        }
        File file = new File(imageLocalModelPath);
        String name = file.getName();
        String state = file.getAbsolutePath().equals(loadedImageModelPath) ? "loaded" : "selected";
        imageLocalModelText.setText(name + "  ·  " + state
                + "  ·  " + imageLocalSteps + " steps  ·  CFG "
                + String.format(Locale.US, "%.1f", imageLocalCfg));
    }

    private void selectLocalImageModel(File file) {
        if (file == null) return;
        imageLocalModelPath = file.getAbsolutePath();
        prefs.edit().putString("image_local_model", imageLocalModelPath).apply();
        for (SdModels.ImageModel model : SdModels.CATALOG) {
            if (model.filename.equals(file.getName())) {
                imageLocalSteps = model.steps;
                imageLocalCfg = model.cfg;
                prefs.edit()
                    .putInt("image_local_steps", imageLocalSteps)
                    .putFloat("image_local_cfg", imageLocalCfg)
                    .apply();
                break;
            }
        }
        updateLocalParamButtons();
        refreshLocalImageModelsUiOnly();
        updateLocalModelLabel();
    }

    private void refreshLocalImageModelsUiOnly() {
        if (imageLocalModelsBox == null) return;
        for (int i = 0; i < imageLocalModelsBox.getChildCount(); i++) {
            View child = imageLocalModelsBox.getChildAt(i);
            if (!(child instanceof LinearLayout)) continue;
            LinearLayout row = (LinearLayout) child;
            if (row.getChildCount() == 0) continue;
            View first = row.getChildAt(0);
            if (!(first instanceof Button)) continue;
            Button pick = (Button) first;
            boolean selected = pick.getText().toString().startsWith(new File(imageLocalModelPath).getName());
            setFlatFill(pick, selected ? 0xFF3B82F6 : 0xFF242424);
        }
    }

    private void startLocalImageModelDownload(SdModels.ImageModel model) {
        if (imageLocalDownloading) {
            toast("A download is already running");
            return;
        }
        imageLocalDownloading = true;
        imageLocalCancel.set(false);
        imageLocalProgress.setVisibility(View.VISIBLE);
        imageLocalProgress.setProgress(0);
        imageLocalStatusText.setVisibility(View.VISIBLE);
        imageLocalStatusText.setText("Starting " + model.filename + "...");
        imageLocalCancelBtn.setVisibility(View.VISIBLE);
        netExec.execute(() -> {
            try {
                SdModels.download(this, model, imageLocalCancel, (done, total, text) ->
                    runOnUiThread(() -> {
                        imageLocalStatusText.setText(text);
                        if (total > 0) {
                            imageLocalProgress.setProgress((int) Math.min(100, done * 100 / total));
                        }
                    }));
                runOnUiThread(() -> {
                    finishLocalDownload();
                    imageLocalStatusText.setText("Downloaded " + model.filename);
                    toast("Model downloaded");
                    refreshLocalImageModels();
                });
            } catch (Exception e) {
                final String message = e.getMessage() == null ? e.toString() : e.getMessage();
                runOnUiThread(() -> {
                    finishLocalDownload();
                    imageLocalStatusText.setText("Download failed: " + message);
                });
            }
        });
    }

    private void finishLocalDownload() {
        imageLocalDownloading = false;
        imageLocalProgress.setVisibility(View.GONE);
        imageLocalCancelBtn.setVisibility(View.GONE);
    }

    private void deleteLocalImageModel(File file) {
        if (file == null) return;
        new AlertDialog.Builder(this)
            .setTitle("Delete " + file.getName() + "?")
            .setNegativeButton("Отмена", null)
            .setPositiveButton("Удалить", (dialog, which) -> {
                if (file.getAbsolutePath().equals(loadedImageModelPath)) {
                    SdEngine.unload();
                    loadedImageModelPath = "";
                }
                file.delete();
                refreshLocalImageModels();
            })
            .show();
    }

    private void updateLocalParamButtons() {
        if (imageLocalStepsBtn != null) imageLocalStepsBtn.setText("Steps: " + imageLocalSteps);
        if (imageLocalCfgBtn != null) {
            imageLocalCfgBtn.setText(String.format(Locale.US, "CFG: %.1f", imageLocalCfg));
        }
        updateLocalModelLabel();
    }

    private void cycleLocalSteps() {
        int[] values = {4, 8, 12, 20, 28};
        int next = values[0];
        for (int i = 0; i < values.length; i++) {
            if (values[i] == imageLocalSteps) {
                next = values[(i + 1) % values.length];
                break;
            }
        }
        imageLocalSteps = next;
        prefs.edit().putInt("image_local_steps", imageLocalSteps).apply();
        updateLocalParamButtons();
    }

    private void cycleLocalCfg() {
        float[] values = {1.0f, 3.5f, 5.0f, 7.0f, 9.0f};
        float next = values[0];
        for (int i = 0; i < values.length; i++) {
            if (Math.abs(values[i] - imageLocalCfg) < 0.01f) {
                next = values[(i + 1) % values.length];
                break;
            }
        }
        imageLocalCfg = next;
        prefs.edit().putFloat("image_local_cfg", imageLocalCfg).apply();
        updateLocalParamButtons();
    }

    private void unloadLocalImageModel() {
        SdEngine.unload();
        loadedImageModelPath = "";
        updateLocalModelLabel();
        toast("Local image model unloaded from RAM");
    }

    private void generateLocalImage(String prompt) {
        if (!SdEngine.isAvailable()) {
            toast("Local image engine is not available in this build");
            return;
        }
        if (imageLocalModelPath.isEmpty() || !new File(imageLocalModelPath).isFile()) {
            toast("Download and select a local image model first");
            return;
        }
        final String path = imageLocalModelPath;
        final int w = ImageGen.clampLocalDimension(imageW);
        final int h = ImageGen.clampLocalDimension(imageH);
        final int steps = imageLocalSteps;
        final float cfg = imageLocalCfg;
        final long seed = System.currentTimeMillis() % 1_000_000_000L;
        final String negative = prefs.getString("image_negative", "");
        final boolean needLoad = !SdEngine.hasModel() || !path.equals(loadedImageModelPath);
        setImageBusy(true, needLoad ? "Loading model..." : "Sampling...");
        final long started = System.currentTimeMillis();
        sdExec.execute(() -> {
            try {
                if (needLoad) {
                    String result = SdEngine.loadModel(path, nThreads, (step, total, seconds) ->
                        runOnUiThread(() -> setImageBusy(true, "Step " + step + "/" + total)));
                    if (result == null || !result.startsWith("OK")) {
                        throw new IOException(result == null ? "Model load failed" : result);
                    }
                    loadedImageModelPath = path;
                    runOnUiThread(this::updateLocalModelLabel);
                }
                runOnUiThread(() -> setImageBusy(true, "Sampling " + steps + " steps..."));
                int[] pixels = SdEngine.generate(prompt, negative, w, h, steps, cfg, seed, "euler_a");
                if (pixels == null || pixels.length < 3) {
                    throw new IOException("The engine returned no picture");
                }
                final int outW = pixels[0];
                final int outH = pixels[1];
                final int[] colors = new int[outW * outH];
                System.arraycopy(pixels, 2, colors, 0, colors.length);
                final Bitmap bitmap = Bitmap.createBitmap(colors, outW, outH, Bitmap.Config.ARGB_8888);
                java.io.ByteArrayOutputStream buffer = new java.io.ByteArrayOutputStream();
                bitmap.compress(Bitmap.CompressFormat.PNG, 100, buffer);
                final byte[] bytes = buffer.toByteArray();
                final long tookMs = System.currentTimeMillis() - started;
                runOnUiThread(() -> {
                    lastImageBytes = bytes;
                    if (imagePreview != null) imagePreview.setImageBitmap(bitmap);
                    setImageBusy(false, String.format(Locale.US, "%d x %d · %.1fs · %d KB · local",
                            outW, outH, tookMs / 1000.0, bytes.length / 1024));
                });
            } catch (Exception e) {
                final String message = e.getMessage() == null ? e.toString() : e.getMessage();
                runOnUiThread(() -> setImageBusy(false, "Failed: " + message));
            }
        });
    }

    // ---- shared ------------------------------------------------------------

    private void applyImageSize(int w, int h) {
        imageW = "local".equals(imageBackend) ? ImageGen.clampLocalDimension(w) : ImageGen.clampDimension(w);
        imageH = "local".equals(imageBackend) ? ImageGen.clampLocalDimension(h) : ImageGen.clampDimension(h);
        prefs.edit().putInt("image_w", imageW).putInt("image_h", imageH).apply();
        if (imageSizeInput != null) imageSizeInput.setText(ImageGen.sizeString(imageW, imageH));
        updateImageSizeLabel();
    }

    private void updateImageSizeLabel() {
        if (imageSizeText == null) return;
        if ("local".equals(imageBackend)) {
            int lw = ImageGen.clampLocalDimension(imageW);
            int lh = ImageGen.clampLocalDimension(imageH);
            imageSizeText.setText(ImageGen.pixelsLabel(lw, lh)
                    + " · local grid 64 px (256-1024)");
        } else {
            imageSizeText.setText(ImageGen.pixelsLabel(imageW, imageH)
                    + " · " + ImageGen.resolutionTierFor(imageW, imageH) + " tier");
        }
    }

    private void setImageBusy(boolean busy, String status) {
        if (imageGenerateBtn != null) {
            imageGenerateBtn.setEnabled(!busy);
            imageGenerateBtn.setText(busy ? "Generating..." : "Generate image");
        }
        if (imageStatusText != null) imageStatusText.setText(status);
    }

    private void generateImage() {
        String prompt = imagePromptInput == null ? "" : imagePromptInput.getText().toString().trim();
        String problem = ImageGen.validatePrompt(prompt);
        if (problem != null) {
            toast(problem);
            return;
        }
        if ("local".equals(imageBackend)) {
            generateLocalImage(prompt);
            return;
        }
        final boolean openRouter = "openrouter".equals(imageBackend);
        final String apiKey;
        if (openRouter) {
            apiKey = imageKeyInput == null ? "" : imageKeyInput.getText().toString().trim();
            if (apiKey.isEmpty()) {
                toast("Add your OpenRouter key first");
                return;
            }
            prefs.edit().putString("openrouter_key", apiKey).apply();
            if (currentImageModel().isEmpty()) {
                toast("Pick an image model first");
                return;
            }
        } else {
            apiKey = "";
            if (currentImageModel().isEmpty()) selectImageModel("sana");
        }
        final String model = currentImageModel();
        final int w = imageW;
        final int h = imageH;
        final boolean exact = imageExactPixels;
        final long seed = System.currentTimeMillis() % 1_000_000_000L;
        setImageBusy(true, "Generating " + ImageGen.sizeString(w, h) + "...");
        final long started = System.currentTimeMillis();
        netExec.execute(() -> {
            try {
                byte[] bytes = openRouter
                        ? ImageGen.generateOpenRouter(apiKey, model, prompt, w, h, exact, seed)
                        : ImageGen.generatePollinations(prompt, model, w, h, seed);
                Bitmap bitmap = BitmapFactory.decodeByteArray(bytes, 0, bytes.length);
                if (bitmap == null) {
                    throw new IOException("Response is not an image (" + bytes.length + " bytes)");
                }
                final byte[] imageBytes = bytes;
                final Bitmap decoded = bitmap;
                final long tookMs = System.currentTimeMillis() - started;
                runOnUiThread(() -> {
                    lastImageBytes = imageBytes;
                    if (imagePreview != null) imagePreview.setImageBitmap(decoded);
                    setImageBusy(false, String.format(Locale.US, "%d x %d · %.1fs · %d KB",
                            decoded.getWidth(), decoded.getHeight(), tookMs / 1000.0,
                            imageBytes.length / 1024));
                });
            } catch (Exception e) {
                final String message = e.getMessage() == null ? e.toString() : e.getMessage();
                runOnUiThread(() -> setImageBusy(false, "Failed: " + message));
            }
        });
    }

    private Uri saveImageToGallery(byte[] bytes) throws IOException {
        String name = "obsidian_" + System.currentTimeMillis() + ".png";
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            ContentValues values = new ContentValues();
            values.put(MediaStore.Images.Media.DISPLAY_NAME, name);
            values.put(MediaStore.Images.Media.MIME_TYPE, "image/png");
            values.put(MediaStore.Images.Media.RELATIVE_PATH,
                    Environment.DIRECTORY_PICTURES + "/ObsidianAI");
            values.put(MediaStore.Images.Media.IS_PENDING, 1);
            Uri uri = getContentResolver().insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values);
            if (uri == null) throw new IOException("MediaStore refused the insert");
            try (OutputStream out = getContentResolver().openOutputStream(uri)) {
                if (out == null) throw new IOException("Cannot open the output stream");
                out.write(bytes);
            }
            ContentValues done = new ContentValues();
            done.put(MediaStore.Images.Media.IS_PENDING, 0);
            getContentResolver().update(uri, done, null, null);
            return uri;
        }
        File base = getExternalFilesDir(Environment.DIRECTORY_PICTURES);
        File dir = new File(base == null ? getFilesDir() : base, "ObsidianAI");
        if (!dir.exists() && !dir.mkdirs()) throw new IOException("Cannot create the pictures folder");
        File file = new File(dir, name);
        try (OutputStream out = new java.io.FileOutputStream(file)) {
            out.write(bytes);
        }
        MediaScannerConnection.scanFile(this, new String[]{file.getAbsolutePath()}, null, null);
        return Uri.fromFile(file);
    }

    private void saveLastImage(boolean showToast) {
        if (lastImageBytes == null) {
            toast("Generate an image first");
            return;
        }
        try {
            saveImageToGallery(lastImageBytes);
            if (showToast) toast("Saved to Pictures/ObsidianAI");
        } catch (Exception e) {
            toast("Save failed: " + (e.getMessage() == null ? e.toString() : e.getMessage()));
        }
    }

    private void shareLastImage() {
        if (lastImageBytes == null) {
            toast("Generate an image first");
            return;
        }
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            saveLastImage(true);
            toast("Image saved - share it from the gallery");
            return;
        }
        try {
            Uri uri = saveImageToGallery(lastImageBytes);
            Intent share = new Intent(Intent.ACTION_SEND);
            share.setType("image/png");
            share.putExtra(Intent.EXTRA_STREAM, uri);
            share.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            startActivity(Intent.createChooser(share, "Share image"));
        } catch (Exception e) {
            toast("Share failed: " + (e.getMessage() == null ? e.toString() : e.getMessage()));
        }
    }

    // -------------------------------------------------------------------------
    // Engine tab: native Obsidron runtime (Vulkan 3D + JIT scripting)
    // -------------------------------------------------------------------------
    private View buildEngineTab() {
        ScrollView sv = new ScrollView(this);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dpInt(12), dpInt(12), dpInt(12), dpInt(16));

        box.addView(sectionTitle("Obsidron Engine"));
        box.addView(infoText("Vulkan 3D engine + Obsidronium JIT runtime (libobsidian_native.so) "
            + "and GGUF inference (libobsidian_ai.so)."));

        LinearLayout createRow = new LinearLayout(this);
        createRow.setOrientation(LinearLayout.HORIZONTAL);
        createRow.setPadding(0, dpInt(8), 0, dpInt(8));
        createRow.addView(primaryBtn("New 2D", v -> createEngineProject(0)));
        createRow.addView(spaceW(6));
        createRow.addView(primaryBtn("New 3D", v -> createEngineProject(1)));
        createRow.addView(spaceW(6));
        createRow.addView(smallBtn("Snake", v -> createEngineProject(2)));
        box.addView(createRow);

        box.addView(sectionTitle("Projects"));
        engineProjectsBox = new LinearLayout(this);
        engineProjectsBox.setOrientation(LinearLayout.VERTICAL);
        box.addView(engineProjectsBox);
        box.addView(spaceH(12));
        TextView hint = infoText("Play открывает GamePlayerActivity: нативный движок исполняет main.obs "
            + "и рисует сцену через Vulkan.");
        box.addView(hint);

        sv.addView(box);
        return sv;
    }

    private void refreshEngineProjects() {
        if (engineProjectsBox == null) return;
        if (engineStore == null) engineStore = new ProjectStore(this);
        engineProjectsBox.removeAllViews();
        List<File> projects = engineStore.projects();
        if (projects.isEmpty()) {
            engineProjectsBox.addView(infoText("No projects yet — создайте 2D или 3D проект."));
            return;
        }
        for (File project : projects) {
            boolean is3D = engineStore.is3DProject(project);
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(0, dpInt(3), 0, dpInt(3));
            TextView label = infoText(project.getName() + (is3D ? "  ·  3D" : "  ·  2D"));
            row.addView(label, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
            row.addView(primaryBtn("Play", v -> playEngineProject(project, is3D)));
            row.addView(spaceW(6));
            row.addView(smallBtn("Del", v -> confirmDeleteEngineProject(project)));
            engineProjectsBox.addView(row);
        }
    }

    private void createEngineProject(int kind) {
        if (engineStore == null) engineStore = new ProjectStore(this);
        try {
            if (kind == 2) engineStore.createSnakeProject(null);
            else if (kind == 1) engineStore.create3DProject(null);
            else engineStore.createProject(null);
        } catch (Exception e) {
            toast("Не удалось создать проект: " + e.getMessage());
            return;
        }
        refreshEngineProjects();
    }

    private void confirmDeleteEngineProject(File project) {
        new AlertDialog.Builder(this)
            .setMessage("Удалить проект \"" + project.getName() + "\"?")
            .setNegativeButton("Отмена", null)
            .setPositiveButton("Удалить", (d, w) -> {
                try {
                    engineStore.delete(project);
                } catch (Exception e) {
                    toast("Не удалось удалить: " + e.getMessage());
                    return;
                }
                refreshEngineProjects();
            })
            .show();
    }

    private void playEngineProject(File project, boolean is3D) {
        Intent intent = new Intent(this, GamePlayerActivity.class);
        intent.putExtra("projects_root", engineStore.root.getAbsolutePath());
        intent.putExtra("project_name", project.getName());
        intent.putExtra("is_3d", is3D);
        startActivity(intent);
    }

    // -------------------------------------------------------------------------
    // Chat / Autonomous Agent Loop
    // -------------------------------------------------------------------------
    /** Shows the temperature and budget the current settings really use under the model name. */
    private void updateEffortCardNote() {
        if (effortSlider == null) return;
        int stop = prefs.getInt("effort_stop", 1);
        float t = AgentRuntime.temperatureForEffort(stop, temperature);
        effortSlider.setSamplingNote(String.format(Locale.US, "T %.2f \u00b7 %d tok", t,
                EffortSliderView.tokensFor(stop)));
    }

    private void applySavedEffort() {
        int stop = prefs.getInt("effort_stop", 1);
        AgentRuntime.effortStop = stop;
        AgentRuntime.maxTokensOverride = EffortSliderView.tokensFor(stop);
    }

    private void onSendOrStopClicked() {
        applySavedEffort();
        if (aiBusy) {
            agent.abort();
            sendStopBtn.setText("...");
            return;
        }
        String text = chatInput.getText().toString().trim();
        if (text.isEmpty()) return;
        chatInput.setText("");

        chatAdapter.addItem(new ChatAdapter.Item(ChatAdapter.ItemType.USER, "", text));
        autoScrollEnabled = true;
        forceScrollToBottom();

        aiBusy = true;
        sendStopBtn.setText("Stop");
        statusPos = -1;
        streamPos = -1;
        streamActive = true;
        synchronized (streamBuf) { streamBuf.setLength(0); }
        lastStreamPostNs = 0;
        writingShown = false;
        showOrUpdateStatus("Thinking...");

        String token = ""; // GitHub removed
        final float turnTemperature = AgentRuntime.temperatureForEffort(
                AgentRuntime.effortStop, temperature);
        aiExec.execute(() -> {
            agent.runTurn(text, token, activeWorkspace, activeOwner, activeRepo, activeBranch,
                8, turnTemperature, coolDelayMs, true, new AgentRuntime.Listener() {
                @Override
                public void onStatus(String status) {
                    writingShown = false;
                    streamActive = true; // a new step may stream again
                    runOnUiThread(() -> {
                        showOrUpdateStatus(status);
                        scrollToBottomIfFollowing();
                    });
                }

                @Override
                public void onStreamToken(String tok) {
                    if (tok == null || tok.isEmpty()) return;
                    synchronized (streamBuf) { streamBuf.append(tok); }
                    long now = System.nanoTime();
                    // ~50 ms between UI updates keeps the word-by-word feel without flooding the list
                    if (now - lastStreamPostNs < 50_000_000L) return;
                    lastStreamPostNs = now;
                    flushStreamBuffer();
                }

                @Override
                public void onThought(String thought) {
                    if (thought == null || thought.isEmpty()) return;
                    final String text = thought;
                    runOnUiThread(() -> {
                        clearStatusItem();
                        ChatAdapter.Item item = new ChatAdapter.Item(ChatAdapter.ItemType.THOUGHT, "", text);
                        if (streamPos >= 0) {
                            chatAdapter.replaceItem(streamPos, item);
                            streamPos = -1;
                        } else {
                            chatAdapter.addItem(item);
                        }
                        scrollToBottomIfFollowing();
                    });
                }

                @Override
                public void onCodeMessage(String title, String lang, String code) {
                    writingShown = false;
                    endStreamBlock();
                    runOnUiThread(() -> {
                        clearStatusItem();
                        dropStreamItem();
                        chatAdapter.addItem(new ChatAdapter.Item(ChatAdapter.ItemType.CODE_MESSAGE, title, lang, code));
                        scrollToBottomIfFollowing();
                    });
                }

                @Override
                public void onBlocked(String toolName, String reason) {
                    writingShown = false;
                    endStreamBlock();
                    runOnUiThread(() -> {
                        clearStatusItem();
                        dropStreamItem();
                        chatAdapter.addItem(new ChatAdapter.Item(ChatAdapter.ItemType.BLOCKED, "Safety Guard", reason));
                        scrollToBottomIfFollowing();
                    });
                }

                @Override
                public void onAssistantMessage(String message) {
                    writingShown = false;
                    endStreamBlock();
                    runOnUiThread(() -> {
                        clearStatusItem();
                        ChatAdapter.Item item = new ChatAdapter.Item(
                            ChatAdapter.ItemType.ASSISTANT, "", message);
                        if (streamPos >= 0) {
                            chatAdapter.replaceItem(streamPos, item);
                            streamPos = -1;
                        } else {
                            chatAdapter.addItem(item);
                        }
                        scrollToBottomIfFollowing();
                    });
                }

                @Override
                public void onError(String error) {
                    writingShown = false;
                    endStreamBlock();
                    runOnUiThread(() -> {
                        clearStatusItem();
                        dropStreamItem();
                        chatAdapter.addItem(new ChatAdapter.Item(ChatAdapter.ItemType.ERROR, "", error));
                        scrollToBottomIfFollowing();
                    });
                }

                @Override
                public void onRepoChanged() {
                    runOnUiThread(() -> {
                        refreshHeader();
                        refreshRepoChangesUi();
                    });
                }
            });

            runOnUiThread(() -> {
                aiBusy = false;
                endStreamBlock();
                sendStopBtn.setText("Send");
            });
        });
    }

    /** Pushes buffered model tokens into the live assistant bubble. */
    private void flushStreamBuffer() {
        if (!streamActive) return;
        final String chunk;
        synchronized (streamBuf) {
            if (streamBuf.length() == 0) return;
            chunk = cleanStreamChunk(streamBuf.toString());
            streamBuf.setLength(0);
        }
        if (chunk.isEmpty()) return;
        runOnUiThread(() -> {
            if (!streamActive) return;
            clearStatusItem();
            if (streamPos < 0) streamPos = chatAdapter.startStreamingAssistant();
            chatAdapter.appendStream(streamPos, chunk);
            if (writingShown) writingShown = false;
            scrollToBottomIfFollowing();
        });
    }

    private static String cleanStreamChunk(String raw) {
        return raw.replace("<think>", "").replace("</think>", "")
                  .replace("<thought>", "").replace("</thought>", "")
                  .replace("<tool_call>", "").replace("</tool_call>", "")
                  .replace("<|im_start|>", "").replace("<|im_end|>", "");
    }

    /** Ends the current streamed block: no more tokens go into it and its buffer is dropped. */
    private void endStreamBlock() {
        streamActive = false;
        synchronized (streamBuf) { streamBuf.setLength(0); }
    }

    /** Removes the half-streamed raw text once the turn is parsed into a real message. */
    private void dropStreamItem() {
        if (streamPos >= 0) {
            chatAdapter.removeItem(streamPos);
            streamPos = -1;
        }
    }

    private void showOrUpdateStatus(String status) {
        if (statusPos < 0) {
            statusPos = chatAdapter.getItemCount();
            chatAdapter.addItem(new ChatAdapter.Item(ChatAdapter.ItemType.STATUS, "", status));
        } else {
            chatAdapter.replaceItem(statusPos,
                new ChatAdapter.Item(ChatAdapter.ItemType.STATUS, "", status));
        }
    }

    private void clearStatusItem() {
        if (statusPos >= 0) {
            chatAdapter.removeItem(statusPos);
            statusPos = -1;
        }
    }

    private boolean isRecyclerAtBottom() {
        if (chatRecycler == null) return true;
        int range = chatRecycler.computeVerticalScrollRange();
        int extent = chatRecycler.computeVerticalScrollExtent();
        int offset = chatRecycler.computeVerticalScrollOffset();
        if (range <= extent) return true;
        return (offset + extent) >= (range - dpInt(36));
    }

    private void forceScrollToBottom() {
        int count = chatAdapter.getItemCount();
        if (count > 0) {
            chatRecycler.post(() -> {
                int c = chatAdapter.getItemCount();
                if (c > 0) chatRecycler.scrollToPosition(c - 1);
            });
        }
    }

    private void scrollToBottomIfFollowing() {
        if (!autoScrollEnabled || userTouchingChat) return;
        if (chatRecycler.getScrollState() != RecyclerView.SCROLL_STATE_IDLE) return;
        int count = chatAdapter.getItemCount();
        if (count <= 0) return;
        chatRecycler.post(() -> {
            if (!autoScrollEnabled || userTouchingChat) return;
            if (chatRecycler.getScrollState() != RecyclerView.SCROLL_STATE_IDLE) return;
            int c = chatAdapter.getItemCount();
            if (c > 0) chatRecycler.scrollToPosition(c - 1);
        });
    }

    // -------------------------------------------------------------------------
    // GitHub Repos & Actions
    // -------------------------------------------------------------------------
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
        return flatButton(label, 0xFF4A4A4A, 12.5f, l);
    }

    private Button smallBtn(String label, View.OnClickListener l) {
        Button b = flatButton(label, 0xFF2E2E2E, 12f, l);
        b.setPadding(dpInt(10), dpInt(4), dpInt(10), dpInt(4));
        return b;
    }

    /** Flat solid fill with rounded corners; the drawable name is legacy, no gradient is set. */
    private GradientDrawable flatFill(int argb) {
        GradientDrawable gd = new GradientDrawable();
        gd.setShape(GradientDrawable.RECTANGLE);
        gd.setColor(argb);
        gd.setCornerRadius(dp(8));
        return gd;
    }

    private static int darken(int argb, float factor) {
        int a = (argb >>> 24) & 0xFF;
        int r = Math.round(((argb >> 16) & 0xFF) * factor);
        int g = Math.round(((argb >> 8) & 0xFF) * factor);
        int b = Math.round((argb & 0xFF) * factor);
        return (a << 24) | (r << 16) | (g << 8) | b;
    }

    private static int withAlpha(int argb, float alpha) {
        int a = Math.round(255f * alpha);
        return (a << 24) | (argb & 0x00FFFFFF);
    }

    /** normal / pressed / disabled states, all solid colours - no gradient, no elevation overlay. */
    private Drawable flatButtonBackground(int argb) {
        StateListDrawable states = new StateListDrawable();
        states.addState(new int[]{android.R.attr.state_pressed}, flatFill(darken(argb, 0.82f)));
        states.addState(new int[]{android.R.attr.state_enabled}, flatFill(argb));
        states.addState(new int[]{}, flatFill(withAlpha(argb, 0.55f)));
        return states;
    }

    private Button flatButton(String label, int fill, float textSize, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(textSize);
        b.setTextColor(Color.WHITE);
        b.setBackgroundTintList(null);
        b.setBackground(flatButtonBackground(fill));
        // Material buttons animate elevation; that overlay is what looked like a gradient.
        b.setStateListAnimator(null);
        b.setElevation(0f);
        b.setMinHeight(dpInt(34));
        b.setMinimumHeight(dpInt(34));
        b.setPadding(dpInt(12), dpInt(6), dpInt(12), dpInt(6));
        b.setOnClickListener(l);
        return b;
    }

    private void setFlatFill(Button b, int fill) {
        if (b == null) return;
        b.setBackgroundTintList(null);
        b.setBackground(flatButtonBackground(fill));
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
