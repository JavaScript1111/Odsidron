// SPDX-License-Identifier: MIT - Obsidian Core Studio, see LICENSE
#pragma once
#include "gltf_loader.hpp"
#include "studio_font.hpp"
#include "studio_scene.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const {
        return px >= x && px >= 0 && px <= x + w && py >= y && py <= y + h;
    }
};

struct DrawBatch {
    std::vector<UiVertex> verts;
    Rect scissor;
    bool hasScissor = false;
};

struct StudioCallbacks {
    std::function<void(bool)> setKeyboardVisible;
    std::function<void()> openFontPicker;
    std::function<void(const std::string &projName, const std::string &nodeId)> openTexturePicker;
    std::function<void(const std::string &projName, const std::string &nodeId)> openModelPicker;
    // project, app label, is3D, package id, version name, version code, icon file,
    // signing key alias + password (empty alias = the studio release identity)
    std::function<void(const std::string &projName, const std::string &appName, bool is3D,
                       const std::string &pkgId, const std::string &versionName, int versionCode,
                       const std::string &iconPath, const std::string &keyAlias,
                       const std::string &keyPass)> buildApk;
    std::function<void()> pickAppIcon;
    // OpenRouter chat: system = engine brief, user = the request. The answer comes back
    // through StudioApp::onAiResult().
    // messagesJson is a JSON array of {"role":"system|user|assistant","content":"..."}.
    // maxTokens is the answer budget from the effort slider (studio_app.cpp, drawEffortCard).
    std::function<void(const std::string &key, const std::string &model,
                       const std::string &messagesJson, int maxTokens)> aiChat;
    std::function<void(const std::string &key)> aiListModels;
    std::function<void(const std::string &projectName)> saveGame;
    std::function<void()> importGame;
    std::function<void(const std::string &key)> saveAiKey;
    std::function<std::string()> loadAiKey;
    std::function<void(bool)> setOrientationPortrait;
    std::function<void(const std::string &kind, const std::string &name)> createProject;
    std::function<void(const std::string &oldName, const std::string &newName)> renameProject;
    std::function<void(const std::string &name)> deleteProject;
    std::function<std::vector<std::pair<std::string, bool>>()> listProjects;
    std::function<void(int family, int size, int theme, int tabSpaces, bool lineNums, const std::string &customFont)> savePrefs;
};

// Graphics / shader quality. Values are applied live to the frame builder and to the
// mesh shader push constants; they are stored in <projects>/graphics.json.
struct GraphicsSettings {
    int preset = 1;              // 0 performance, 1 balanced, 2 quality, 3 custom
    int shadowMode = 1;          // 0 off, 1 fast (1 tap), 2 soft (3x3 PCF)
    float shadowStrength = 1.0f; // 0..1 blend of the shadow term
    int meshDetail = 1;          // 0 = half segments, 1 = as authored, 2 = 1.5x
    float cullDistance = 0.0f;   // 0 = draw everything
    int skyDetail = 1;           // 0 = 12x6 panorama grid, 1 = 32x16, 2 = 48x24
    bool gridInGame = true;      // editor grid + wireframes
    bool showFps = true;         // FPS badge in Play / exported game
    bool showConsole = true;     // console overlay in Play / exported game
};

// Breadcrumb for the crash handler in native.cpp (async-signal-safe plain buffer).
void obsidianSetBreadcrumb(const char *what);

class StudioApp {
public:
    enum class RibbonTab { PROJECTS, HOME, CREATE, VIEW, SCRIPTS };
    enum class ToolMode { SELECT, MOVE, SCALE, ROTATE };
    enum class ModalKind { NONE, INSERT, COLOR, MATERIAL, SHAPE, SETTINGS, TEXT_PROMPT, NEW_PROJECT, REPARENT, SKY, EXPORT, AI, AI_MODELS, GRAPHICS, SCRIPTS };

    float width = 1080.0f;
    float height = 2200.0f;
    float density = 3.0f;

    std::string projectsRoot;
    std::string currentProjectDir;
    std::string currentProjectName;
    bool currentIs3D = true;

    StudioScene scene;
    std::string selectedId;
    bool multiSelectMode = false;
    std::vector<std::string> multiSelectedIds;
    ToolMode toolMode = ToolMode::SELECT;
    RibbonTab activeRibbon = RibbonTab::HOME;

    bool showProjectsTab = true;
    bool playerOnly = false;
    bool showExplorer = true;
    bool showProperties = true;
    bool showOutput = true;
    // The editor grid is off by default: a grid that a project cannot get rid of is a bug, and
    // "how do I delete this grid" was the most confusing part of the viewport. Persisted in
    // graphics.json, so whatever you pick survives a restart.
    bool showGrid = false;
    GraphicsSettings gfx;
    void loadGraphics();
    void saveGraphics();
    // Scripting dialect for the open project: StudioLang::OBSIDRONIUM (default) or StudioLang::LUA.
    // Both run on the same C runtime; see studio_lang.hpp. Stored in <project>/project.json.
    int scriptLang = 0;
    // Static half of the AI system prompt, rebuilt only when the project or the dialect changes.
    // Wrapped chat lines. Wrapping measures every character of every message, and the panel is
    // redrawn every frame, so the result is cached and only rebuilt when the chat changes.
    struct AiLine {
        std::string text;
        uint32_t col;
        bool user;
    };
    std::vector<AiLine> aiLines;
    unsigned long long aiLinesKey = 0;
    // Effort slider: 0..1 position, snapped to four stops (low / normal / high / max).
    // Higher effort = longer answer budget, so slower and more expensive.
    float aiEffortT = 0.3334f;
    bool aiEffortActive = false;
    Rect rEffortTrack;
    int aiEffortStops() const { return 4; }
    int aiEffort() const;
    int aiMaxTokens() const;
    void setAiEffortFromX(float px);
    void snapAiEffort();
    void drawEffortCard(const Rect &card, float pxSize);
    void loadAiSettings();
    void saveAiSettings();
    std::string aiBriefCache;
    int aiBriefLang = -1;
    std::string aiBriefProject;
    void loadProjectSettings();
    void saveProjectSettings();
    void reportScriptNotes();
    void applyGraphicsPreset(int preset);
    bool showColliders = true;
    bool showShadows = true;
    bool useCamera3DInPlay = true;

    // Editor / 3D camera state
    float camTargetX = 0, camTargetY = 1.5f, camTargetZ = -3.0f;
    float camYaw = 0.36f, camPitch = 0.34f, camDist = 28.0f;

    // Obsidronium runtime state
    bool runningLua = false;
    std::string prePlaySceneJson;
    std::string last2DFrameJson;
    // The frame the runtime returned for the previous step, already parsed: the 2D overlay used to
    // parse the same several-KB JSON a second time every frame.
    JsonVal last2DFrameVal;

    // Script tabs & Obsidronium code editor
    std::vector<std::string> openScripts;
    std::string activeScript;
    float editorScrollY = 0;
    bool editorFocused = false;
    bool editorPortrait = false;
    std::string editorStatus;
    uint32_t editorStatusCol = 0;

    // Output & Command bar
    struct OutLine { std::string text; uint32_t color; };
    std::vector<OutLine> outputLines;
    std::string commandText;
    bool commandFocused = false;

    // Settings
    int prefFontFamily = 0;
    int prefFontSize = 14;
    int prefTheme = 0;
    int prefTabSpaces = 4;
    bool prefLineNumbers = true;
    int circleSegments = 32;
    std::string prefCustomFontPath;

    // AI chat (OpenRouter). The key never leaves the device except as the
    // Authorization header of the request it authorises. The whole conversation is kept
    // in aiChatLog (and mirrored to <project>/ai_chat.json), so the model remembers
    // everything said and done in this project.
    struct AiMsg {
        bool user = false;
        std::string text;
    };
    std::string aiKey;
    // Coding-agent model, about 2.5B active parameters: fast first token and good at writing
    // engine scripts. Free ids get retired, so the list is only a hint - the picker always
    // also offers "Fetch free models" (live catalogue) and a manual id.
    std::string aiModel = "recursive/flint-v1.1:free";
    std::vector<AiMsg> aiChatLog;
    int aiChatScroll = 0;        // messages scrolled up from the newest
    float scriptPickScroll = 0.0f;
    std::string aiPrompt;        // draft of the next message
    std::string aiStatus;
    std::vector<std::string> aiModels;
    float aiModelsScrollY = 0.0f;
    bool aiPromptFocused = false;
    bool aiBusy = false;
    bool aiKeyLoaded = false;
    std::string aiLastRaw;
    std::string aiLastScriptError;
    std::string aiChatProject;   // project the loaded log belongs to
    int aiAppliedActions = 0;
    bool aiRetryUsed = false;
    std::string aiActionSummary;   // one line per applied action, kept in the chat memory

    // APK export settings (Build APK dialog)
    struct ExportSettings {
        std::string appName;
        std::string pkgId;
        std::string versionName = "1.0.0";
        int versionCode = 1;
        std::string iconPath;      // absolute path of the chosen launcher icon
        std::string keyAlias;      // empty = studio release key
        std::string keyPassword;
    } exportSettings;
    bool exportSettingsInit = false;

    // Modals & prompts
    ModalKind modal = ModalKind::NONE;
    std::string insertParentId;
    std::string promptTitle;
    std::string promptValue;
    std::string promptTargetKey;
    std::string promptExtra;

    // Color wheel state (HSV 0..1)
    float wheelH = 0.58f, wheelS = 0.85f, wheelV = 0.77f;
    bool skyEditBot = false;
    int lastRequestedOrientation = -1; // -1=unset, 0=landscape, 1=portrait

    // Animation editor / player state (Roblox-style multi-track clips)
    bool showAnimator = false;
    AnimDoc activeAnim;
    std::string activeAnimFile;
    std::string animTargetNodeId;   // clip owner: a Model/Folder may own a clip, tracks are parts
    bool animPlaying = false;
    float animTime = 0.0f;
    float animScrollY = 0.0f;
    int animBoneNodeIdx = 0;
    int animTrackIdx = 0;           // selected track inside activeAnim
    bool animAutoKey = true;        // moving a part at the playhead writes a key there
    bool animAutoKeyDirty = false;  // keys changed, clip file not flushed yet
    float animAutoKeySaveTimer = 0.0f;
    float gltfLiveAnimTime = 0.0f;
    std::unordered_map<std::string, GltfModelAsset> gltfCache;
    std::unordered_map<std::string, AnimDoc> animDocCache;   // live playback cache (per clip file)
    std::string lastAutoScrollSelection;

    // Equirectangular sky panorama (own GPU image, not part of the atlas)
    std::vector<uint8_t> skyRgba;
    int skyW = 0, skyH = 0;
    uint64_t skyVersion = 0;
    std::string skyLoadedPath;
    std::vector<UiVertex> skyVerts;   // 6 gradient verts, or a textured panorama grid
    bool skyTextureActive = false;

    // 3D texture atlas (1024x1024, 4x4 tiles of 256x256)
    static constexpr uint32_t kTexAtlasSize = 1024;
    std::vector<uint8_t> texAtlasRgba;
    std::vector<std::string> texAtlasPaths;
    uint64_t texAtlasVersion = 0;

    // Scroll offsets
    float ribbonScrollX = 0;
    float ribbonContentW = 0.0f;   // measured width of the current ribbon page
    float explorerScrollY = 0;
    float propsScrollY = 0;
    float outputScrollY = 0;
    float projectsScrollY = 0;

    StudioFont font;
    StudioCallbacks callbacks;

    Rect rTopTabs, rRibbon, rDocTabs, rViewport, rRightDock, rExplorer, rProperties, rBottomDock, rOutLog, rCmdBar;

    std::vector<MeshVertex> frame3DMesh;
    std::vector<MeshVertex> frame3DShadowCasters;
    std::vector<MeshVertex> frame3DLines;
    std::vector<MeshVertex> frame3DOverlayLines;
    // Per-node vertex cache: a primitive only has to be re-tessellated when the node actually
    // changes (transform, size, colour, texture, detail). A static scene is then a memcpy per
    // frame instead of thousands of sin/cos and push_back calls.
    struct MeshCacheEntry {
        uint64_t hash = 0;
        bool shadow = false;
        std::vector<MeshVertex> verts;
    };
    std::unordered_map<std::string, MeshCacheEntry> meshCache;
    int meshCacheSweepFrame = 0;
    int culledMeshCount = 0;
    int drawnMeshCount = 0;
    float viewProj[16]{};
    float lightVP[16]{};
    float skyTop[4]{0.12f, 0.43f, 0.77f, 1.0f};
    float skyBot[4]{0.55f, 0.77f, 0.95f, 1.0f};
    float skyTint[4]{1.0f, 1.0f, 1.0f, 0.42f};
    float sunDir[4]{0.55f, 0.85f, 0.40f, 0.0f};
    bool has3DViewportVisible = true;

    std::vector<DrawBatch> uiBatches;
    // Vertex buffers of the previous frame, recycled instead of freed: the UI is rebuilt every
    // frame and re-growing these vectors hundreds of times per second is measurable on a phone.
    std::vector<DrawBatch> uiBatchSpare;

    void init(const std::string &rootDir, const std::string &initialProjName, bool is3D,
              int fontFamily, int fontSize, int theme, int tabSpaces, bool lineNums, const std::string &customFont);
    void initPlayer(const std::string &rootDir, const std::string &projName, bool is3D);
    void onApkBuildResult(bool ok, const std::string &msg);
    void openProject(const std::string &projName, bool is3D);
    void applyFont(const std::string &customPath, int family);
    void applyNodeTexture(const std::string &nodeId, const std::string &relPath);
    void setAppIconPath(const std::string &absPath) { exportSettings.iconPath = absPath; }
    void onGameSaved(bool ok, const std::string &msg);
    void recoverAfterCrash();
    bool validateScripts(std::string &firstError);
    bool aiWriteScript(const std::string &rel, const std::string &content, std::string &err);
    // The Explorer draws nodes, not files: a script written by the AI needs a Script node too.
    void aiRegisterScriptNode(const std::string &rel);
    bool aiTextAsksToDelete(const std::string &text);
    bool aiTurnMayDelete = false;
    std::unordered_set<std::string> aiCreatedThisTurn;
    int aiSkippedDeletes = 0;
    int aiSceneNodesBefore = 0;
    void aiBackupFile(const std::string &rel);
    int restoreAiBackups(bool report);
    bool aiInjectRequire(const std::string &module);
    void onAiResult(bool ok, const std::string &content);
    void onAiModels(const std::string &list);
    void aiSend();
    void aiRequest(const std::string &extraSystem);
    void aiRepairStep(const std::string &reason);
    void aiPushMsg(bool user, const std::string &text);
    void aiLoadChat();
    void aiSaveChat();
    void aiClearChat();
    std::string aiBuildMessages(const std::string &extraSystem);
    std::string aiProjectContext();
    int aiChatLineCount(float maxW, float pxSize);
    void renderAiChat(float x, float y, float w, float h, float pxSize);
    void buildAiLines(float maxW, float pxSize);
    // In-game HUD: FPS badge + console overlay (prints and runtime errors).
    void renderGameOverlay(const Rect &area);
    void pushGameConsole(const std::string &text, bool error);
    float gameTime = 0.0f;
    float fpsValue = 0.0f;
    int fpsFrameCount = 0;
    float fpsAccum = 0.0f;
    struct GameLogLine {
        float time = 0.0f;
        std::string text;
        bool error = false;
    };
    std::vector<GameLogLine> gameConsole;
    static std::string asciiOnly(const std::string &in);
    bool aiApplyResponse(const std::string &content);
    bool aiApplyAction(const JsonVal &a);
    void aiApplyProps(SceneNode &n, const JsonVal &a);
    SceneNode *aiFindNode(const std::string &ref);
    std::string aiEngineBrief() const;
    bool loadSkyTexture(const std::string &relPath);
    void buildSkyGeometry(const Rect &vp);
    void animAutoKeyFor(SceneNode &n);
    void animPrimeTrack(SceneNode &n);   // records the base pose at t=0 before an edit
    void animSetTime(float t);            // pause + snap + apply a scrub position
    void applyNodeModel(const std::string &nodeId, const std::string &relPath);
    GltfModelAsset *getOrLoadGltf(const std::string &relPath);
    void step(float dt);
    void buildFrame(float w, float h, float d);
    void onTouch(int action, int pointerIndex, int pointerCount, const int *ids, const float *xs, const float *ys);
    void onTextInput(const std::string &utf8);
    void onKeyCode(int keyCode);
    void dispose();
    Rect closePlayBtnRect() const;

private:
    struct HitBox {
        Rect r;
        std::function<void()> onTap;
    };
    std::vector<HitBox> hitBoxes;
    Rect currentClipRect{0, 0, 0, 0};
    bool hasClipRect = false;

    Rect rAnimTrack{0, 0, 0, 0};
    float animScrubMaxT = 1.0f;

    int touchMode = 0; // 0=none, 1=orbit, 2=pan_pinch, 3=gizmo, 5=scroll_ribbon, 6=scroll_exp, 7=scroll_props, 8=scroll_ed, 9=scroll_out, 10=scroll_proj, 11=close_play, 12=wheel_hs, 13=wheel_val, 14=timeline_scrub
    int dragAxis = -1;
    int closePointerId = -1;
    float downX = 0, downY = 0, lastX = 0, lastY = 0, lastPinch = -1;
    bool moved = false;
    Rect rWheel{0, 0, 0, 0}, rValBar{0, 0, 0, 0};
    struct GizmoTip { int axis; float sx, sy, bx, by; };
    std::vector<GizmoTip> gizmoTips;
    std::vector<int> gamePointers;   // pointers currently delivered to the running game

    Vec3f eye{}, fwd{}, right{}, up{};
    float focalLen = 600.0f;

    void syncOrientation();
    void initTexAtlas();
    int ensureTextureTile(const std::string &relPath);
    void syncWheelFromArgb(uint32_t argb);
    uint32_t wheelArgb() const;
    void applyWheelColor(bool saveScene);
    void emitColorWheel(float cx, float cy, float rad, const Rect &valBar);
    void applyClockTimeToEnv(SceneNode *env, bool updateSkyColors);
    std::vector<std::string> listAnimationFiles() const;
    std::vector<std::string> listScriptFiles() const;
    void openAnimator(SceneNode *target);
    SceneNode *animOwner();
    static bool animatableNode(const SceneNode &n) { return n.canAnimate(); }
    AnimDoc *getAnimDoc(const std::string &relPath);
    void animApplyDoc(AnimDoc &doc, float t, const SceneNode *owner);
    void animApplyActive(float t);
    void animSaveActive();
    void animFocusTrack(const SceneNode &n);
    void animAddTrackForSelection();
    void animCaptureKey();
    void animDeleteKey();
    void buildAnimatorDock(const Rect &area);
    void computeLayout();
    void build3DScene();
    void drawGizmo2D();
    void build2DScene(const Rect &area);
    void renderLuaDrawOverlay(const Rect &area, bool applyClearColor);
    void buildProjectsTab(const Rect &area);
    void buildTopRibbon();
    void buildDocTabs();
    void buildRightDock();
    void buildBottomDock();
    void buildCodeEditor(const Rect &area);
    void buildModal();

    void startSim();
    void stopSim();
    void execCommand(const std::string &cmd);
    void syncFromLua();
    void appendOutput(const std::string &txt, uint32_t col);
    void saveActiveScript();
    void openScript(const std::string &relPath);
    SceneNode *selectedNode();

    bool projectPoint(Vec3f w, float &sx, float &sy) const;
    std::string raycastPart(float sx, float sy);
    void applyGizmoDrag(float dx, float dy);

    void pushBatch(bool scissor, Rect sc);
    void addHitBox(Rect r, std::function<void()> cb);
    void emitRect(float x, float y, float w, float h, uint32_t col);
    void emitRectOutline(float x, float y, float w, float h, float t, uint32_t col);
    void emitRoundRect(float x, float y, float w, float h, float rad, uint32_t col);
    void emitLine2D(float x0, float y0, float x1, float y1, float thick, uint32_t col);
    void emitCircle(float cx, float cy, float r, uint32_t col);
    void emitTriangle(float x1, float y1, float x2, float y2, float x3, float y3, uint32_t col);
    void emitCircleOutline(float cx, float cy, float r, float thick, uint32_t col);
    void emitText(const std::string &txt, float x, float y, float pxSize, uint32_t col, float maxW = 0.0f);
    void emitTextCentered(const std::string &txt, const Rect &r, float pxSize, uint32_t col);
    void addBtn(const Rect &r, const std::string &label, uint32_t bg, uint32_t fg, float pxSize, std::function<void()> cb);
};
