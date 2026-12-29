// SPDX-License-Identifier: MIT - Obsidian Core Studio, see LICENSE
#define STB_TRUETYPE_IMPLEMENTATION
#include "ai_guards.hpp"
#include "ai_prompt.hpp"
#include "studio_cull.hpp"
#include "studio_lang.hpp"
#include "studio_app.hpp"
#include "ai_examples.hpp"
#include "obsidian_core.h"
#include "third_party/stb_image.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

extern "C" {
void lc_editor_init(void);
void lc_editor_free(void);
void lc_editor_set_text(const char *utf8);
const char *lc_editor_get_text(void);
void lc_editor_insert(const char *utf8);
void lc_editor_newline(void);
void lc_editor_backspace(void);
void lc_editor_delete(void);
int lc_editor_line_count(void);
int lc_editor_cursor_line(void);
int lc_editor_cursor_col(void);
void lc_editor_set_cursor_line_col(int line, int col);
void lc_editor_move_cursor(int dx, int dy);
int lc_editor_get_line(int line, char *out, int cap);
int lc_editor_undo(void);
int lc_editor_redo(void);
int lc_editor_tokenize_line(int line, int *out_triplets, int max_triplets);
}

static void *g_obsidianProj = nullptr;

namespace Col {
static inline uint32_t bg()       { return StudioFont::rgba(14, 14, 14); }
static inline uint32_t panel()    { return StudioFont::rgba(22, 22, 22); }
static inline uint32_t header()   { return StudioFont::rgba(30, 30, 30); }
static inline uint32_t btn()      { return StudioFont::rgba(42, 42, 42); }
static inline uint32_t btnAct()   { return StudioFont::rgba(82, 82, 82); }
static inline uint32_t green()    { return StudioFont::rgba(72, 72, 72); }
static inline uint32_t red()      { return StudioFont::rgba(56, 56, 56); }
static inline uint32_t border()   { return StudioFont::rgba(66, 66, 66); }
static inline uint32_t text()     { return StudioFont::rgba(244, 244, 244); }
static inline uint32_t muted()    { return StudioFont::rgba(164, 164, 164); }
static inline uint32_t accent()   { return StudioFont::rgba(255, 255, 255); }
static inline uint32_t selRow()   { return StudioFont::rgba(64, 64, 64); }
static inline uint32_t argbToUi(uint32_t argb) {
    uint8_t a = (argb >> 24) & 0xFF, r = (argb >> 16) & 0xFF, g = (argb >> 8) & 0xFF, b = argb & 0xFF;
    return StudioFont::rgba(r, g, b, a);
}
} // namespace Col

static std::string fmtNum(float v) {
    char b[32];
    if (std::fabs(v - std::round(v)) < 0.01f) std::snprintf(b, sizeof(b), "%d", (int)std::lround(v));
    else std::snprintf(b, sizeof(b), "%.1f", v);
    return b;
}

static std::string fmtVec3(float x, float y, float z) {
    return fmtNum(x) + ", " + fmtNum(y) + ", " + fmtNum(z);
}

static bool parseVec3(const std::string &s, float &x, float &y, float &z) {
    float a = 0, b = 0, c = 0;
    std::string clean = s;
    for (char &ch : clean) if (ch == ',') ch = ' ';
    if (std::sscanf(clean.c_str(), "%f %f %f", &a, &b, &c) == 3) {
        x = a; y = b; z = c; return true;
    }
    return false;
}

static void mat4Mul(float *out, const float *a, const float *b) {
    float r[16];
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            r[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
    std::memcpy(out, r, sizeof(r));
}

void StudioApp::init(const std::string &rootDir, const std::string &initialProjName, bool is3D,
                     int fontFamily, int fontSize, int theme, int tabSpaces, bool lineNums, const std::string &customFont) {
    playerOnly = false;
    lc_editor_init();
    projectsRoot = rootDir;
    prefFontFamily = fontFamily;
    prefFontSize = fontSize;
    prefTheme = theme;
    prefTabSpaces = tabSpaces;
    prefLineNumbers = lineNums;
    prefCustomFontPath = customFont;

    applyFont(customFont, fontFamily);
    loadGraphics();
    loadAiSettings();
    openProject(initialProjName, is3D);
    showProjectsTab = true;
}

void StudioApp::initPlayer(const std::string &rootDir, const std::string &projName, bool is3D) {
    playerOnly = true;
    lc_editor_init();
    projectsRoot = rootDir;
    prefFontFamily = 0;
    prefFontSize = 14;
    prefTheme = 0;
    prefTabSpaces = 4;
    prefLineNumbers = false;
    prefCustomFontPath.clear();
    applyFont("", 0);
    loadGraphics();
    openProject(projName, is3D);
    showProjectsTab = false;
    activeScript.clear();
    startSim();
}

void StudioApp::onApkBuildResult(bool ok, const std::string &msg) {
    appendOutput(msg, ok ? Col::green() : Col::red());
}

void StudioApp::applyFont(const std::string &customPath, int family) {
    prefCustomFontPath = customPath;
    prefFontFamily = family;
    font.loadBestSystemOrCustom(customPath, family);
}

void StudioApp::initTexAtlas() {
    if (!texAtlasRgba.empty()) return;
    texAtlasRgba.assign((size_t)kTexAtlasSize * kTexAtlasSize * 4, 255);
    texAtlasPaths.assign(1, "__white__");
    texAtlasVersion++;
}

int StudioApp::ensureTextureTile(const std::string &relPath) {
    initTexAtlas();
    if (relPath.empty()) return 0;
    for (size_t i = 1; i < texAtlasPaths.size(); ++i) {
        if (texAtlasPaths[i] == relPath) return (int)i;
    }
    if (texAtlasPaths.size() >= 16 || currentProjectDir.empty()) return 0;
    std::string full = currentProjectDir + "/" + relPath;
    int w = 0, h = 0, comp = 0;
    unsigned char *pix = stbi_load(full.c_str(), &w, &h, &comp, 4);
    if (!pix || w <= 0 || h <= 0) {
        if (pix) stbi_image_free(pix);
        return 0;
    }
    int idx = (int)texAtlasPaths.size();
    texAtlasPaths.push_back(relPath);
    int tileX = (idx % 4) * 256;
    int tileY = (idx / 4) * 256;
    for (int py = 0; py < 256; ++py) {
        float sy = (float)std::clamp(py - 1, 0, 253) / 253.0f * (float)(h - 1);
        int y0 = (int)sy, y1 = std::min(h - 1, y0 + 1);
        float fy = sy - (float)y0;
        for (int px = 0; px < 256; ++px) {
            float sx = (float)std::clamp(px - 1, 0, 253) / 253.0f * (float)(w - 1);
            int x0 = (int)sx, x1 = std::min(w - 1, x0 + 1);
            float fx = sx - (float)x0;
            size_t dstOff = ((size_t)(tileY + py) * kTexAtlasSize + (size_t)(tileX + px)) * 4;
            for (int c = 0; c < 4; ++c) {
                float c00 = pix[(y0 * w + x0) * 4 + c];
                float c10 = pix[(y0 * w + x1) * 4 + c];
                float c01 = pix[(y1 * w + x0) * 4 + c];
                float c11 = pix[(y1 * w + x1) * 4 + c];
                float v = (c00 * (1.0f - fx) + c10 * fx) * (1.0f - fy) +
                          (c01 * (1.0f - fx) + c11 * fx) * fy;
                texAtlasRgba[dstOff + (size_t)c] = (uint8_t)std::clamp((int)std::lround(v), 0, 255);
            }
        }
    }
    stbi_image_free(pix);
    texAtlasVersion++;
    return idx;
}

void StudioApp::applyNodeTexture(const std::string &nodeId, const std::string &relPath) {
    if (auto *n = scene.findById(nodeId)) {
        // The Environment node accepts a panorama instead of a surface texture.
        if (n->className == "Environment") {
            n->skyTexture = relPath;
            loadSkyTexture(relPath);
            scene.saveToFile(currentProjectDir + "/scene.json");
            return;
        }
        n->texturePath = relPath;
        if (!relPath.empty()) ensureTextureTile(relPath);
        scene.saveToFile(currentProjectDir + "/scene.json");
        appendOutput("Texture applied to " + n->name, Col::muted());
    }
}

// Loads an equirectangular panorama and resamples it to 1024x512 RGBA for the GPU.
bool StudioApp::loadSkyTexture(const std::string &relPath) {
    skyLoadedPath = relPath;
    skyRgba.clear();
    skyW = 0;
    skyH = 0;
    skyVersion++;
    if (relPath.empty() || currentProjectDir.empty()) return false;
    std::string full = currentProjectDir + "/" + relPath;
    int w = 0, h = 0, comp = 0;
    unsigned char *pix = stbi_load(full.c_str(), &w, &h, &comp, 4);
    if (!pix || w <= 0 || h <= 0) {
        if (pix) stbi_image_free(pix);
        appendOutput("Sky texture could not be decoded: " + relPath, Col::red());
        return false;
    }
    const int tw = 1024, th = 512;
    skyRgba.assign((size_t)tw * (size_t)th * 4, 0);
    for (int py = 0; py < th; ++py) {
        float sy = ((float)py + 0.5f) / (float)th * (float)(h - 1);
        int y0 = (int)sy;
        int y1 = std::min(h - 1, y0 + 1);
        float fy = sy - (float)y0;
        for (int px = 0; px < tw; ++px) {
            float sx = ((float)px + 0.5f) / (float)tw * (float)(w - 1);
            int x0 = (int)sx;
            int x1 = std::min(w - 1, x0 + 1);
            float fx = sx - (float)x0;
            size_t dst = ((size_t)py * (size_t)tw + (size_t)px) * 4;
            for (int c = 0; c < 4; ++c) {
                float v00 = pix[((size_t)y0 * (size_t)w + (size_t)x0) * 4 + (size_t)c];
                float v10 = pix[((size_t)y0 * (size_t)w + (size_t)x1) * 4 + (size_t)c];
                float v01 = pix[((size_t)y1 * (size_t)w + (size_t)x0) * 4 + (size_t)c];
                float v11 = pix[((size_t)y1 * (size_t)w + (size_t)x1) * 4 + (size_t)c];
                float v = (v00 * (1.0f - fx) + v10 * fx) * (1.0f - fy) +
                          (v01 * (1.0f - fx) + v11 * fx) * fy;
                skyRgba[dst + (size_t)c] = (uint8_t)std::clamp((int)std::lround(v), 0, 255);
            }
        }
    }
    stbi_image_free(pix);
    skyW = tw;
    skyH = th;
    skyVersion++;
    appendOutput("Sky texture loaded: " + relPath, Col::muted());
    return true;
}

// Builds the screen-space sky: either the 6-vertex colour gradient or a panorama grid
// whose UVs come from the view ray of every grid vertex (true equirectangular mapping,
// so the image pans correctly while orbiting the camera).
void StudioApp::applyGraphicsPreset(int preset) {
    gfx.preset = preset;
    switch (preset) {
        case 0:  // performance
            gfx.shadowMode = 1; gfx.shadowStrength = 0.8f; gfx.meshDetail = 0;
            gfx.cullDistance = 45.0f; gfx.skyDetail = 0; gfx.gridInGame = false;
            break;
        case 1:  // balanced
            gfx.shadowMode = 1; gfx.shadowStrength = 1.0f; gfx.meshDetail = 1;
            gfx.cullDistance = 0.0f; gfx.skyDetail = 1; gfx.gridInGame = true;
            break;
        case 2:  // quality
            gfx.shadowMode = 2; gfx.shadowStrength = 1.0f; gfx.meshDetail = 2;
            gfx.cullDistance = 0.0f; gfx.skyDetail = 2; gfx.gridInGame = true;
            break;
        default:
            break;
    }
    saveGraphics();
}

void StudioApp::loadGraphics() {
    gfx = GraphicsSettings();
    std::ifstream in(projectsRoot + "/graphics.json");
    if (in) {
        std::stringstream ss;
        ss << in.rdbuf();
        JsonVal j = MiniJson::parse(ss.str());
        if (j.type == JsonVal::J_OBJ) {
            gfx.preset = std::clamp((int)j.d("preset", gfx.preset), 0, 3);
            gfx.shadowMode = std::clamp((int)j.d("shadowMode", gfx.shadowMode), 0, 2);
            gfx.shadowStrength = std::clamp((float)j.d("shadowStrength", gfx.shadowStrength), 0.0f, 1.0f);
            gfx.meshDetail = std::clamp((int)j.d("meshDetail", gfx.meshDetail), 0, 2);
            gfx.cullDistance = std::max(0.0f, (float)j.d("cullDistance", gfx.cullDistance));
            gfx.skyDetail = std::clamp((int)j.d("skyDetail", gfx.skyDetail), 0, 2);
            if (j.get("gridInGame")) gfx.gridInGame = j.bl("gridInGame", gfx.gridInGame);
            if (j.get("showGrid")) showGrid = j.bl("showGrid", showGrid);
            if (j.get("showFps")) gfx.showFps = j.bl("showFps", gfx.showFps);
            if (j.get("showConsole")) gfx.showConsole = j.bl("showConsole", gfx.showConsole);
        }
    }
    StudioScene::meshDetailScale = gfx.meshDetail == 0 ? 0.5f : (gfx.meshDetail == 2 ? 1.5f : 1.0f);
}

void StudioApp::saveGraphics() {
    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "{\n  \"preset\": %d,\n  \"shadowMode\": %d,\n  \"shadowStrength\": %.2f,\n"
                  "  \"meshDetail\": %d,\n  \"cullDistance\": %.1f,\n  \"skyDetail\": %d,\n"
                  "  \"gridInGame\": %s,\n  \"showGrid\": %s,\n  \"showFps\": %s,\n  \"showConsole\": %s\n}\n",
                  gfx.preset, gfx.shadowMode, gfx.shadowStrength, gfx.meshDetail,
                  gfx.cullDistance, gfx.skyDetail, gfx.gridInGame ? "true" : "false",
                  showGrid ? "true" : "false",
                  gfx.showFps ? "true" : "false", gfx.showConsole ? "true" : "false");
    std::ofstream out(projectsRoot + "/graphics.json", std::ios::trunc);
    if (out) out << buf;
    StudioScene::meshDetailScale = gfx.meshDetail == 0 ? 0.5f : (gfx.meshDetail == 2 ? 1.5f : 1.0f);
}

// Per-project settings live in <project>/project.json so the choice travels with the game.
void StudioApp::loadProjectSettings() {
    scriptLang = StudioLang::OBSIDRONIUM;
    if (currentProjectDir.empty()) return;
    std::ifstream in(currentProjectDir + "/project.json");
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    JsonVal j = MiniJson::parse(ss.str());
    if (j.type != JsonVal::J_OBJ) return;
    std::string lang = j.s("language", "");
    if (lang == "lua" || lang == "Lua") scriptLang = StudioLang::LUA;
    else if (lang == "obsidronium" || lang == "Obsidronium") scriptLang = StudioLang::OBSIDRONIUM;
    else scriptLang = std::clamp((int)j.d("language", 0), 0, 1);
}

void StudioApp::saveProjectSettings() {
    if (currentProjectDir.empty()) return;
    char buf[256];
    std::snprintf(buf, sizeof(buf), "{\n  \"language\": \"%s\"\n}\n",
                  scriptLang == StudioLang::LUA ? "lua" : "obsidronium");
    std::ofstream out(currentProjectDir + "/project.json", std::ios::trunc);
    if (out) out << buf;
}

// Non-blocking advice printed when a game starts: variables that look shared but are not.
void StudioApp::reportScriptNotes() {
    if (currentProjectDir.empty()) return;
    int printed = 0;
    for (const auto &rel : listScriptFiles()) {
        std::ifstream in(currentProjectDir + "/" + rel, std::ios::binary);
        if (!in) continue;
        std::stringstream ss;
        ss << in.rdbuf();
        for (const auto &is : StudioLang::fileLocalIssues(ss.str())) {
            if (printed >= 4) return;
            appendOutput(rel + ": line " + std::to_string(is.line) + ": " + is.text, Col::muted());
            ++printed;
        }
    }
    if (printed > 0) {
        appendOutput("Tip: modules share plain globals only - see scripts/camera.obs in a new project.",
                     Col::muted());
    }
}

void StudioApp::buildSkyGeometry(const Rect &vp) {
    skyVerts.clear();
    const SceneNode *env = scene.environment();
    std::string texPath = env ? env->skyTexture : std::string();
    float rot = env ? env->skyTextureRotation : 0.0f;
    const float atlasUv = 1.5f / (float)StudioFont::kAtlasSize;
    if (!texPath.empty() && skyLoadedPath != texPath) loadSkyTexture(texPath);
    skyTextureActive = !texPath.empty() && skyW > 0 && !skyRgba.empty();

    if (!skyTextureActive) {
        uint32_t cTop = StudioFont::rgba((uint8_t)(std::clamp(skyTop[0], 0.0f, 1.0f) * 255.0f),
                                        (uint8_t)(std::clamp(skyTop[1], 0.0f, 1.0f) * 255.0f),
                                        (uint8_t)(std::clamp(skyTop[2], 0.0f, 1.0f) * 255.0f));
        uint32_t cBot = StudioFont::rgba((uint8_t)(std::clamp(skyBot[0], 0.0f, 1.0f) * 255.0f),
                                        (uint8_t)(std::clamp(skyBot[1], 0.0f, 1.0f) * 255.0f),
                                        (uint8_t)(std::clamp(skyBot[2], 0.0f, 1.0f) * 255.0f));
        skyVerts.push_back({vp.x, vp.y, atlasUv, atlasUv, cTop});
        skyVerts.push_back({vp.x + vp.w, vp.y, atlasUv, atlasUv, cTop});
        skyVerts.push_back({vp.x + vp.w, vp.y + vp.h, atlasUv, atlasUv, cBot});
        skyVerts.push_back({vp.x, vp.y, atlasUv, atlasUv, cTop});
        skyVerts.push_back({vp.x + vp.w, vp.y + vp.h, atlasUv, atlasUv, cBot});
        skyVerts.push_back({vp.x, vp.y + vp.h, atlasUv, atlasUv, cBot});
        return;
    }

    int NX = 32, NY = 16;
    if (gfx.skyDetail == 0) { NX = 12; NY = 6; }
    else if (gfx.skyDetail >= 2) { NX = 48; NY = 24; }
    const uint32_t white = StudioFont::rgba(255, 255, 255, 255);
    float cx = vp.x + vp.w * 0.5f, cy = vp.y + vp.h * 0.5f;
    float focal = std::max(1.0f, focalLen);
    auto dirAt = [&](float sx, float sy, float &u, float &v) {
        float nx = (sx - cx) / focal;
        float ny = (cy - sy) / focal;
        Vec3f d = norm3(fwd + right * nx + up * ny);
        u = 0.5f + std::atan2(d.x, d.z) / 6.2831853f + rot / 360.0f;
        v = 0.5f + std::asin(std::clamp(d.y, -1.0f, 1.0f)) / 3.14159265f;
        v = 1.0f - v;   // v=0 is the top row of the panorama (zenith)
    };
    for (int j = 0; j < NY; ++j) {
        float y0 = vp.y + vp.h * (float)j / (float)NY;
        float y1 = vp.y + vp.h * (float)(j + 1) / (float)NY;
        for (int i = 0; i < NX; ++i) {
            float x0 = vp.x + vp.w * (float)i / (float)NX;
            float x1 = vp.x + vp.w * (float)(i + 1) / (float)NX;
            float ua, va, ub, vb, uc, vc, ud, vd;
            dirAt(x0, y0, ua, va);
            dirAt(x1, y0, ub, vb);
            dirAt(x1, y1, uc, vc);
            dirAt(x0, y1, ud, vd);
            // Keep U continuous inside a quad so the seam does not streak.
            if (ub - ua > 0.5f) ub -= 1.0f; else if (ub - ua < -0.5f) ub += 1.0f;
            if (uc - ua > 0.5f) uc -= 1.0f; else if (uc - ua < -0.5f) uc += 1.0f;
            if (ud - ua > 0.5f) ud -= 1.0f; else if (ud - ua < -0.5f) ud += 1.0f;
            skyVerts.push_back({x0, y0, ua, va, white});
            skyVerts.push_back({x1, y0, ub, vb, white});
            skyVerts.push_back({x1, y1, uc, vc, white});
            skyVerts.push_back({x0, y0, ua, va, white});
            skyVerts.push_back({x1, y1, uc, vc, white});
            skyVerts.push_back({x0, y1, ud, vd, white});
        }
    }
}

// Records a keyframe for `n` at the playhead. This is what makes "scrub to 1.14s, drag
// the part, scrub back to 0" behave like a real animation editor.
void StudioApp::animSetTime(float t) {
    animPlaying = false;
    animTime = std::max(0.0f, activeAnim.snap(t));
    animApplyActive(animTime);
}

// Moving a part that has no track yet must not make t=0 jump to the new pose:
// snapshot the pose the part had before the edit as the key at 0.
void StudioApp::animPrimeTrack(SceneNode &n) {
    if (!showAnimator || activeAnimFile.empty() || !animAutoKey) return;
    if (!n.canAnimate()) return;
    if (activeAnim.findTrack(n.id)) return;
    AnimTrack &tr = activeAnim.ensureTrack(n);
    tr.upsert(AnimTrack::capture(n, 0.0f));
    animTrackIdx = std::max(0, activeAnim.trackIndex(n.id));
}

void StudioApp::animAutoKeyFor(SceneNode &n) {
    if (!showAnimator || activeAnimFile.empty() || !animAutoKey) return;
    if (!n.canAnimate()) return;
    float t = activeAnim.snap(animTime);
    AnimTrack &tr = activeAnim.ensureTrack(n);
    tr.upsert(AnimTrack::capture(n, t));
    animTrackIdx = std::max(0, activeAnim.trackIndex(n.id));
    // Dragging fires this on every touch move; the file is flushed from step() instead of
    // hitting the disk dozens of times per second.
    animAutoKeyDirty = true;
}

GltfModelAsset *StudioApp::getOrLoadGltf(const std::string &relPath) {
    if (relPath.empty() || currentProjectDir.empty()) return nullptr;
    std::string full = currentProjectDir + "/" + relPath;
    auto it = gltfCache.find(full);
    if (it != gltfCache.end()) return it->second.loaded ? &it->second : nullptr;
    GltfModelAsset asset;
    bool ok = GltfModelAsset::load(full, currentProjectDir, asset);
    auto &slot = gltfCache[full];
    if (ok) {
        slot = std::move(asset);
        return &slot;
    }
    slot.loaded = false;
    return nullptr;
}

void StudioApp::applyNodeModel(const std::string &nodeId, const std::string &relPath) {
    if (relPath.empty()) return;
    std::string full = currentProjectDir + "/" + relPath;
    gltfCache.erase(full);
    SceneNode *n = nodeId.empty() ? nullptr : scene.findById(nodeId);
    if (!n) {
        SceneNode *parent = scene.findService("World3D");
        if (!parent) return;
        std::string baseName = relPath;
        if (auto sl = baseName.find_last_of('/'); sl != std::string::npos) baseName = baseName.substr(sl + 1);
        if (auto dot = baseName.find_last_of('.'); dot != std::string::npos) baseName = baseName.substr(0, dot);
        n = scene.createNode(parent, "GltfModel", baseName);
        if (!n) return;
        n->posX = camTargetX; n->posY = 1.8f; n->posZ = camTargetZ;
        n->sizeX = 3.2f; n->sizeY = 3.2f; n->sizeZ = 3.2f;
        n->argbColor = 0xFFFFFFFF;
        selectedId = n->id;
    }
    n->className = "GltfModel";
    n->modelPath = relPath;
    n->modelAnimIndex = 0;
    GltfModelAsset *gm = getOrLoadGltf(relPath);
    if (gm && !gm->animations.empty()) {
        n->animAutoPlay = true;
        n->animLoop = true;
    }
    scene.saveToFile(currentProjectDir + "/scene.json");
    appendOutput(gm ? ("Loaded glTF: " + relPath + " (" + std::to_string(gm->animations.size()) + " anims)")
                    : ("Failed to parse glTF: " + relPath),
                 gm ? Col::text() : Col::muted());
}

void StudioApp::syncOrientation() {
    if (playerOnly) {
        if (lastRequestedOrientation != 0) {
            lastRequestedOrientation = 0;
            if (callbacks.setOrientationPortrait) callbacks.setOrientationPortrait(false);
        }
        return;
    }
    bool wantPortrait = (!showProjectsTab && !activeScript.empty()) ? editorPortrait : false;
    int code = wantPortrait ? 1 : 0;
    if (code != lastRequestedOrientation) {
        lastRequestedOrientation = code;
        if (callbacks.setOrientationPortrait) callbacks.setOrientationPortrait(wantPortrait);
    }
}

void StudioApp::openProject(const std::string &projName, bool is3D) {
    stopSim();
    saveActiveScript();
    if (animAutoKeyDirty) {
        animAutoKeyDirty = false;
        animSaveActive();
    }
    // Export sheet defaults follow the project that is open.
    exportSettings = ExportSettings{};
    exportSettingsInit = false;
    skyLoadedPath.clear();
    skyRgba.clear();
    skyW = skyH = 0;
    skyVersion++;
    skyVerts.clear();
    gamePointers.clear();
    openScripts.clear();
    activeScript.clear();
    showProjectsTab = false;
    activeRibbon = RibbonTab::HOME;
    currentProjectName = projName;
    currentProjectDir = projectsRoot + "/" + projName;
    loadProjectSettings();
    currentIs3D = is3D;
    selectedId.clear();
    multiSelectMode = false;
    multiSelectedIds.clear();
    outputLines.clear();
    editorScrollY = 0;
    explorerScrollY = 0;
    propsScrollY = 0;
    animPlaying = false;
    animTime = 0.0f;
    animBoneNodeIdx = 0;
    gltfLiveAnimTime = 0.0f;
    showAnimator = false;
    activeAnimFile.clear();
    animTargetNodeId.clear();
    activeAnim = AnimDoc{};
    animTrackIdx = 0;
    animDocCache.clear();
    lastAutoScrollSelection.clear();
    gltfCache.clear();
    texAtlasRgba.clear();
    texAtlasPaths.clear();
    initTexAtlas();

    if (is3D) {
        scene = StudioScene::loadOrCreate(currentProjectDir);
        if (scene.ensureEnvironment()) scene.saveToFile(currentProjectDir + "/scene.json");
        if (auto *ws = scene.findService("World3D")) {
            if (!ws->children.empty()) selectedId = ws->children[0].id;
        }
        camTargetX = 0; camTargetY = 1.5f; camTargetZ = -3.0f;
        camYaw = 0.36f; camPitch = 0.34f; camDist = 28.0f;
        appendOutput("Loaded 3D project: " + projName, Col::muted());
    } else {
        scene = StudioScene();
        std::string entry = "main.obs";
        {
            std::ifstream tf(currentProjectDir + "/main.obs");
            if (!tf.good()) {
                std::ifstream lf(currentProjectDir + "/main.lua");
                if (lf.good()) entry = "main.lua";
            }
        }
        openScript(entry);
        appendOutput("Loaded 2D Obsidronium project: " + projName, Col::muted());
    }
    syncOrientation();
    recoverAfterCrash();
}

// Called after a project is opened: if the previous session died during Play, put the
// files the AI touched back and report the crash log written by the signal handler.
void StudioApp::recoverAfterCrash() {
    if (playerOnly || currentProjectDir.empty()) return;
    std::string lock = currentProjectDir + "/.play_lock";
    {
        std::ifstream lockFile(lock);
        if (lockFile) {
            lockFile.close();
            std::remove(lock.c_str());
            int restored = restoreAiBackups(false);
            appendOutput("The previous Play session ended unexpectedly.", Col::red());
            if (restored > 0)
                appendOutput("Rolled the AI changes back (" + std::to_string(restored) +
                                 " file(s)) so the project starts again.", Col::green());
            else
                appendOutput("Check the scripts by hand - no AI backup was found.", Col::muted());
        }
    }
    std::string crashLog = projectsRoot + "/crash.log";
    std::ifstream log(crashLog);
    if (log) {
        std::string line, all;
        while (std::getline(log, line) && all.size() < 600) all += line + "\n";
        log.close();
        std::remove(crashLog.c_str());
        if (!all.empty()) appendOutput("Crash log: " + all, Col::red());
    }
}

void StudioApp::dispose() {
    stopSim();
    saveActiveScript();
    lc_editor_free();
}

void StudioApp::appendOutput(const std::string &txt, uint32_t col) {
    std::istringstream ss(txt);
    std::string line;
    while (std::getline(ss, line)) {
        if (line.empty()) continue;
        outputLines.push_back({line, col});
        if (outputLines.size() > 200) outputLines.erase(outputLines.begin());
    }
    outputScrollY = 1e9f;
}

SceneNode *StudioApp::selectedNode() {
    return selectedId.empty() ? nullptr : scene.findById(selectedId);
}

void StudioApp::openScript(const std::string &relPath) {
    if (relPath.empty()) return;
    saveActiveScript();
    showProjectsTab = false;
    if (std::find(openScripts.begin(), openScripts.end(), relPath) == openScripts.end()) {
        openScripts.push_back(relPath);
    }
    activeScript = relPath;
    std::string full = currentProjectDir + "/" + relPath;
    std::ifstream f(full, std::ios::binary);
    std::string content;
    if (f) {
        std::ostringstream ss; ss << f.rdbuf(); content = ss.str();
    } else {
        content = "-- " + relPath + "\nprint(\"Hello from " + relPath + "\")\n";
        std::ofstream out(full, std::ios::binary | std::ios::trunc);
        if (out) out << content;
    }
    lc_editor_set_text(content.c_str());
    editorScrollY = 0;
    editorStatus.clear();
    syncOrientation();
}

void StudioApp::saveActiveScript() {
    if (activeScript.empty() || currentProjectDir.empty()) return;
    std::string full = currentProjectDir + "/" + activeScript;
    const char *txt = lc_editor_get_text();
    if (!txt) return;
    std::ofstream out(full, std::ios::binary | std::ios::trunc);
    if (out) out << txt;
}

void StudioApp::startSim() {
    saveActiveScript();
    if (runningLua) stopSim();
    // A syntax error inside any script would be fed straight to the native JIT: refuse
    // to start instead of risking a hard fault inside compiled code.
    std::string scriptErr;
    if (!validateScripts(scriptErr)) {
        appendOutput("Play cancelled - " + scriptErr, Col::red());
        if (!playerOnly) {
            appendOutput("Fix that file, or use AI then Undo AI to go back one step.", Col::muted());
            aiStatus = scriptErr;
            modal = ModalKind::AI;
        }
        return;
    }
    if (!playerOnly) reportScriptNotes();
    if (!playerOnly && !currentProjectDir.empty()) {
        std::ofstream lock(currentProjectDir + "/.play_lock", std::ios::trunc);
        lock << "play";
    }
    obsidianSetBreadcrumb("play");
    if (currentIs3D) {
        scene.saveToFile(currentProjectDir + "/scene.json");
        prePlaySceneJson = scene.toJson();
    }
    char *err = nullptr;
    g_obsidianProj = obsidian_project_open(currentProjectDir.c_str(), &err);
    if (!g_obsidianProj) {
        appendOutput(std::string("Runtime error: ") + (err ? err : "failed"), Col::red());
        if (err) obsidian_free(err);
        return;
    }
    if (err) obsidian_free(err);
    gamePointers.clear();
    runningLua = true;
    showProjectsTab = false;
    activeScript.clear();
    last2DFrameJson.clear();
    last2DFrameVal = JsonVal();
    syncOrientation();
    computeLayout();
    obsidian_project_set_viewport(g_obsidianProj, (int)std::max(64.0f, rViewport.w), (int)std::max(64.0f, rViewport.h));
    appendOutput(currentIs3D ? "3D Scene running (Obsidian Core)." : "2D Canvas running (Obsidronium).", Col::green());
}

void StudioApp::stopSim() {
    if (!playerOnly && !currentProjectDir.empty())
        std::remove((currentProjectDir + "/.play_lock").c_str());
    if (g_obsidianProj) {
        obsidian_project_close(g_obsidianProj);
        g_obsidianProj = nullptr;
    }
    bool wasRun = runningLua;
    gamePointers.clear();
    runningLua = false;
    if (currentIs3D) {
        last2DFrameJson.clear();
        last2DFrameVal = JsonVal();
        if (!prePlaySceneJson.empty()) {
            JsonVal j = MiniJson::parse(prePlaySceneJson);
            if (j.type == JsonVal::J_OBJ && j.get("root")) {
                std::ofstream out(currentProjectDir + "/scene.json", std::ios::binary | std::ios::trunc);
                if (out) out << prePlaySceneJson;
                scene = StudioScene::loadOrCreate(currentProjectDir);
                if (currentIs3D && scene.ensureEnvironment())
                    scene.saveToFile(currentProjectDir + "/scene.json");
            }
            prePlaySceneJson.clear();
        }
    }
    syncOrientation();
    computeLayout();
    if (wasRun) appendOutput("Stopped.", Col::muted());
}

void StudioApp::syncFromLua() {
    if (!g_obsidianProj || !currentIs3D) return;
    char *raw = obsidian_project_exec(g_obsidianProj, "return sdk and sdk.sync() or nil");
    if (!raw) return;
    JsonVal res = MiniJson::parse(raw);
    obsidian_free(raw);
    std::string out = res.s("output");
    if (!out.empty()) appendOutput(out, Col::text());
    std::string err = res.s("error");
    if (!err.empty()) appendOutput(err, Col::red());
    std::string val = res.s("result");
    if (val.empty() || val[0] != '[') return;
    JsonVal arr = MiniJson::parse(val);
    if (arr.type != JsonVal::J_ARR) return;
    for (const auto &it : arr.arr) {
        std::string id = it.s("id");
        if (auto *n = scene.findById(id)) {
            n->posX = (float)it.d("px", n->posX);
            n->posY = (float)it.d("py", n->posY);
            n->posZ = (float)it.d("pz", n->posZ);
            n->sizeX = (float)it.d("sx", n->sizeX);
            n->sizeY = (float)it.d("sy", n->sizeY);
            n->sizeZ = (float)it.d("sz", n->sizeZ);
            n->rotX = (float)it.d("rx", n->rotX);
            n->rotY = (float)it.d("ry", n->rotY);
            n->rotZ = (float)it.d("rz", n->rotZ);
            if (it.get("color")) n->argbColor = (uint32_t)(int64_t)it.d("color", (double)(int32_t)n->argbColor);
        }
    }
}

void StudioApp::execCommand(const std::string &cmd) {
    if (cmd.empty()) return;
    appendOutput("> " + cmd, Col::accent());
    if (!g_obsidianProj) {
        char *err = nullptr;
        g_obsidianProj = obsidian_project_open(currentProjectDir.c_str(), &err);
        if (!g_obsidianProj) {
            appendOutput(err ? err : "failed to open Obsidronium runtime", Col::red());
            if (err) obsidian_free(err);
            return;
        }
        if (err) obsidian_free(err);
    }
    char *raw = obsidian_project_exec(g_obsidianProj, cmd.c_str());
    if (!raw) return;
    JsonVal res = MiniJson::parse(raw);
    obsidian_free(raw);
    std::string out = res.s("output");
    if (!out.empty()) appendOutput(out, Col::text());
    std::string val = res.s("result");
    if (!val.empty() && val != "nil") appendOutput("= " + val, Col::green());
    std::string err = res.s("error");
    if (!err.empty()) appendOutput(err, Col::red());
    syncFromLua();
}

void StudioApp::step(float dt) {
    gltfLiveAnimTime += dt;
    gameTime += dt;
    ++fpsFrameCount;
    fpsAccum += dt;
    if (fpsAccum >= 0.25f) {
        fpsValue = (float)fpsFrameCount / fpsAccum;
        fpsFrameCount = 0;
        fpsAccum = 0.0f;
    }
    animAutoKeySaveTimer += dt;
    if (animAutoKeyDirty && animAutoKeySaveTimer > 0.3f) {
        animAutoKeyDirty = false;
        animAutoKeySaveTimer = 0.0f;
        animSaveActive();
    }
    if (runningLua && g_obsidianProj) {
        obsidianSetBreadcrumb("play_frame");
        obsidian_project_set_viewport(g_obsidianProj, (int)std::max(64.0f, rViewport.w), (int)std::max(64.0f, rViewport.h));
        char *raw = obsidian_project_step(g_obsidianProj, dt);
        if (raw) {
            last2DFrameJson = raw;
            JsonVal res = MiniJson::parse(raw);
            obsidian_free(raw);
            std::string out = res.s("output");
            if (!out.empty()) {
                appendOutput(out, Col::text());
                pushGameConsole(out, false);
            }
            std::string err = res.s("error");
            if (!err.empty()) {
                appendOutput(err, Col::red());
                pushGameConsole(err, true);
                stopSim();
                return;
            }
            last2DFrameVal = std::move(res);
            if (currentIs3D) syncFromLua();
        }
    } else if (!runningLua && animPlaying) {
        SceneNode *target = animOwner();
        if (target && target->className == "GltfModel" && !target->modelPath.empty()) {
            if (GltfModelAsset *gm = getOrLoadGltf(target->modelPath);
                gm && target->modelAnimIndex >= 0 && target->modelAnimIndex < (int)gm->animations.size()) {
                animTime += dt;
                float dur = std::max(0.1f, gm->animations[(size_t)target->modelAnimIndex].duration);
                if (animTime >= dur) {
                    if (target->animLoop) animTime = std::fmod(animTime, dur);
                    else { animTime = dur; animPlaying = false; }
                }
            } else {
                animPlaying = false;
            }
        } else if (!activeAnim.empty()) {
            animTime += dt;
            float dur = std::max(0.1f, activeAnim.duration());
            if (animTime >= dur) {
                if (activeAnim.loop) animTime = std::fmod(animTime, dur);
                else { animTime = dur; animPlaying = false; }
            }
        }
        if (animPlaying) animApplyActive(animTime);
    }

    // Live clip playback: every instance that owns a clip with animAutoPlay runs it
    // (editor preview, Play mode and exported games). Disabled while the animation
    // editor is open so the timeline scrub stays authoritative.
    if (!showAnimator && (runningLua || playerOnly)) {
        std::vector<std::string> played;
        std::function<void(SceneNode &)> walk = [&](SceneNode &node) {
            if (node.canAnimate() && node.animAutoPlay && !node.animPath.empty()) {
                if (std::find(played.begin(), played.end(), node.animPath) == played.end()) {
                    played.push_back(node.animPath);
                    if (AnimDoc *doc = getAnimDoc(node.animPath)) animApplyDoc(*doc, gltfLiveAnimTime, &node);
                }
            }
            for (auto &c : node.children) walk(c);
        };
        walk(scene.root);
    }
}

// =========================================================================
// Layout (responsive in both Portrait & Landscape!)
// =========================================================================
Rect StudioApp::closePlayBtnRect() const {
    if (playerOnly) return {0, 0, 0, 0};
    float sz = std::round(32.0f * density);
    float pad = std::round(10.0f * density);
    return {std::max(pad, width - sz - pad), pad, sz, sz};
}

void StudioApp::computeLayout() {
    if (playerOnly || (runningLua && !showProjectsTab && activeScript.empty()) || (!showProjectsTab && !activeScript.empty())) {
        rTopTabs = rRibbon = rDocTabs = rRightDock = rExplorer = rProperties = rBottomDock = rOutLog = rCmdBar = {0, 0, 0, 0};
        rViewport = {0, 0, width, height};
        return;
    }
    bool landscape = width > height;
    float topTabsH = std::round(22.0f * density);
    float ribbonH  = std::round(32.0f * density);
    float docTabsH = std::round(20.0f * density);
    float rightW   = (!showProjectsTab && (showExplorer || showProperties))
        ? std::min(std::round(146.0f * density), std::round(width * (landscape ? 0.24f : 0.36f)))
        : 0.0f;
    float botH     = (showAnimator && !showProjectsTab && activeScript.empty())
        ? std::min(std::round(148.0f * density), std::round(height * (landscape ? 0.38f : 0.28f)))
        : (showOutput
            ? std::min(std::round(64.0f * density), std::round(height * (landscape ? 0.22f : 0.16f)))
            : std::round(22.0f * density));

    rTopTabs    = {0, 0, width, topTabsH};
    rRibbon     = {0, topTabsH, width, ribbonH};
    float midTop = topTabsH + ribbonH;
    float midH   = std::max(60.0f, height - midTop - botH);
    float leftW  = std::max(100.0f, width - rightW);

    rDocTabs    = {0, midTop, leftW, docTabsH};
    rViewport   = {0, midTop + docTabsH, leftW, std::max(50.0f, midH - docTabsH)};
    rRightDock  = {leftW, midTop, rightW, midH};

    if (rightW > 1.0f && showExplorer && showProperties) {
        float expH = std::round(midH * 0.48f);
        rExplorer   = {leftW, midTop, rightW, expH};
        rProperties = {leftW, midTop + expH, rightW, midH - expH};
    } else if (rightW > 1.0f && showExplorer) {
        rExplorer   = rRightDock;
        rProperties = {0, 0, 0, 0};
    } else if (rightW > 1.0f && showProperties) {
        rExplorer   = {0, 0, 0, 0};
        rProperties = rRightDock;
    } else {
        rExplorer = rProperties = {0, 0, 0, 0};
    }

    rBottomDock = {0, height - botH, width, botH};
    float cmdH = std::round(22.0f * density);
    float hdrH = std::round(14.0f * density);
    if (showAnimator && !showProjectsTab && activeScript.empty()) {
        rOutLog = {0, 0, 0, 0};
        rCmdBar = {0, 0, 0, 0};
    } else if (showOutput) {
        rOutLog = {0, rBottomDock.y + hdrH, width, std::max(8.0f, botH - hdrH - cmdH)};
        rCmdBar = {0, height - cmdH, width, cmdH};
    } else {
        rOutLog = {0, 0, 0, 0};
        rCmdBar = rBottomDock;
    }
}

void StudioApp::pushBatch(bool scissor, Rect sc) {
    if (uiBatches.size() < uiBatchSpare.size()) {
        DrawBatch &b = uiBatchSpare[uiBatches.size()];
        b.verts.clear();
        b.hasScissor = scissor;
        b.scissor = sc;
        uiBatches.push_back(std::move(b));
    } else {
        DrawBatch b;
        b.hasScissor = scissor;
        b.scissor = sc;
        uiBatches.push_back(std::move(b));
    }
    hasClipRect = scissor;
    currentClipRect = sc;
}

void StudioApp::addHitBox(Rect r, std::function<void()> cb) {
    if (hasClipRect) {
        float x0 = std::max(r.x, currentClipRect.x);
        float y0 = std::max(r.y, currentClipRect.y);
        float x1 = std::min(r.x + r.w, currentClipRect.x + currentClipRect.w);
        float y1 = std::min(r.y + r.h, currentClipRect.y + currentClipRect.h);
        if (x1 <= x0 || y1 <= y0) return;
        r = {x0, y0, x1 - x0, y1 - y0};
    }
    hitBoxes.push_back({r, std::move(cb)});
}

void StudioApp::emitRect(float x, float y, float w, float h, uint32_t col) {
    if (w <= 0 || h <= 0) return;
    if (uiBatches.empty()) pushBatch(false, {});
    auto &v = uiBatches.back().verts;
    float u = 1.5f / StudioFont::kAtlasSize;
    UiVertex a{x, y, u, u, col}, b{x + w, y, u, u, col}, c{x + w, y + h, u, u, col}, d{x, y + h, u, u, col};
    v.push_back(a); v.push_back(b); v.push_back(c);
    v.push_back(a); v.push_back(c); v.push_back(d);
}

void StudioApp::emitTriangle(float x1, float y1, float x2, float y2, float x3, float y3, uint32_t col) {
    if (uiBatches.empty()) pushBatch(false, {});
    auto &v = uiBatches.back().verts;
    float u = 1.5f / StudioFont::kAtlasSize;
    v.push_back({x1, y1, u, u, col});
    v.push_back({x2, y2, u, u, col});
    v.push_back({x3, y3, u, u, col});
}

void StudioApp::emitRectOutline(float x, float y, float w, float h, float t, uint32_t col) {
    emitRect(x, y, w, t, col);
    emitRect(x, y + h - t, w, t, col);
    emitRect(x, y, t, h, col);
    emitRect(x + w - t, y, t, h, col);
}

void StudioApp::emitRoundRect(float x, float y, float w, float h, float rad, uint32_t col) {
    if (w <= 0 || h <= 0) return;
    float r = std::max(0.0f, std::min(rad, std::min(w, h) * 0.5f));
    if (r < 1.0f) { emitRect(x, y, w, h, col); return; }
    emitRect(x + r, y, w - 2.0f * r, h, col);
    emitRect(x, y + r, r, h - 2.0f * r, col);
    emitRect(x + w - r, y + r, r, h - 2.0f * r, col);
    if (uiBatches.empty()) pushBatch(false, {});
    auto &v = uiBatches.back().verts;
    float u = 1.5f / StudioFont::kAtlasSize;
    auto corner = [&](float cx, float cy, float aStart) {
        const int segs = std::clamp((int)std::ceil(r * 1.2f), 6, 24);
        for (int i = 0; i < segs; ++i) {
            float a0 = aStart + (1.5707963f * i) / segs;
            float a1 = aStart + (1.5707963f * (i + 1)) / segs;
            v.push_back({cx, cy, u, u, col});
            v.push_back({cx + std::cos(a0) * r, cy + std::sin(a0) * r, u, u, col});
            v.push_back({cx + std::cos(a1) * r, cy + std::sin(a1) * r, u, u, col});
        }
    };
    corner(x + w - r, y + h - r, 0.0f);
    corner(x + r,     y + h - r, 1.5707963f);
    corner(x + r,     y + r,     3.14159265f);
    corner(x + w - r, y + r,     4.71238898f);
}

void StudioApp::emitLine2D(float x0, float y0, float x1, float y1, float thick, uint32_t col) {
    float dx = x1 - x0, dy = y1 - y0;
    float len = std::hypot(dx, dy);
    if (len < 0.5f) return;
    float ht = std::max(0.5f, thick * 0.5f);
    float nx = (-dy / len) * ht, ny = (dx / len) * ht;
    if (uiBatches.empty()) pushBatch(false, {});
    auto &v = uiBatches.back().verts;
    float u = 1.5f / StudioFont::kAtlasSize;
    UiVertex a{x0 + nx, y0 + ny, u, u, col}, b{x1 + nx, y1 + ny, u, u, col};
    UiVertex c{x1 - nx, y1 - ny, u, u, col}, d{x0 - nx, y0 - ny, u, u, col};
    v.push_back(a); v.push_back(b); v.push_back(c);
    v.push_back(a); v.push_back(c); v.push_back(d);
}

void StudioApp::emitCircle(float cx, float cy, float r, uint32_t col) {
    if (r <= 0.0f) return;
    if (uiBatches.empty()) pushBatch(false, {});
    auto &v = uiBatches.back().verts;
    float u = 1.5f / StudioFont::kAtlasSize;
    // Big radii need more segments, otherwise the rim reads as a polygon.
    const int segs = std::clamp(std::max(circleSegments, (int)std::ceil(r * 0.9f)), 12, 160);
    for (int i = 0; i < segs; ++i) {
        float a0 = 6.2831853f * i / segs, a1 = 6.2831853f * (i + 1) / segs;
        v.push_back({cx, cy, u, u, col});
        v.push_back({cx + std::cos(a0) * r, cy + std::sin(a0) * r, u, u, col});
        v.push_back({cx + std::cos(a1) * r, cy + std::sin(a1) * r, u, u, col});
    }
}

void StudioApp::emitCircleOutline(float cx, float cy, float r, float thick, uint32_t col) {
    if (r <= 0.0f) return;
    float rIn = std::max(0.5f, r - std::max(1.0f, thick));
    if (uiBatches.empty()) pushBatch(false, {});
    auto &v = uiBatches.back().verts;
    float u = 1.5f / StudioFont::kAtlasSize;
    const int segs = std::clamp(std::max(circleSegments, (int)std::ceil(r * 0.9f)), 12, 160);
    for (int i = 0; i < segs; ++i) {
        float a0 = 6.2831853f * i / segs, a1 = 6.2831853f * (i + 1) / segs;
        float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
        UiVertex o0{cx + c0 * r, cy + s0 * r, u, u, col};
        UiVertex o1{cx + c1 * r, cy + s1 * r, u, u, col};
        UiVertex i1{cx + c1 * rIn, cy + s1 * rIn, u, u, col};
        UiVertex i0{cx + c0 * rIn, cy + s0 * rIn, u, u, col};
        v.push_back(o0); v.push_back(o1); v.push_back(i1);
        v.push_back(o0); v.push_back(i1); v.push_back(i0);
    }
}

void StudioApp::emitText(const std::string &txt, float x, float y, float pxSize, uint32_t col, float maxW) {
    if (txt.empty()) return;
    if (uiBatches.empty()) pushBatch(false, {});
    auto &v = uiBatches.back().verts;
    float s = pxSize / font.basePixelHeight;
    float penX = x;
    const char *p = txt.data(), *end = p + txt.size();
    while (p < end) {
        uint32_t cp = StudioFont::nextUtf8(p, end);
        auto it = font.glyphs.find(cp);
        if (it == font.glyphs.end()) it = font.glyphs.find('?');
        if (it == font.glyphs.end()) { penX += pxSize * 0.5f; continue; }
        const FontGlyph &g = it->second;
        if (maxW > 0.0f && penX + g.advance * s - x > maxW) break;
        if (g.x1 > g.x0 && g.y1 > g.y0) {
            float x0 = penX + g.x0 * s, y0 = y + g.y0 * s;
            float x1 = penX + g.x1 * s, y1 = y + g.y1 * s;
            UiVertex a{x0, y0, g.u0, g.v0, col}, b{x1, y0, g.u1, g.v0, col};
            UiVertex c{x1, y1, g.u1, g.v1, col}, d{x0, y1, g.u0, g.v1, col};
            v.push_back(a); v.push_back(b); v.push_back(c);
            v.push_back(a); v.push_back(c); v.push_back(d);
        }
        penX += g.advance * s;
    }
}

void StudioApp::emitTextCentered(const std::string &txt, const Rect &r, float pxSize, uint32_t col) {
    float w = font.measureWidth(txt, pxSize);
    float x = r.x + std::max(2.0f, (r.w - w) * 0.5f);
    float y = r.y + (r.h - pxSize * 1.15f) * 0.5f;
    emitText(txt, x, y, pxSize, col, r.w - 4.0f);
}

void StudioApp::addBtn(const Rect &r, const std::string &label, uint32_t bg, uint32_t fg, float pxSize, std::function<void()> cb) {
    emitRect(r.x, r.y, r.w, r.h, bg);
    emitRectOutline(r.x, r.y, r.w, r.h, 1.0f, Col::border());
    emitTextCentered(label, r, pxSize, fg);
    addHitBox(r, std::move(cb));
}

static uint32_t hsvToUiCol(float h, float s, float v) {
    h = h - std::floor(h);
    s = std::clamp(s, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);
    float r = v, g = v, b = v;
    if (s > 1e-4f) {
        float hh = h * 6.0f;
        int i = (int)std::floor(hh) % 6;
        float f = hh - std::floor(hh);
        float p = v * (1.0f - s);
        float q = v * (1.0f - s * f);
        float t = v * (1.0f - s * (1.0f - f));
        if (i == 0)      { r = v; g = t; b = p; }
        else if (i == 1) { r = q; g = v; b = p; }
        else if (i == 2) { r = p; g = v; b = t; }
        else if (i == 3) { r = p; g = q; b = v; }
        else if (i == 4) { r = t; g = p; b = v; }
        else             { r = v; g = p; b = q; }
    }
    return StudioFont::rgba((uint8_t)std::lround(r * 255.0f),
                            (uint8_t)std::lround(g * 255.0f),
                            (uint8_t)std::lround(b * 255.0f), 255);
}

static std::string fmtHexColor(uint32_t argb) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%06X", (unsigned)(argb & 0xFFFFFFu));
    return buf;
}

static bool parseHexColor(const std::string &in, uint32_t &outArgb) {
    std::string s;
    for (char ch : in) {
        if (ch == '#' || ch == ' ') continue;
        if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')) s.push_back(ch);
        else return false;
    }
    if (s.size() != 6) return false;
    uint32_t rgb = (uint32_t)std::strtoul(s.c_str(), nullptr, 16);
    outArgb = 0xFF000000u | rgb;
    return true;
}

void StudioApp::syncWheelFromArgb(uint32_t argb) {
    float r = ((argb >> 16) & 0xFF) / 255.0f;
    float g = ((argb >> 8) & 0xFF) / 255.0f;
    float b = (argb & 0xFF) / 255.0f;
    float mx = std::max({r, g, b});
    float mn = std::min({r, g, b});
    float d = mx - mn;
    wheelV = mx;
    wheelS = (mx > 1e-4f) ? (d / mx) : 0.0f;
    if (d < 1e-4f) {
        return; // Keep previous hue when picking pure white/gray/black
    }
    float h = 0.0f;
    if (mx == r) h = (g - b) / d + (g < b ? 6.0f : 0.0f);
    else if (mx == g) h = (b - r) / d + 2.0f;
    else h = (r - g) / d + 4.0f;
    wheelH = h / 6.0f;
}

uint32_t StudioApp::wheelArgb() const {
    uint32_t uiCol = hsvToUiCol(wheelH, wheelS, wheelV);
    uint8_t r = (uint8_t)(uiCol & 0xFF);
    uint8_t g = (uint8_t)((uiCol >> 8) & 0xFF);
    uint8_t b = (uint8_t)((uiCol >> 16) & 0xFF);
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

void StudioApp::applyWheelColor(bool saveScene) {
    uint32_t argb = wheelArgb();
    if (modal == ModalKind::SKY || promptTargetKey == "SkyTop" || promptTargetKey == "SkyBot") {
        if (auto *env = scene.findEnvironment()) {
            env->skyPreset = "Custom";
            bool editBot = (modal == ModalKind::SKY) ? skyEditBot : (promptTargetKey == "SkyBot");
            if (editBot) env->skyBotColor = argb;
            else env->skyTopColor = argb;
            if (saveScene) scene.saveToFile(currentProjectDir + "/scene.json");
        }
        return;
    }
    if (auto *n = selectedNode()) {
        n->argbColor = argb;
        if (saveScene) scene.saveToFile(currentProjectDir + "/scene.json");
    }
}

static uint32_t lerpArgb(uint32_t a, uint32_t b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    auto mix = [&](int shift) -> uint32_t {
        float ca = (float)((a >> shift) & 0xFF);
        float cb = (float)((b >> shift) & 0xFF);
        return (uint32_t)std::clamp((int)std::lround(ca + (cb - ca) * t), 0, 255) << shift;
    };
    return 0xFF000000u | mix(16) | mix(8) | mix(0);
}

void StudioApp::applyClockTimeToEnv(SceneNode *env, bool updateSkyColors) {
    if (!env) return;
    float ct = std::fmod(std::max(0.0f, env->clockTime), 24.0f);
    env->clockTime = ct;
    if (!updateSkyColors) return;
    // A preset Sky keeps the colours that belong to it; anything the user painted by hand
    // ("Custom") and the flat Space / Overcast presets must not be rewritten by the clock.
    if (env->skyPreset == "Space" || env->skyPreset == "Overcast" || env->skyPreset == "Custom") return;

    const uint32_t nightTop = 0xFF070D1A, nightBot = 0xFF172542;
    const uint32_t dawnTop  = 0xFF28375E, dawnBot  = 0xFFF59E0B;
    const uint32_t dayTop   = 0xFF1E6EC4, dayBot   = 0xFF8CC4F2;
    const uint32_t duskTop  = 0xFF4A2559, duskBot  = 0xFFF97316;

    if (ct < 5.0f || ct >= 20.0f) {
        env->skyTopColor = nightTop; env->skyBotColor = nightBot;
        env->skyPreset = "Night";
    } else if (ct < 6.5f) {
        float u = (ct - 5.0f) / 1.5f;
        env->skyTopColor = lerpArgb(nightTop, dawnTop, u);
        env->skyBotColor = lerpArgb(nightBot, dawnBot, u);
        env->skyPreset = "Dawn";
    } else if (ct < 8.0f) {
        float u = (ct - 6.5f) / 1.5f;
        env->skyTopColor = lerpArgb(dawnTop, dayTop, u);
        env->skyBotColor = lerpArgb(dawnBot, dayBot, u);
        env->skyPreset = "Day";
    } else if (ct < 17.0f) {
        env->skyTopColor = dayTop; env->skyBotColor = dayBot;
        env->skyPreset = "Day";
    } else if (ct < 18.5f) {
        float u = (ct - 17.0f) / 1.5f;
        env->skyTopColor = lerpArgb(dayTop, duskTop, u);
        env->skyBotColor = lerpArgb(dayBot, duskBot, u);
        env->skyPreset = "Sunset";
    } else {
        float u = (ct - 18.5f) / 1.5f;
        env->skyTopColor = lerpArgb(duskTop, nightTop, u);
        env->skyBotColor = lerpArgb(duskBot, nightBot, u);
        env->skyPreset = "Night";
    }
}

std::vector<std::string> StudioApp::listAnimationFiles() const {
    std::vector<std::string> out;
    if (currentProjectDir.empty()) return out;
    std::string dirPath = currentProjectDir + "/animations";
    DIR *d = opendir(dirPath.c_str());
    if (!d) return out;
    while (struct dirent *ent = readdir(d)) {
        std::string name = ent->d_name;
        if (name.size() > 10 && name.substr(name.size() - 10) == ".anim.json") {
            out.push_back("animations/" + name);
        }
    }
    closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> StudioApp::listScriptFiles() const {
    std::vector<std::string> out;
    auto pushUnique = [&](const std::string &p) {
        if (p.empty()) return;
        if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    };
    if (!currentProjectDir.empty()) {
        std::ifstream fobs(currentProjectDir + "/main.obs");
        if (fobs.good()) pushUnique("main.obs");
        std::ifstream flua(currentProjectDir + "/main.lua");
        if (flua.good()) pushUnique("main.lua");
    }
    if (out.empty()) pushUnique("main.obs");
    std::function<void(const SceneNode &)> walk = [&](const SceneNode &nd) {
        if (nd.isScript() && !nd.scriptPath.empty()) pushUnique(nd.scriptPath);
        for (const auto &c : nd.children) walk(c);
    };
    walk(scene.root);
    if (!currentProjectDir.empty()) {
        std::string sdir = currentProjectDir + "/scripts";
        if (DIR *d = opendir(sdir.c_str())) {
            std::vector<std::string> disk;
            while (struct dirent *ent = readdir(d)) {
                std::string fn = ent->d_name;
                bool isObs = fn.size() > 4 && fn.substr(fn.size() - 4) == ".obs";
                bool isLua = fn.size() > 4 && fn.substr(fn.size() - 4) == ".lua";
                if ((isObs || isLua) && fn != "obsidian_sdk.obs" && fn != "studio_sdk.lua") {
                    disk.push_back("scripts/" + fn);
                }
            }
            closedir(d);
            std::sort(disk.begin(), disk.end());
            for (const auto &p : disk) pushUnique(p);
        }
    }
    return out;
}

SceneNode *StudioApp::animOwner() {
    if (!animTargetNodeId.empty()) {
        if (SceneNode *n = scene.findById(animTargetNodeId)) return n;
    }
    return selectedNode();
}

AnimDoc *StudioApp::getAnimDoc(const std::string &relPath) {
    if (relPath.empty() || currentProjectDir.empty()) return nullptr;
    auto it = animDocCache.find(relPath);
    if (it != animDocCache.end()) return &it->second;
    AnimDoc doc;
    if (!AnimDoc::loadFromFile(currentProjectDir + "/" + relPath, doc)) return nullptr;
    auto res = animDocCache.emplace(relPath, std::move(doc));
    return &res.first->second;
}

// Applies every track of a clip. Tracks resolve by scene id first and by name
// second, so animation files stay usable after a project re-import. Only real
// instances are touched: folders and models are never animated.
void StudioApp::animApplyDoc(AnimDoc &doc, float t, const SceneNode *owner) {
    float dur = std::max(0.05f, doc.duration());
    float local = doc.loop ? std::fmod(std::max(0.0f, t), dur) : std::max(0.0f, t);
    for (auto &tr : doc.tracks) {
        SceneNode *dst = nullptr;
        if (!tr.nodeId.empty()) dst = scene.findById(tr.nodeId);
        if (!dst && !tr.nodeName.empty()) {
            std::function<SceneNode *(SceneNode &)> byName = [&](SceneNode &n) -> SceneNode * {
                if (n.canAnimate() && n.name == tr.nodeName) return &n;
                for (auto &c : n.children) if (SceneNode *r = byName(c)) return r;
                return nullptr;
            };
            dst = byName(scene.root);
        }
        // Legacy single-track clips (files with root "keyframes") animate their owner.
        if (!dst && tr.nodeId.empty() && owner) dst = const_cast<SceneNode *>(owner);
        if (!dst || !dst->canAnimate()) continue;
        tr.sample(local, *dst);
    }
}

void StudioApp::animApplyActive(float t) {
    animApplyDoc(activeAnim, t, animOwner());
}

void StudioApp::animSaveActive() {
    if (activeAnimFile.empty() || currentProjectDir.empty()) return;
    std::string dirPath = currentProjectDir + "/animations";
    mkdir(dirPath.c_str(), 0755);
    activeAnim.saveToFile(currentProjectDir + "/" + activeAnimFile);
    animDocCache[activeAnimFile] = activeAnim;
    if (SceneNode *o = animOwner()) {
        if (o->canAnimate() || o->isGroup()) {
            o->animPath = activeAnimFile;
            o->animAutoPlay = true;
            o->animLoop = activeAnim.loop;
            scene.saveToFile(currentProjectDir + "/scene.json");
        }
    }
}

void StudioApp::animFocusTrack(const SceneNode &n) {
    activeAnim.ensureTrack(n);
    activeAnim.sortTracksByName();
    animTrackIdx = std::max(0, activeAnim.trackIndex(n.id));
}

static std::string animFileForNode(const SceneNode &n) {
    std::string clean;
    for (char ch : n.name) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-') clean.push_back(ch);
    }
    if (clean.empty()) clean = "anim";
    return "animations/" + clean + "_anim.anim.json";
}

void StudioApp::animAddTrackForSelection() {
    SceneNode *sel = selectedNode();
    if (!sel) {
        appendOutput("Select a part to add an animation track.", Col::muted());
        return;
    }
    if (!sel->canAnimate()) {
        appendOutput("Folders and models cannot be animated - select a part inside.", Col::muted());
        return;
    }
    if (activeAnimFile.empty()) {
        activeAnimFile = animFileForNode(*sel);
        activeAnim.name = sel->name + "_anim";
        activeAnim.length = std::max(activeAnim.length, 2.0f);
    }
    animFocusTrack(*sel);
    AnimTrack *tr = activeAnim.findTrack(sel->id);
    if (tr && tr->keys.empty()) tr->upsert(AnimTrack::capture(*sel, animTime));
    animSaveActive();
    appendOutput("Track added: " + sel->name, Col::muted());
}

void StudioApp::animCaptureKey() {
    SceneNode *owner = animOwner();
    SceneNode *sel = selectedNode();
    SceneNode *target = (sel && sel->canAnimate()) ? sel : nullptr;
    if (!target && owner && owner->canAnimate()) target = owner;
    if (!target) {
        appendOutput("Select a part first - folders and models are not animatable.", Col::muted());
        return;
    }
    if (activeAnimFile.empty()) {
        activeAnimFile = animFileForNode(*target);
        activeAnim.name = target->name + "_anim";
        activeAnim.length = std::max(activeAnim.length, 2.0f);
    }
    animFocusTrack(*target);
    if (AnimTrack *tr = activeAnim.findTrack(target->id)) {
        tr->upsert(AnimTrack::capture(*target, animTime));
        activeAnim.length = std::max(activeAnim.length, animTime + 0.5f);
    }
    animSaveActive();
    animTime += 0.5f;
    appendOutput("Key @ " + fmtNum(animTime) + "s: " + target->name, Col::muted());
}

void StudioApp::animDeleteKey() {
    if (activeAnim.tracks.empty()) return;
    animTrackIdx = std::clamp(animTrackIdx, 0, (int)activeAnim.tracks.size() - 1);
    AnimTrack &tr = activeAnim.tracks[(size_t)animTrackIdx];
    if (tr.removeNear(animTime, 0.4f)) {
        animSaveActive();
    } else {
        appendOutput("No keyframe near " + fmtNum(animTime) + "s on " + tr.nodeName, Col::muted());
    }
}

void StudioApp::openAnimator(SceneNode *target) {
    SceneNode *owner = target ? target : selectedNode();
    animTargetNodeId = owner ? owner->id : "";

    if (!currentProjectDir.empty()) {
        std::string dirPath = currentProjectDir + "/animations";
        mkdir(dirPath.c_str(), 0755);
    }

    auto files = listAnimationFiles();
    SceneNode *tn = animTargetNodeId.empty() ? nullptr : scene.findById(animTargetNodeId);
    if (tn && !tn->animPath.empty()) {
        activeAnimFile = tn->animPath;
    } else if (activeAnimFile.empty() && !files.empty()) {
        activeAnimFile = files[0];
    }

    activeAnim = AnimDoc{};
    if (!activeAnimFile.empty()) {
        AnimDoc loaded;
        if (AnimDoc::loadFromFile(currentProjectDir + "/" + activeAnimFile, loaded)) activeAnim = std::move(loaded);
        else activeAnim.name = activeAnimFile;
    }
    animDocCache[activeAnimFile] = activeAnim;

    animTrackIdx = 0;
    // Roblox behaviour: the instance you opened the animator on owns the first track.
    if (tn && tn->canAnimate()) {
        // A legacy single-track clip (root "keyframes") belongs to its owner: bind it
        // so it becomes an ordinary, editable track instead of fighting a new one.
        if (activeAnim.tracks.size() == 1 && activeAnim.tracks[0].nodeId.empty()) {
            activeAnim.tracks[0].nodeId = tn->id;
            activeAnim.tracks[0].nodeName = tn->name;
        }
        if (!activeAnim.findTrack(tn->id)) {
            AnimTrack &tr = activeAnim.ensureTrack(*tn);
            if (tr.keys.empty()) tr.upsert(AnimTrack::capture(*tn, 0.0f));
            activeAnim.sortTracksByName();
        }
        animTrackIdx = std::max(0, activeAnim.trackIndex(tn->id));
    } else if (!activeAnim.tracks.empty()) {
        animTrackIdx = 0;
    } else if (const auto *sel = selectedNode(); sel && sel->canAnimate()) {
        AnimTrack &tr = activeAnim.ensureTrack(*sel);
        if (tr.keys.empty()) tr.upsert(AnimTrack::capture(*sel, 0.0f));
        activeAnim.sortTracksByName();
        animTrackIdx = std::max(0, activeAnim.trackIndex(sel->id));
    }

    animPlaying = false;
    animTime = 0.0f;
    showAnimator = true;
    modal = ModalKind::NONE;
}

void StudioApp::emitColorWheel(float cx, float cy, float rad, const Rect &valBar) {
    rWheel = {cx - rad, cy - rad, rad * 2.0f, rad * 2.0f};
    rValBar = valBar;
    if (uiBatches.empty()) pushBatch(false, {});
    auto &v = uiBatches.back().verts;
    float u = 1.5f / StudioFont::kAtlasSize;

    // Outer border ring
    emitCircle(cx, cy, rad + 1.5f * density, Col::border());

    // Smooth HSV disc: center = (0, 0, V), rim = (H, 1, V). Linear RGB interp = exact HSV!
    uint32_t cCenter = hsvToUiCol(0.0f, 0.0f, wheelV);
    const int segs = std::clamp((int)std::ceil(rad * 1.1f), 64, 192);
    for (int i = 0; i < segs; ++i) {
        float h0 = (float)i / (float)segs;
        float h1 = (float)(i + 1) / (float)segs;
        float a0 = h0 * 6.2831853f;
        float a1 = h1 * 6.2831853f;
        uint32_t c0 = hsvToUiCol(h0, 1.0f, wheelV);
        uint32_t c1 = hsvToUiCol(h1, 1.0f, wheelV);
        v.push_back({cx, cy, u, u, cCenter});
        v.push_back({cx + std::cos(a0) * rad, cy + std::sin(a0) * rad, u, u, c0});
        v.push_back({cx + std::cos(a1) * rad, cy + std::sin(a1) * rad, u, u, c1});
    }

    // Current (H, S) marker on wheel
    float ang = wheelH * 6.2831853f;
    float mx = cx + std::cos(ang) * wheelS * rad;
    float my = cy + std::sin(ang) * wheelS * rad;
    emitCircle(mx, my, 5.5f * density, StudioFont::rgba(0, 0, 0, 220));
    emitCircle(mx, my, 3.8f * density, hsvToUiCol(wheelH, wheelS, wheelV));
    emitCircleOutline(mx, my, 5.5f * density, 1.3f * density, StudioFont::rgba(255, 255, 255, 255));

    // Vertical Brightness (V) bar: top = full hue/sat at V=1, bottom = black (V=0)
    uint32_t topCol = hsvToUiCol(wheelH, wheelS, 1.0f);
    uint32_t botCol = StudioFont::rgba(0, 0, 0, 255);
    UiVertex b0{valBar.x, valBar.y, u, u, topCol};
    UiVertex b1{valBar.x + valBar.w, valBar.y, u, u, topCol};
    UiVertex b2{valBar.x + valBar.w, valBar.y + valBar.h, u, u, botCol};
    UiVertex b3{valBar.x, valBar.y + valBar.h, u, u, botCol};
    v.push_back(b0); v.push_back(b1); v.push_back(b2);
    v.push_back(b0); v.push_back(b2); v.push_back(b3);
    emitRectOutline(valBar.x, valBar.y, valBar.w, valBar.h, 1.0f, Col::border());

    // Brightness slider knob
    float vy = valBar.y + (1.0f - std::clamp(wheelV, 0.0f, 1.0f)) * valBar.h;
    emitRect(valBar.x - 2.0f * density, vy - 2.5f * density, valBar.w + 4.0f * density, 5.0f * density,
             StudioFont::rgba(255, 255, 255, 255));
    emitRectOutline(valBar.x - 2.0f * density, vy - 2.5f * density, valBar.w + 4.0f * density, 5.0f * density,
                    1.0f, StudioFont::rgba(20, 20, 20, 255));
}

// =========================================================================
// Frame Build
// =========================================================================
void StudioApp::buildFrame(float w, float h, float d) {
    width = w; height = h; density = std::max(1.5f, d);
    syncOrientation();
    computeLayout();
    uiBatchSpare.swap(uiBatches);   // keep the vertex storage for reuse in pushBatch()
    uiBatches.clear();
    hitBoxes.clear();
    hasClipRect = false;
    frame3DMesh.clear();
    frame3DShadowCasters.clear();
    frame3DLines.clear();
    frame3DOverlayLines.clear();
    gizmoTips.clear();

    has3DViewportVisible = (!showProjectsTab && activeScript.empty() && currentIs3D);

    if (!has3DViewportVisible) {
        pushBatch(false, {});
        emitRect(0, 0, width, height, Col::bg());
    }

    bool isPlayingFull = (runningLua && !showProjectsTab && activeScript.empty());
    bool isCodeEditorMode = (!showProjectsTab && !activeScript.empty());

    if (showProjectsTab) {
        buildProjectsTab(rViewport);
    } else if (isCodeEditorMode) {
        buildCodeEditor(rViewport);
        if (modal != ModalKind::NONE) buildModal();
        return;
    } else if (currentIs3D) {
        build3DScene();
        buildSkyGeometry(rViewport);
        pushBatch(true, rViewport);
        drawGizmo2D();
        std::vector<const SceneNode *> uiNodes;
        scene.collectUi(uiNodes);
        for (const auto *u : uiNodes) {
            if (u->className == "TextLabel") {
                emitText(u->text, rViewport.x + u->posX * density, rViewport.y + u->posY * density,
                         std::max(10.0f, u->textSize * 0.65f * density), Col::argbToUi(u->argbColor));
            }
        }
        if (runningLua) renderLuaDrawOverlay(rViewport, false);
        if (playerOnly || runningLua || !gameConsole.empty()) renderGameOverlay(rViewport);
        if (!isPlayingFull) {
            std::string badge = "3D";
            float bw = font.measureWidth(badge, 10.0f * density) + 12.0f * density;
            Rect rb{rViewport.x + rViewport.w - bw - 6 * density, rViewport.y + 6 * density, bw, 16 * density};
            emitRect(rb.x, rb.y, rb.w, rb.h, StudioFont::rgba(24, 24, 24, 200));
            emitTextCentered(badge, rb, 10.0f * density, Col::accent());
        }
    } else {
        build2DScene(rViewport);
        if (playerOnly || runningLua || !gameConsole.empty()) renderGameOverlay(rViewport);
    }

    if (isPlayingFull || playerOnly) {
        if (!playerOnly) {
            pushBatch(false, {});
            Rect rClose = closePlayBtnRect();
            emitRect(rClose.x, rClose.y, rClose.w, rClose.h, StudioFont::rgba(24, 24, 24, 225));
            emitRectOutline(rClose.x, rClose.y, rClose.w, rClose.h, 1.5f * density, StudioFont::rgba(220, 220, 220, 235));
            emitTextCentered("X", rClose, 13.5f * density, StudioFont::rgba(255, 255, 255, 255));
            addHitBox(rClose, [this]() { stopSim(); });
        }
        return;
    }

    buildTopRibbon();
    buildDocTabs();
    buildRightDock();
    buildBottomDock();

    if (modal != ModalKind::NONE) buildModal();
}

void StudioApp::buildProjectsTab(const Rect &area) {
    pushBatch(true, area);
    emitRect(area.x, area.y, area.w, area.h, Col::bg());
    float pad = 10.0f * density;
    float fs = 10.0f * density;

    emitText("Projects", area.x + pad, area.y + pad, 13.0f * density, Col::text());
    Rect bNew{area.x + pad, area.y + 32 * density, 128 * density, 26 * density};
    addBtn(bNew, "+ New Project", Col::btnAct(), Col::text(), fs, [this]() {
        modal = ModalKind::NEW_PROJECT;
    });

    Rect listArea{area.x, area.y + 66 * density, area.w, std::max(40.0f, area.h - 66 * density)};
    pushBatch(true, listArea);
    auto list = callbacks.listProjects ? callbacks.listProjects() : std::vector<std::pair<std::string, bool>>{};
    float rowH = 34.0f * density;
    float maxScroll = std::max(0.0f, list.size() * rowH - listArea.h);
    projectsScrollY = std::clamp(projectsScrollY, 0.0f, maxScroll);
    float y = listArea.y - projectsScrollY;

    for (const auto &pr : list) {
        if (y + rowH >= listArea.y && y <= listArea.y + listArea.h) {
            std::string pname = pr.first;
            bool is3d = pr.second;
            bool cur = (pname == currentProjectName);

            float actW = 54.0f * density;
            float openW = std::max(100.0f, listArea.w - pad * 2 - actW * 2 - 8 * density);
            Rect rOpen{listArea.x + pad, y + 3 * density, openW, 28 * density};
            addBtn(rOpen, pname + (is3d ? "  [3D]" : "  [2D]"), cur ? Col::selRow() : Col::panel(), Col::text(), fs, [this, pname, is3d]() {
                openProject(pname, is3d);
            });

            Rect rRen{rOpen.x + rOpen.w + 4 * density, rOpen.y, actW, 28 * density};
            addBtn(rRen, "Rename", Col::btn(), Col::text(), 8.5f * density, [this, pname]() {
                promptTitle = "Rename Project"; promptValue = pname; promptExtra = pname; promptTargetKey = "RenameProj";
                modal = ModalKind::TEXT_PROMPT;
            });

            Rect rDel{rRen.x + rRen.w + 4 * density, rOpen.y, actW, 28 * density};
            addBtn(rDel, "Del", Col::btn(), cur ? Col::muted() : Col::red(), 8.5f * density, [this, pname]() {
                if (callbacks.deleteProject && pname != currentProjectName) {
                    callbacks.deleteProject(pname);
                }
            });
        }
        y += rowH;
    }
}

void StudioApp::build3DScene() {
    const auto *env = scene.environment();
    float ct = env ? env->clockTime : 14.0f;
    std::string sp = env ? env->skyPreset : "Day";
    uint32_t topCol = env ? env->skyTopColor : 0xFF1E6EC4;
    uint32_t botCol = env ? env->skyBotColor : 0xFF8CC4F2;
    auto argbToF = [](uint32_t c, float out[4]) {
        out[0] = ((c >> 16) & 0xFF) / 255.0f;
        out[1] = ((c >> 8)  & 0xFF) / 255.0f;
        out[2] = ( c        & 0xFF) / 255.0f;
        out[3] = 1.0f;
    };
    argbToF(topCol, skyTop);
    argbToF(botCol, skyBot);

    if (sp == "Space") {
        skyTint[0] = 0.56f; skyTint[1] = 0.65f; skyTint[2] = 0.90f; skyTint[3] = 0.24f;
    } else if (sp == "Overcast") {
        skyTint[0] = 0.88f; skyTint[1] = 0.91f; skyTint[2] = 0.96f; skyTint[3] = 0.48f;
    } else if (ct < 5.5f || ct >= 19.5f) {
        skyTint[0] = 0.60f; skyTint[1] = 0.70f; skyTint[2] = 0.96f; skyTint[3] = 0.26f;
    } else if ((ct >= 5.5f && ct < 7.5f) || (ct >= 17.0f && ct < 19.5f)) {
        skyTint[0] = 1.08f; skyTint[1] = 0.86f; skyTint[2] = 0.72f; skyTint[3] = 0.36f;
    } else {
        skyTint[0] = 1.0f; skyTint[1] = 1.0f; skyTint[2] = 1.0f; skyTint[3] = 0.42f;
    }

    // Sun direction follows ClockTime (modulated by DirectionalLight3D azimuth if present)
    std::vector<const SceneNode *> nodes3D;
    scene.collect3DNodes(nodes3D);
    float azX = 0.55f, azZ = 0.40f;
    for (const auto *n : nodes3D) {
        if (n->className == "DirectionalLight3D") {
            azX = n->posX; azZ = n->posZ;
            break;
        }
    }
    float azLen = std::max(0.01f, std::hypot(azX, azZ));
    float sunAngle = (ct - 6.0f) / 12.0f * 3.14159265f;
    float sunHoriz = std::cos(sunAngle);
    float sunElev  = std::sin(sunAngle);
    Vec3f sdir = (sunElev >= 0.08f)
        ? norm3({(azX / azLen) * sunHoriz, sunElev, (azZ / azLen) * sunHoriz})
        : norm3({-0.35f, 0.48f, -0.35f}); // Moon light at night
    sunDir[0] = sdir.x; sunDir[1] = sdir.y; sunDir[2] = sdir.z; sunDir[3] = 0.0f;

    // Camera matrices (uses active Camera3D during Play when enabled, else free orbit camera)
    float fovDeg = 53.0f;
    if (runningLua && useCamera3DInPlay) {
        if (const auto *cam = scene.findActiveCamera()) {
            fovDeg = std::clamp(cam->fov, 25.0f, 110.0f);
            eye = {cam->posX, cam->posY, cam->posZ};
            constexpr float kDeg = 3.14159265f / 180.0f;
            float rx = cam->rotX * kDeg, ry = cam->rotY * kDeg;
            fwd = norm3({-std::sin(ry) * std::cos(rx), std::sin(rx), -std::cos(ry) * std::cos(rx)});
            right = norm3(cross3(fwd, {0, 1, 0}));
            up = cross3(right, fwd);
        }
    } else {
        float cy = std::cos(camYaw), sy = std::sin(camYaw);
        float cp = std::cos(camPitch), sp = std::sin(camPitch);
        Vec3f target{camTargetX, camTargetY, camTargetZ};
        eye = {target.x + camDist * cp * sy, target.y + camDist * sp, target.z + camDist * cp * cy};
        fwd = norm3(target - eye);
        right = norm3(cross3(fwd, {0, 1, 0}));
        up = cross3(right, fwd);
    }

    float aspect = std::max(0.2f, rViewport.w / std::max(1.0f, rViewport.h));
    float fovY = fovDeg * (3.14159265f / 180.0f);
    float f = 1.0f / std::tan(fovY * 0.5f);
    focalLen = (rViewport.h * 0.5f) * f;
    float zn = 0.15f, zf = 2000.0f;

    float proj[16]{};
    proj[0] = f / aspect;
    proj[5] = -f;
    proj[10] = zf / (zn - zf);
    proj[11] = -1.0f;
    proj[14] = (zn * zf) / (zn - zf);

    float view[16]{};
    view[0] = right.x; view[4] = right.y; view[8]  = right.z; view[12] = -dot3(right, eye);
    view[1] = up.x;    view[5] = up.y;    view[9]  = up.z;    view[13] = -dot3(up, eye);
    view[2] = -fwd.x;  view[6] = -fwd.y;  view[10] = -fwd.z;  view[14] = dot3(fwd, eye);
    view[15] = 1.0f;
    mat4Mul(viewProj, proj, view);

    // Light view-projection for shadow map
    Vec3f lDir = norm3({sunDir[0], sunDir[1], sunDir[2]});
    Vec3f lFocus = (runningLua && useCamera3DInPlay)
        ? Vec3f{eye.x + fwd.x * 8.0f, 0.0f, eye.z + fwd.z * 8.0f}
        : Vec3f{camTargetX, 0.0f, camTargetZ};
    Vec3f lEye = lFocus + lDir * 45.0f;
    Vec3f lFwd = norm3(lFocus - lEye);
    Vec3f upHint = (std::fabs(lFwd.y) > 0.98f) ? Vec3f{0, 0, 1} : Vec3f{0, 1, 0};
    Vec3f lRight = norm3(cross3(lFwd, upHint));
    Vec3f lUp = cross3(lRight, lFwd);
    float S = 38.0f, lzn = 1.0f, lzf = 110.0f;
    float lProj[16]{};
    lProj[0] = 1.0f / S;
    lProj[5] = -1.0f / S;
    lProj[10] = 1.0f / (lzn - lzf);
    lProj[14] = lzn / (lzn - lzf);
    lProj[15] = 1.0f;
    float lView[16]{};
    lView[0] = lRight.x; lView[4] = lRight.y; lView[8]  = lRight.z; lView[12] = -dot3(lRight, lEye);
    lView[1] = lUp.x;    lView[5] = lUp.y;    lView[9]  = lUp.z;    lView[13] = -dot3(lUp, lEye);
    lView[2] = -lFwd.x;  lView[6] = -lFwd.y;  lView[10] = -lFwd.z;  lView[14] = dot3(lFwd, lEye);
    lView[15] = 1.0f;
    mat4Mul(lightVP, lProj, lView);

    // 3D solid meshes + shadow casters
    initTexAtlas();
    auto tileUv = [&](const std::string &texPath, float &u0, float &v0, float &u1, float &v1) {
        int tile = ensureTextureTile(texPath);
        int tx = tile % 4, ty = tile / 4;
        float pad = 2.0f / (float)kTexAtlasSize;
        u0 = tx * 0.25f + pad; u1 = (tx + 1) * 0.25f - pad;
        v0 = ty * 0.25f + pad; v1 = (ty + 1) * 0.25f - pad;
    };
    std::vector<const SceneNode *> meshes;
    meshes.reserve(64);
    scene.collectMeshes(meshes);
    bool shadowsEnabled = showShadows && gfx.shadowMode != 0;
    // Keep the big vertex buffers alive between frames: push_back on a fresh vector is the other
    // half of the cost, next to tessellation.
    frame3DMesh.reserve(std::max<size_t>(frame3DMesh.capacity(), meshes.size() * 512));
    if (shadowsEnabled) frame3DShadowCasters.reserve(std::max<size_t>(frame3DShadowCasters.capacity(), meshes.size() * 512));

    float tanY = std::tan(fovY * 0.5f);
    float tanX = tanY * aspect;
    // Culling runs only while a game is playing. In the editor the whole scene is drawn: parts
    // disappearing from the viewport while you are editing them is always a bug, not a feature.
    const bool cullOn = (runningLua || playerOnly);
    StudioCull::Camera cullCam{};
    cullCam.eye[0] = eye.x; cullCam.eye[1] = eye.y; cullCam.eye[2] = eye.z;
    cullCam.fwd[0] = fwd.x; cullCam.fwd[1] = fwd.y; cullCam.fwd[2] = fwd.z;
    cullCam.right[0] = right.x; cullCam.right[1] = right.y; cullCam.right[2] = right.z;
    cullCam.up[0] = up.x; cullCam.up[1] = up.y; cullCam.up[2] = up.z;
    cullCam.tanX = tanX;
    cullCam.tanY = tanY;
    cullCam.farZ = zf;
    cullCam.margin = 1.30f;   // 30% wider than the screen, so nothing pops at the edges
    const float lCenter[3] = {lEye.x, lEye.y, lEye.z};
    const float lFwd3[3] = {lFwd.x, lFwd.y, lFwd.z};
    const float lRight3[3] = {lRight.x, lRight.y, lRight.z};
    const float lUp3[3] = {lUp.x, lUp.y, lUp.z};
    auto inView = [&](const SceneNode &n) {
        if (!cullOn) return true;
        // A glTF model's real extent is not in sizeX/Y/Z, so its bound would lie: never cull it.
        if (n.className == "GltfModel") return true;
        float r = std::max(StudioScene::boundRadius(n), 1.5f);
        return StudioCull::sphereInView(cullCam, n.posX, n.posY, n.posZ, r);
    };
    auto inLightBox = [&](const SceneNode &n) {
        float r = std::max(StudioScene::boundRadius(n), 0.5f);
        const float c[3] = {n.posX, n.posY, n.posZ};
        return StudioCull::sphereInLightBox(c, r, lCenter, S, lzn, lzf, lFwd3, lRight3, lUp3);
    };
    // Hash of everything that changes the generated vertices; unchanged parts are copied out of
    // the cache instead of being rebuilt.
    auto meshHash = [&](const SceneNode &n, const std::string &cls, float cullScale) {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&h](uint64_t v) { h ^= v; h *= 1099511628211ull; };
        auto mixf = [&mix](float f) { uint32_t u; std::memcpy(&u, &f, sizeof(u)); mix(u); };
        for (char c : cls) mix((uint64_t)(unsigned char)c);
        for (char c : n.texturePath) mix((uint64_t)(unsigned char)c);
        mixf(n.posX); mixf(n.posY); mixf(n.posZ);
        mixf(n.rotX); mixf(n.rotY); mixf(n.rotZ);
        mixf(n.sizeX); mixf(n.sizeY); mixf(n.sizeZ);
        mixf(n.transparency); mixf(n.cornerRadius); mixf(cullScale);
        mix((uint64_t)n.argbColor);
        mix((uint64_t)(int64_t)n.segments);
        return h;
    };
    std::unordered_set<std::string> liveIds;
    liveIds.reserve(meshes.size() * 2);
    int drawnMeshes = 0, culledMeshes = 0;
    for (const auto *p : meshes) {
        if (p->transparency >= 0.99f) continue;
        if (cullOn && gfx.cullDistance > 0.0f) {
            float dx = p->posX - eye.x, dy = p->posY - eye.y, dz = p->posZ - eye.z;
            float reach = std::max({p->sizeX, p->sizeY, p->sizeZ}) * 0.5f + 1.0f;
            if (dx * dx + dy * dy + dz * dz - reach * reach > gfx.cullDistance * gfx.cullDistance) {
                ++culledMeshes;
                continue;
            }
        }
        bool visible = inView(*p);
        bool lit = shadowsEnabled && p->castShadow && inLightBox(*p);
        if (!visible) {
            ++culledMeshes;
            if (!lit) continue;
        }
        float u0 = 0, v0 = 0, u1 = 0.25f, v1 = 0.25f;
        tileUv(p->texturePath, u0, v0, u1, v1);
        if (p->className == "GltfModel" && !p->modelPath.empty()) {
            if (GltfModelAsset *gm = getOrLoadGltf(p->modelPath)) {
                if (!visible) continue;
                int aIdx = -1;
                float aTime = 0.0f;
                if (showAnimator && (animTargetNodeId == p->id || (animTargetNodeId.empty() && selectedId == p->id))) {
                    aIdx = p->modelAnimIndex;
                    aTime = animTime;
                } else if (p->animAutoPlay && p->modelAnimIndex >= 0 && p->modelAnimIndex < (int)gm->animations.size()) {
                    aIdx = p->modelAnimIndex;
                    aTime = gltfLiveAnimTime;
                }
                gm->appendMesh(*p, aIdx, aTime, frame3DMesh, u0, v0, u1, v1, tileUv);
                if (shadowsEnabled && p->castShadow) {
                    gm->appendMesh(*p, aIdx, aTime, frame3DShadowCasters, u0, v0, u1, v1, nullptr);
                }
                ++drawnMeshes;
                continue;
            }
        }
        // Cache key: the node id, plus the class name for a node that changed type in place.
        std::string key = p->id;
        key += '|';
        key += p->className;
        uint64_t h = meshHash(*p, p->className, StudioScene::meshDetailScale);
        auto &slot = meshCache[key];
        if (slot.hash != h || slot.verts.empty() || (slot.shadow && !shadowsEnabled)) {
            slot.verts.clear();
            StudioScene::appendPartMesh(*p, slot.verts, u0, v0, u1, v1);
            slot.hash = h;
            slot.shadow = shadowsEnabled;
        }
        if (visible && !slot.verts.empty()) {
            frame3DMesh.insert(frame3DMesh.end(), slot.verts.begin(), slot.verts.end());
            ++drawnMeshes;
        }
        if (lit && !slot.verts.empty()) {
            frame3DShadowCasters.insert(frame3DShadowCasters.end(), slot.verts.begin(), slot.verts.end());
        }
        liveIds.insert(key);
    }
    // Drop cache entries of nodes that are gone, so deleting parts actually frees memory.
    if (meshCache.size() > liveIds.size() + 32 || (++meshCacheSweepFrame % 240) == 0) {
        for (auto it = meshCache.begin(); it != meshCache.end();) {
            if (liveIds.find(it->first) == liveIds.end()) it = meshCache.erase(it);
            else ++it;
        }
    }
    culledMeshCount = culledMeshes;
    drawnMeshCount = drawnMeshes;

    auto addLine = [&](std::vector<MeshVertex> &dst, Vec3f a, Vec3f b, uint32_t col) {
        dst.push_back({a.x, a.y, a.z, 0, 1, 0, col, 0, 0});
        dst.push_back({b.x, b.y, b.z, 0, 1, 0, col, 0, 0});
    };
    auto addBoxWire = [&](std::vector<MeshVertex> &dst, const SceneNode &node, float pad, uint32_t col) {
        float hx = node.sizeX * 0.5f + pad, hy = node.sizeY * 0.5f + pad, hz = node.sizeZ * 0.5f + pad;
        Vec3f c[8] = {
            StudioScene::transformVert(node, -hx, -hy, -hz), StudioScene::transformVert(node,  hx, -hy, -hz),
            StudioScene::transformVert(node,  hx,  hy, -hz), StudioScene::transformVert(node, -hx,  hy, -hz),
            StudioScene::transformVert(node, -hx, -hy,  hz), StudioScene::transformVert(node,  hx, -hy,  hz),
            StudioScene::transformVert(node,  hx,  hy,  hz), StudioScene::transformVert(node, -hx,  hy,  hz)
        };
        int edges[12][2] = {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}};
        for (auto &e : edges) addLine(dst, c[e[0]], c[e[1]], col);
    };

    if (showGrid && (!playerOnly || gfx.gridInGame)) {
        uint32_t gCol = StudioFont::rgba(92, 92, 92, 130);
        for (int i = -40; i <= 40; i += 4) {
            addLine(frame3DLines, {(float)i, 0.02f, -40}, {(float)i, 0.02f, 40}, gCol);
            addLine(frame3DLines, {-40, 0.02f, (float)i}, {40, 0.02f, (float)i}, gCol);
        }
    }

    // Editor wireframes for Godot-style Collision / Area / Camera3D / Lights
    if (!runningLua) {
        for (const auto *n : nodes3D) {
            if (showColliders && (n->className == "CollisionBox" || n->className == "Area3D")) {
                uint32_t cc = (n->className == "Area3D") ? StudioFont::rgba(250, 204, 21, 185) : StudioFont::rgba(34, 211, 238, 185);
                addBoxWire(frame3DLines, *n, 0.03f, cc);
            } else if (showColliders && n->className == "CollisionSphere") {
                float r = std::max({n->sizeX, n->sizeY, n->sizeZ}) * 0.5f;
                uint32_t cc = StudioFont::rgba(34, 211, 238, 185);
                const int seg = 16;
                for (int i = 0; i < seg; ++i) {
                    float a0 = 6.283185f * i / seg, a1 = 6.283185f * (i + 1) / seg;
                    Vec3f p{n->posX, n->posY, n->posZ};
                    addLine(frame3DLines, {p.x + std::cos(a0)*r, p.y, p.z + std::sin(a0)*r}, {p.x + std::cos(a1)*r, p.y, p.z + std::sin(a1)*r}, cc);
                    addLine(frame3DLines, {p.x + std::cos(a0)*r, p.y + std::sin(a0)*r, p.z}, {p.x + std::cos(a1)*r, p.y + std::sin(a1)*r, p.z}, cc);
                }
            } else if (n->className == "Camera3D") {
                uint32_t camCol = StudioFont::rgba(168, 85, 247, 230);
                Vec3f o{n->posX, n->posY, n->posZ};
                Vec3f f0 = StudioScene::transformVert(*n, -1.0f,  0.65f, -2.0f);
                Vec3f f1 = StudioScene::transformVert(*n,  1.0f,  0.65f, -2.0f);
                Vec3f f2 = StudioScene::transformVert(*n,  1.0f, -0.65f, -2.0f);
                Vec3f f3 = StudioScene::transformVert(*n, -1.0f, -0.65f, -2.0f);
                addLine(frame3DLines, o, f0, camCol); addLine(frame3DLines, o, f1, camCol);
                addLine(frame3DLines, o, f2, camCol); addLine(frame3DLines, o, f3, camCol);
                addLine(frame3DLines, f0, f1, camCol); addLine(frame3DLines, f1, f2, camCol);
                addLine(frame3DLines, f2, f3, camCol); addLine(frame3DLines, f3, f0, camCol);
            } else if (n->className == "DirectionalLight3D" || n->className == "PointLight3D") {
                uint32_t lc = StudioFont::rgba(250, 204, 21, 240);
                Vec3f o{n->posX, n->posY, n->posZ};
                addLine(frame3DLines, {o.x - 0.8f, o.y, o.z}, {o.x + 0.8f, o.y, o.z}, lc);
                addLine(frame3DLines, {o.x, o.y - 0.8f, o.z}, {o.x, o.y + 0.8f, o.z}, lc);
                addLine(frame3DLines, {o.x, o.y, o.z - 0.8f}, {o.x, o.y, o.z + 0.8f}, lc);
            }
        }

        if (const auto *sel = selectedNode(); sel && (sel->is3DNode() || (sel->isGroup() && toolMode == ToolMode::MOVE))) {
            Vec3f orig{sel->posX, sel->posY, sel->posZ};
            float gScale = 2.0f;
            if (sel->is3DNode()) {
                addBoxWire(frame3DOverlayLines, *sel, 0.08f, StudioFont::rgba(56, 189, 248, 255));
                gScale = std::max({sel->sizeX, sel->sizeY, sel->sizeZ});
            } else {
                Vec3f sum{0, 0, 0}; int cnt = 0;
                std::function<void(const SceneNode &)> avg = [&](const SceneNode &nd) {
                    if (nd.is3DNode()) { sum = sum + Vec3f{nd.posX, nd.posY, nd.posZ}; cnt++; }
                    for (const auto &c : nd.children) avg(c);
                };
                avg(*sel);
                if (cnt > 0) orig = sum * (1.0f / (float)cnt);
            }
            if (toolMode != ToolMode::SELECT) {
                float gLen = std::max(3.0f, gScale * 0.65f + 1.6f);
                Vec3f tips[3] = {{orig.x + gLen, orig.y, orig.z}, {orig.x, orig.y + gLen, orig.z}, {orig.x, orig.y, orig.z + gLen}};
                uint32_t cols[3] = {StudioFont::rgba(239,68,68), StudioFont::rgba(34,197,94), StudioFont::rgba(59,130,246)};
                float bx = 0, by = 0;
                projectPoint(orig, bx, by);
                (void)cols;
                for (int ax = 0; ax < 3; ++ax) {
                    // The arrow itself is drawn in 2D (drawGizmo2D), because a line in Vulkan is
                    // exactly one physical pixel wide and is invisible on a phone screen.
                    float sx = 0, sy = 0;
                    if (projectPoint(tips[ax], sx, sy)) gizmoTips.push_back({ax, sx, sy, bx, by});
                }
            }
        }
    }
}

// Move/scale/rotate arrows in screen space: a thick shaft, a filled head and a dot on the pivot,
// so they stay readable at any camera distance and on any screen density.
void StudioApp::drawGizmo2D() {
    if (gizmoTips.empty() || runningLua || uiBatches.empty()) return;
    auto &v = uiBatches.back().verts;
    const float u = 1.5f / StudioFont::kAtlasSize;
    auto tri = [&](float ax, float ay, float bx, float by, float cx, float cy, uint32_t col) {
        v.push_back({ax, ay, u, u, col});
        v.push_back({bx, by, u, u, col});
        v.push_back({cx, cy, u, u, col});
    };
    float shaftHalf = std::max(1.6f, 1.1f * density);
    float headLen = std::max(9.0f, 7.0f * density);
    float headHalf = std::max(5.0f, 3.6f * density);
    for (const auto &gt : gizmoTips) {
        float dx = gt.sx - gt.bx, dy = gt.sy - gt.by;
        float len = std::hypot(dx, dy);
        if (len < 6.0f) continue;
        float ux = dx / len, uy = dy / len;
        float px = -uy, py = ux;
        uint32_t col = (gt.axis == 0) ? StudioFont::rgba(248, 88, 88, 255)
                     : (gt.axis == 1) ? StudioFont::rgba(70, 214, 110, 255)
                                      : StudioFont::rgba(80, 150, 255, 255);
        // Keep the head inside the shaft, so a short arrow still looks like an arrow.
        float hl = std::min(headLen, len * 0.6f);
        float hh = std::min(headHalf, len * 0.32f);
        float ex = gt.sx - ux * hl, ey = gt.sy - uy * hl;
        // shaft
        v.push_back({gt.bx + px * shaftHalf, gt.by + py * shaftHalf, u, u, col});
        v.push_back({ex + px * shaftHalf, ey + py * shaftHalf, u, u, col});
        v.push_back({ex - px * shaftHalf, ey - py * shaftHalf, u, u, col});
        v.push_back({gt.bx + px * shaftHalf, gt.by + py * shaftHalf, u, u, col});
        v.push_back({ex - px * shaftHalf, ey - py * shaftHalf, u, u, col});
        v.push_back({gt.bx - px * shaftHalf, gt.by - py * shaftHalf, u, u, col});
        // head
        tri(ex + px * hh, ey + py * hh, gt.sx, gt.sy, ex - px * hh, ey - py * hh, col);
    }
    if (!gizmoTips.empty()) {
        // Pivot dot, drawn once, in the middle of the axes.
        float cx = gizmoTips[0].bx, cy = gizmoTips[0].by;
        float r = std::max(3.5f, 2.4f * density);
        emitCircle(cx, cy, r, StudioFont::rgba(236, 236, 236, 235));
        emitCircle(cx, cy, r * 0.55f, StudioFont::rgba(30, 30, 30, 235));
    }
}

void StudioApp::renderLuaDrawOverlay(const Rect &area, bool applyClearColor) {
    if (last2DFrameJson.empty()) return;
    auto fToU8 = [](double v) -> uint8_t {
        return (uint8_t)std::clamp((int)std::lround(v * 255.0), 0, 255);
    };
    const JsonVal &j = last2DFrameVal;
    if (applyClearColor) {
        if (const JsonVal *cc = j.get("clear_color"); cc && cc->type == JsonVal::J_ARR && cc->arr.size() >= 3) {
            emitRect(area.x, area.y, area.w, area.h,
                     StudioFont::rgba(fToU8(cc->arr[0].num), fToU8(cc->arr[1].num), fToU8(cc->arr[2].num)));
        }
    }
    if (const JsonVal *cmds = j.get("draw_cmds"); cmds && cmds->type == JsonVal::J_ARR) {
        for (const auto &c : cmds->arr) {
            uint32_t col = StudioFont::rgba(255, 255, 255, 255);
            if (const JsonVal *ca = c.get("color"); ca && ca->type == JsonVal::J_ARR && ca->arr.size() >= 3) {
                uint8_t a = (ca->arr.size() >= 4) ? fToU8(ca->arr[3].num) : 255;
                col = StudioFont::rgba(fToU8(ca->arr[0].num), fToU8(ca->arr[1].num), fToU8(ca->arr[2].num), a);
            }
            const JsonVal *kv = c.get("kind");
            int kind = (kv && kv->type == JsonVal::J_NUM) ? (int)kv->num : -1;
            std::string ks = (kv && kv->type == JsonVal::J_STR) ? kv->str : "";
            float x = area.x + (float)c.d("x");
            float y = area.y + (float)c.d("y");
            float w = (float)c.d("w", 32.0);
            float h = (float)c.d("h", 32.0);
            float extra = (float)c.d("extra", 2.0);
            if (kind == 1 || ks == "rect") {
                emitRect(x, y, w, h, col);
            } else if (kind == 2 || ks == "circle") {
                float rad = (kv && kv->type == JsonVal::J_NUM) ? (w * 0.5f) : (float)c.d("radius", 6.0);
                emitCircle(x, y, rad, col);
            } else if (kind == 3 || ks == "text") {
                std::string txt = c.s("text");
                float sz = (kv && kv->type == JsonVal::J_NUM) ? w : (float)c.d("size", 18.0);
                int align = (int)c.d("align", 0);
                float tx = x;
                if (align == 1) tx -= font.measureWidth(txt, sz) * 0.5f;
                else if (align == 2) tx -= font.measureWidth(txt, sz);
                emitText(txt, tx, y, sz, col);
            } else if (kind == 4) {
                emitLine2D(x, y, area.x + w, area.y + h, extra, col);
            } else if (kind == 5) {
                emitRectOutline(x, y, w, h, extra, col);
            } else if (kind == 6) {
                emitCircleOutline(x, y, w * 0.5f, extra, col);
            } else if (kind == 7) {
                emitRoundRect(x, y, w, h, extra, col);
            }
        }
    }
    if (const JsonVal *ents = j.get("entities"); ents && ents->type == JsonVal::J_ARR) {
        for (const auto &e : ents->arr) {
            uint32_t col = StudioFont::rgba((uint8_t)e.d("r", 100), (uint8_t)e.d("g", 220), (uint8_t)e.d("b", 120));
            emitRect(area.x + (float)e.d("x"), area.y + (float)e.d("y"), (float)e.d("w", 16), (float)e.d("h", 16), col);
        }
    }
    if (const JsonVal *txts = j.get("texts"); txts && txts->type == JsonVal::J_ARR) {
        for (const auto &t : txts->arr) {
            uint32_t col = StudioFont::rgba((uint8_t)t.d("r", 255), (uint8_t)t.d("g", 255), (uint8_t)t.d("b", 255));
            emitText(t.s("text"), area.x + (float)t.d("x"), area.y + (float)t.d("y"), (float)t.d("size", 18), col);
        }
    }
}

void StudioApp::build2DScene(const Rect &area) {
    pushBatch(true, area);
    emitRect(area.x, area.y, area.w, area.h, StudioFont::rgba(18, 18, 18));
    if (last2DFrameJson.empty()) {
        emitTextCentered("2D Canvas - Tap Play to run " + currentProjectName, area, 12.0f * density, Col::muted());
        return;
    }
    renderLuaDrawOverlay(area, true);
}

void StudioApp::buildTopRibbon() {
    float fs = 8.8f * density;
    pushBatch(true, rTopTabs);
    emitRect(rTopTabs.x, rTopTabs.y, rTopTabs.w, rTopTabs.h, Col::bg());
    emitRect(rTopTabs.x, rTopTabs.y + rTopTabs.h - 1, rTopTabs.w, 1, Col::border());

    float cx = 4.0f * density;
    struct TabDef { RibbonTab t; const char *lbl; };
    TabDef tabs[] = {
        {RibbonTab::PROJECTS, "PROJECTS"},
        {RibbonTab::HOME, "HOME"},
        {RibbonTab::CREATE, "CREATE"},
        {RibbonTab::VIEW, "VIEW"},
        {RibbonTab::SCRIPTS, "SCRIPTS"}
    };
    float tw = std::min(74.0f * density, (rTopTabs.w - 8 * density) / 5.0f);
    for (auto &td : tabs) {
        bool act = (td.t == RibbonTab::PROJECTS) ? showProjectsTab : (!showProjectsTab && activeRibbon == td.t);
        Rect rt{cx, 2 * density, tw - 2 * density, rTopTabs.h - 4 * density};
        addBtn(rt, td.lbl, act ? Col::btnAct() : Col::bg(), act ? Col::text() : Col::muted(), 8.3f * density, [this, td]() {
            if (td.t == RibbonTab::PROJECTS) {
                showProjectsTab = true;
            } else {
                showProjectsTab = false;
                activeRibbon = td.t;
            }
        });
        cx += tw;
    }

    pushBatch(true, rRibbon);
    emitRect(rRibbon.x, rRibbon.y, rRibbon.w, rRibbon.h, Col::panel());
    emitRect(rRibbon.x, rRibbon.y + rRibbon.h - 1, rRibbon.w, 1, Col::border());

    float rx = 6.0f * density - ribbonScrollX;
    float ry = rRibbon.y + 3 * density;
    const float ribbonStartX = rx;
    float rh = rRibbon.h - 6 * density;
    auto ribBtn = [&](const std::string &lbl, bool act, uint32_t customBg, std::function<void()> cb) {
        float bw = std::max(38.0f * density, font.measureWidth(lbl, fs) + 12.0f * density);
        Rect r{rx, ry, bw, rh};
        uint32_t bg = customBg ? customBg : (act ? Col::btnAct() : Col::btn());
        addBtn(r, lbl, bg, Col::text(), fs, std::move(cb));
        rx += bw + 4 * density;
    };

    if (showProjectsTab) {
        ribBtn("+ 3D Example", false, Col::btnAct(), [this]() {
            promptTitle = "New 3D Example Name"; promptValue = "Demo3D"; promptTargetKey = "New3DExample";
            modal = ModalKind::TEXT_PROMPT;
        });
        ribBtn("+ 3D Scratch (Player)", false, 0, [this]() {
            promptTitle = "New 3D Scratch Name"; promptValue = "MyGame3D"; promptTargetKey = "New3DScratch";
            modal = ModalKind::TEXT_PROMPT;
        });
        ribBtn("+ 2D Canvas", false, 0, [this]() {
            promptTitle = "New 2D Project Name"; promptValue = "Game2D"; promptTargetKey = "New2D";
            modal = ModalKind::TEXT_PROMPT;
        });
        ribBtn("Import game", false, Col::btnAct(), [this]() {
            if (callbacks.importGame) {
                aiStatus = "Pick a .obsgame / .zip archive";
                callbacks.importGame();
            } else {
                appendOutput("Import is unavailable", Col::red());
            }
        });
        ribBtn("Save game", false, 0, [this]() {
            if (!callbacks.saveGame) {
                appendOutput("Save is unavailable", Col::red());
                return;
            }
            std::string target = currentProjectName;
            if (target.empty()) {
                appendOutput("Open a project first", Col::red());
                return;
            }
            appendOutput("Packing " + target + " ...", Col::muted());
            callbacks.saveGame(target);
        });
        ribBtn("Back to Scene", false, 0, [this]() { showProjectsTab = false; });
        return;
    }

    if (activeRibbon == RibbonTab::HOME) {
        if (runningLua) {
            ribBtn("Stop", false, Col::red(), [this]() { stopSim(); });
        } else {
            ribBtn("Play", false, Col::green(), [this]() { startSim(); });
        }
        ribBtn("Build APK", false, Col::btnAct(), [this]() {
            saveActiveScript();
            if (currentIs3D) scene.saveToFile(currentProjectDir + "/scene.json");
            modal = ModalKind::EXPORT;
        });
        {
            float bw = std::max(38.0f * density, font.measureWidth("AI", fs) + 14.0f * density);
            Rect r{rx, ry, bw, rh};
            addBtn(r, "AI", modal == ModalKind::AI ? Col::btnAct() : Col::btn(), Col::accent(), fs,
                   [this]() {
            if (!aiKeyLoaded) {
                aiKeyLoaded = true;
                if (callbacks.loadAiKey) aiKey = callbacks.loadAiKey();
            }
            if (aiChatProject != currentProjectName) aiLoadChat();
            if (currentIs3D) scene.saveToFile(currentProjectDir + "/scene.json");
            aiPromptFocused = false;
            modal = ModalKind::AI;
            });
            rx += bw + 4 * density;
        }
        ribBtn("Select", toolMode == ToolMode::SELECT, 0, [this]() { toolMode = ToolMode::SELECT; });
        ribBtn("Move", toolMode == ToolMode::MOVE, 0, [this]() { toolMode = ToolMode::MOVE; });
        ribBtn("Scale", toolMode == ToolMode::SCALE, 0, [this]() { toolMode = ToolMode::SCALE; });
        ribBtn("Rotate", toolMode == ToolMode::ROTATE, 0, [this]() { toolMode = ToolMode::ROTATE; });
        ribBtn("+ Node", false, 0, [this]() {
            insertParentId = selectedId;
            modal = ModalKind::INSERT;
        });
        auto groupWith = [this](const std::string &grpCls) {
            std::vector<std::string> ids = multiSelectedIds;
            if (ids.empty() && !selectedId.empty()) ids.push_back(selectedId);
            if (!ids.empty()) {
                std::string gid = scene.groupNodes(ids, grpCls);
                if (!gid.empty()) {
                    selectedId = gid;
                    multiSelectedIds.clear();
                    multiSelectMode = false;
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }
            }
        };
        ribBtn("Group Folder", false, 0, [groupWith]() { groupWith("Folder"); });
        ribBtn("Group Model", false, 0, [groupWith]() { groupWith("Model"); });
        ribBtn("Move To", false, 0, [this]() {
            if (!selectedId.empty() || !multiSelectedIds.empty()) modal = ModalKind::REPARENT;
        });
        if (auto *sn = selectedNode(); sn && sn->isGroup()) {
            ribBtn("Ungroup", false, 0, [this]() {
                if (scene.ungroupNode(selectedId)) {
                    selectedId.clear();
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }
            });
        }
        ribBtn("Color", false, 0, [this]() {
            if (auto *n = selectedNode()) {
                promptTargetKey.clear();
                syncWheelFromArgb(n->argbColor);
                modal = ModalKind::COLOR;
            }
        });
        ribBtn("Texture", false, 0, [this]() {
            if (auto *n = selectedNode(); n && n->isMeshNode() && callbacks.openTexturePicker) {
                callbacks.openTexturePicker(currentProjectName, n->id);
            }
        });
        ribBtn("+ glTF", false, 0, [this]() {
            if (callbacks.openModelPicker) callbacks.openModelPicker(currentProjectName, "");
        });
        ribBtn("Anim", showAnimator || animPlaying, 0, [this]() {
            if (showAnimator) { showAnimator = false; animPlaying = false; }
            else openAnimator(selectedNode());
        });
        ribBtn("Delete", false, 0, [this]() {
            if (!selectedId.empty() && scene.removeById(selectedId)) {
                selectedId.clear();
                scene.saveToFile(currentProjectDir + "/scene.json");
            }
        });
        ribBtn("Save", false, 0, [this]() {
            saveActiveScript();
            if (currentIs3D) scene.saveToFile(currentProjectDir + "/scene.json");
            appendOutput("Saved " + currentProjectName, Col::green());
        });
    } else if (activeRibbon == RibbonTab::CREATE) {
        auto quickAdd = [&](const std::string &cls) {
            SceneNode *parent = selectedNode();
            if (!parent || parent->isScript()) parent = scene.findService("World3D");
            if (auto *p = scene.createNode(parent, cls, cls + std::to_string(scene.nextId))) {
                selectedId = p->id;
                scene.saveToFile(currentProjectDir + "/scene.json");
            }
        };
        ribBtn("+ Box", false, 0, [quickAdd]() { quickAdd("Box"); });
        ribBtn("+ Wedge", false, 0, [quickAdd]() { quickAdd("Wedge"); });
        ribBtn("+ Sphere", false, 0, [quickAdd]() { quickAdd("Sphere"); });
        ribBtn("+ Cylinder", false, 0, [quickAdd]() { quickAdd("Cylinder"); });
        ribBtn("+ Plane", false, 0, [quickAdd]() { quickAdd("Plane"); });
        ribBtn("+ glTF Model", false, 0, [this]() {
            if (callbacks.openModelPicker) callbacks.openModelPicker(currentProjectName, "");
        });
        ribBtn("+ Model", false, 0, [quickAdd]() { quickAdd("Model"); });
        ribBtn("+ Folder", false, 0, [quickAdd]() { quickAdd("Folder"); });
        ribBtn("+ CollisionBox", false, 0, [quickAdd]() { quickAdd("CollisionBox"); });
        ribBtn("+ StaticBody3D", false, 0, [quickAdd]() { quickAdd("StaticBody3D"); });
        ribBtn("+ RigidBody3D", false, 0, [quickAdd]() { quickAdd("RigidBody3D"); });
        ribBtn("+ Camera3D", false, 0, [quickAdd]() { quickAdd("Camera3D"); });
        ribBtn("+ Light3D", false, 0, [quickAdd]() { quickAdd("PointLight3D"); });
    } else if (activeRibbon == RibbonTab::VIEW) {
        ribBtn("Explorer", showExplorer, 0, [this]() { showExplorer = !showExplorer; });
        ribBtn("Properties", showProperties, 0, [this]() { showProperties = !showProperties; });
        ribBtn("Output", showOutput, 0, [this]() { showOutput = !showOutput; });
        ribBtn("Grid", showGrid, 0, [this]() { showGrid = !showGrid; gfx.gridInGame = showGrid; saveGraphics(); });
        ribBtn("Shadows", showShadows, 0, [this]() { showShadows = !showShadows; });
        ribBtn("Sky", false, 0, [this]() {
            skyEditBot = false;
            if (auto *e = scene.findEnvironment()) syncWheelFromArgb(e->skyTopColor);
            modal = ModalKind::SKY;
        });
        ribBtn("Colliders", showColliders, 0, [this]() { showColliders = !showColliders; });
        ribBtn("Play:Cam3D", useCamera3DInPlay, 0, [this]() { useCamera3DInPlay = !useCamera3DInPlay; });
        ribBtn("Reset Cam", false, 0, [this]() {
            camTargetX = 0; camTargetY = 1.5f; camTargetZ = -3.0f; camYaw = 0.36f; camPitch = 0.34f; camDist = 28.0f;
        });
        ribBtn("Settings", false, 0, [this]() { modal = ModalKind::SETTINGS; });
    } else {
        ribBtn("Open Script...", false, Col::btnAct(), [this]() {
            scriptPickScroll = 0;
            modal = ModalKind::SCRIPTS;
        });
        ribBtn("New Script", false, 0, [this]() {
            if (auto *sss = scene.findService("Scripts")) {
                auto *s = scene.createNode(sss, "Script", "Script" + std::to_string(scene.nextId));
                if (s) {
                    s->scriptPath = "scripts/" + s->name + ".obs";
                    openScript(s->scriptPath);
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }
            } else {
                openScript("main.obs");
            }
        });
        for (const auto &sp : listScriptFiles()) {
            std::string label = sp;
            auto slash = label.find_last_of('/');
            if (slash != std::string::npos) label = label.substr(slash + 1);
            ribBtn(label, activeScript == sp, 0, [this, sp]() { openScript(sp); });
        }
        ribBtn("Settings & Fonts", false, 0, [this]() { modal = ModalKind::SETTINGS; });
    }

    // Remember how wide this ribbon page is and keep the scroll inside it, so the
    // strip can never be dragged past its content end.
    ribbonContentW = std::max(0.0f, (rx - ribbonStartX) + ribbonScrollX);
    float ribbonMaxScroll = std::max(0.0f, ribbonContentW - rRibbon.w + 8.0f * density);
    ribbonScrollX = std::clamp(ribbonScrollX, 0.0f, ribbonMaxScroll);
}

void StudioApp::buildDocTabs() {
    pushBatch(true, rDocTabs);
    emitRect(rDocTabs.x, rDocTabs.y, rDocTabs.w, rDocTabs.h, Col::bg());
    emitRect(rDocTabs.x, rDocTabs.y + rDocTabs.h - 1, rDocTabs.w, 1, Col::border());
    float fs = 8.3f * density;
    float x = rDocTabs.x + 2 * density;
    float h = rDocTabs.h - 2 * density;

    Rect rProj{x, rDocTabs.y + 1, 56 * density, h};
    addBtn(rProj, "Projects", showProjectsTab ? Col::header() : Col::bg(),
           showProjectsTab ? Col::accent() : Col::muted(), fs, [this]() {
               showProjectsTab = true;
               editorFocused = false;
               if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
               syncOrientation();
           });
    x += rProj.w + 2 * density;

    Rect rv{x, rDocTabs.y + 1, 66 * density, h};
    addBtn(rv, currentIs3D ? "3D Scene" : "2D Canvas", (!showProjectsTab && activeScript.empty()) ? Col::header() : Col::bg(),
           (!showProjectsTab && activeScript.empty()) ? Col::accent() : Col::muted(), fs, [this]() {
               saveActiveScript();
               showProjectsTab = false;
               activeScript.clear();
               editorFocused = false;
               if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
               syncOrientation();
           });
    x += rv.w + 2 * density;

    for (size_t i = 0; i < openScripts.size(); ++i) {
        std::string sp = openScripts[i];
        std::string shortName = sp;
        auto slash = shortName.find_last_of('/');
        if (slash != std::string::npos) shortName = shortName.substr(slash + 1);
        float w = std::max(52 * density, font.measureWidth(shortName, fs) + 20 * density);
        bool act = (!showProjectsTab && activeScript == sp);
        Rect rt{x, rDocTabs.y + 1, w - 15 * density, h};
        addBtn(rt, shortName, act ? Col::header() : Col::bg(), act ? Col::text() : Col::muted(), fs, [this, sp]() {
            openScript(sp);
        });
        Rect rxBtn{rt.x + rt.w, rDocTabs.y + 1, 15 * density, h};
        addBtn(rxBtn, "x", act ? Col::header() : Col::bg(), Col::muted(), fs, [this, sp]() {
            if (activeScript == sp) { saveActiveScript(); activeScript.clear(); syncOrientation(); }
            openScripts.erase(std::remove(openScripts.begin(), openScripts.end(), sp), openScripts.end());
        });
        x += w + 2 * density;
    }
}

void StudioApp::buildRightDock() {
    if (rRightDock.w <= 1.0f) return;
    float fs = 8.3f * density;
    float hdrH = 21.0f * density;
    float rowH = 18.0f * density;

    if (showExplorer && rExplorer.h > 1.0f) {
        pushBatch(true, rExplorer);
        emitRect(rExplorer.x, rExplorer.y, rExplorer.w, rExplorer.h, Col::panel());
        emitRect(rExplorer.x, rExplorer.y, 1, rExplorer.h, Col::border());
        emitRect(rExplorer.x, rExplorer.y, rExplorer.w, hdrH, Col::header());
        emitText("Scene Tree", rExplorer.x + 5 * density, rExplorer.y + 5 * density, fs, Col::text(), rExplorer.w - 60 * density);
        Rect rMulti{rExplorer.x + rExplorer.w - 56 * density, rExplorer.y + 2 * density, 30 * density, hdrH - 4 * density};
        addBtn(rMulti, "Mul", multiSelectMode ? Col::btnAct() : Col::btn(), Col::text(), 7.6f * density, [this]() {
            multiSelectMode = !multiSelectMode;
            if (!multiSelectMode) multiSelectedIds.clear();
        });
        Rect rAdd{rExplorer.x + rExplorer.w - 24 * density, rExplorer.y + 2 * density, 22 * density, hdrH - 4 * density};
        addBtn(rAdd, "+", Col::btn(), Col::accent(), 10.5f * density, [this]() {
            insertParentId = selectedId;
            modal = ModalKind::INSERT;
        });

        Rect listArea{rExplorer.x + 1, rExplorer.y + hdrH, rExplorer.w - 1, std::max(1.0f, rExplorer.h - hdrH)};
        pushBatch(true, listArea);

        // Reveal the current selection: expand every ancestor so a part picked in the
        // viewport shows up (highlighted) in the tree immediately.
        bool revealSelection = !selectedId.empty() && selectedId != lastAutoScrollSelection;
        if (revealSelection) {
            lastAutoScrollSelection = selectedId;
            std::function<bool(SceneNode &)> expandPath = [&](SceneNode &node) -> bool {
                if (node.id == selectedId) return true;
                for (auto &c : node.children) {
                    if (expandPath(c)) {
                        node.expanded = true;
                        return true;
                    }
                }
                return false;
            };
            for (auto &svc : scene.root.children) expandPath(svc);
        }

        struct Row { const SceneNode *n; int depth; };
        std::vector<Row> rows;
        std::function<void(const SceneNode &, int)> flatten = [&](const SceneNode &node, int d) {
            rows.push_back({&node, d});
            if (node.expanded) for (const auto &c : node.children) flatten(c, d + 1);
        };
        for (const auto &svc : scene.root.children) flatten(svc, 0);

        float maxScroll = std::max(0.0f, rows.size() * rowH - listArea.h);
        explorerScrollY = std::clamp(explorerScrollY, 0.0f, maxScroll);
        // Scroll to the revealed row exactly once per selection change: doing it every
        // frame would snap the list back while the user is dragging it.
        if (revealSelection) {
            for (size_t i = 0; i < rows.size(); ++i) {
                if (rows[i].n->id != selectedId) continue;
                float rowTop = (float)i * rowH;
                if (rowTop < explorerScrollY) explorerScrollY = rowTop;
                else if (rowTop + rowH > explorerScrollY + listArea.h) explorerScrollY = rowTop + rowH - listArea.h;
                explorerScrollY = std::clamp(explorerScrollY, 0.0f, maxScroll);
                break;
            }
        }
        float y = listArea.y - explorerScrollY;
        for (const auto &r : rows) {
            if (y + rowH >= listArea.y && y <= listArea.y + listArea.h) {
                bool mSel = std::find(multiSelectedIds.begin(), multiSelectedIds.end(), r.n->id) != multiSelectedIds.end();
                bool sel = (r.n->id == selectedId) || mSel;
                Rect rr{listArea.x, y, listArea.w, rowH};
                if (sel) emitRect(rr.x, rr.y, rr.w, rr.h, mSel ? StudioFont::rgba(74, 74, 74) : Col::selRow());
                float indent = (4 + r.depth * 8) * density;
                std::string prefix = r.n->children.empty() ? "  " : (r.n->expanded ? "v " : "> ");
                std::string lbl = prefix + r.n->name + (r.n->className == "Model" ? " [M]" : (r.n->className == "Folder" ? " [F]" : ""));
                uint32_t tc = sel ? Col::text() :
                    (r.n->isScript() ? Col::accent() :
                    (r.n->isGroup() ? StudioFont::rgba(216, 216, 216) :
                    (r.n->isCollisionNode() ? StudioFont::rgba(196, 196, 196) : Col::text())));
                emitText(lbl, rr.x + indent, rr.y + 3 * density, 8.0f * density, tc, rr.w - indent - 2);
                std::string nid = r.n->id;
                addHitBox(rr, [this, nid]() {
                    if (multiSelectMode) {
                        auto it = std::find(multiSelectedIds.begin(), multiSelectedIds.end(), nid);
                        if (it != multiSelectedIds.end()) multiSelectedIds.erase(it);
                        else multiSelectedIds.push_back(nid);
                        selectedId = nid;
                        return;
                    }
                    if (auto *node = scene.findById(nid)) {
                        if (selectedId == nid && !node->children.empty()) node->expanded = !node->expanded;
                        selectedId = nid;
                        if (node->isScript() && !node->scriptPath.empty()) openScript(node->scriptPath);
                        if (node->is3DNode()) {
                            camTargetX = node->posX; camTargetY = node->posY; camTargetZ = node->posZ;
                        }
                    }
                });
            }
            y += rowH;
        }
    }

    if (showProperties && rProperties.h > 1.0f) {
        pushBatch(true, rProperties);
        emitRect(rProperties.x, rProperties.y, rProperties.w, rProperties.h, Col::panel());
        emitRect(rProperties.x, rProperties.y, 1, rProperties.h, Col::border());
        emitRect(rProperties.x, rProperties.y, rProperties.w, hdrH, Col::header());
        emitText("Inspector", rProperties.x + 5 * density, rProperties.y + 5 * density, fs, Col::text());

        Rect pArea{rProperties.x + 1, rProperties.y + hdrH, rProperties.w - 1, std::max(1.0f, rProperties.h - hdrH)};
        pushBatch(true, pArea);
        SceneNode *n = selectedNode();
        if (!n) {
            emitText("No selection", pArea.x + 6 * density, pArea.y + 6 * density, fs, Col::muted());
            return;
        }
        struct Prop { std::string k, v; std::function<void()> onTap; };
        std::vector<Prop> props;
        props.push_back({"Name", n->name, [this, n]() {
            promptTitle = "Rename " + n->name; promptValue = n->name; promptTargetKey = "Rename";
            modal = ModalKind::TEXT_PROMPT;
        }});
        props.push_back({"Type", n->className, nullptr});
        if (n->is3DNode()) {
            props.push_back({"Position", fmtVec3(n->posX, n->posY, n->posZ), [this, n]() {
                promptTitle = "Position (X, Y, Z)"; promptValue = fmtVec3(n->posX, n->posY, n->posZ);
                promptTargetKey = "Position"; modal = ModalKind::TEXT_PROMPT;
            }});
            props.push_back({"Size", fmtVec3(n->sizeX, n->sizeY, n->sizeZ), [this, n]() {
                promptTitle = "Size (X, Y, Z)"; promptValue = fmtVec3(n->sizeX, n->sizeY, n->sizeZ);
                promptTargetKey = "Size"; modal = ModalKind::TEXT_PROMPT;
            }});
            props.push_back({"Rotation", fmtVec3(n->rotX, n->rotY, n->rotZ), [this, n]() {
                promptTitle = "Rotation (X, Y, Z)"; promptValue = fmtVec3(n->rotX, n->rotY, n->rotZ);
                promptTargetKey = "Rotation"; modal = ModalKind::TEXT_PROMPT;
            }});
        }
        if (n->isMeshNode()) {
            if (n->className == "GltfModel") {
                std::string mLbl = n->modelPath.empty() ? "None (Pick .glb/.gltf)" : n->modelPath;
                if (auto sl = mLbl.find_last_of('/'); sl != std::string::npos) mLbl = mLbl.substr(sl + 1);
                props.push_back({"Model File", mLbl, [this, n]() {
                    if (callbacks.openModelPicker) callbacks.openModelPicker(currentProjectName, n->id);
                }});
                if (GltfModelAsset *gm = getOrLoadGltf(n->modelPath)) {
                    std::string clipLbl = "None";
                    if (n->modelAnimIndex >= 0 && n->modelAnimIndex < (int)gm->animations.size()) {
                        clipLbl = gm->animations[(size_t)n->modelAnimIndex].name;
                    }
                    props.push_back({"glTF Clip", clipLbl + " (" + std::to_string(gm->animations.size()) + ")", [this, n]() {
                        openAnimator(n);
                    }});
                }
            } else {
                props.push_back({"Mesh", n->shape(), [this]() { modal = ModalKind::SHAPE; }});
                props.push_back({"Segments", std::to_string(n->segments), [this, n]() {
                    promptTitle = "Polygon Segments (6..64)"; promptValue = std::to_string(n->segments);
                    promptTargetKey = "Segments"; modal = ModalKind::TEXT_PROMPT;
                }});
                if (n->shape() == "Box" || n->shape() == "Plane") {
                    props.push_back({"Roundness", fmtNum(n->cornerRadius), [this, n]() {
                        promptTitle = "Corner Radius (0..0.48)"; promptValue = fmtNum(n->cornerRadius);
                        promptTargetKey = "CornerRadius"; modal = ModalKind::TEXT_PROMPT;
                    }});
                }
            }
            props.push_back({"Color", "#", [this, n]() {
                promptTargetKey.clear();
                syncWheelFromArgb(n->argbColor);
                modal = ModalKind::COLOR;
            }});
            std::string texLbl = n->texturePath.empty() ? "None (Pick)" : n->texturePath;
            if (auto sl = texLbl.find_last_of('/'); sl != std::string::npos) texLbl = texLbl.substr(sl + 1);
            props.push_back({"Texture", texLbl, [this, n]() {
                if (callbacks.openTexturePicker) callbacks.openTexturePicker(currentProjectName, n->id);
            }});
            if (!n->texturePath.empty()) {
                props.push_back({"Clear Tex", "Remove", [this, n]() {
                    n->texturePath.clear();
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }});
            }
            props.push_back({"Visible", n->visible ? "true" : "false", [this, n]() {
                n->visible = !n->visible; scene.saveToFile(currentProjectDir + "/scene.json");
            }});
            props.push_back({"CastShadow", n->castShadow ? "true" : "false", [this, n]() {
                n->castShadow = !n->castShadow; scene.saveToFile(currentProjectDir + "/scene.json");
            }});
            props.push_back({"Transp", fmtNum(n->transparency), [this, n]() {
                promptTitle = "Transparency (0..1)"; promptValue = fmtNum(n->transparency);
                promptTargetKey = "Transparency"; modal = ModalKind::TEXT_PROMPT;
            }});
        }
        if (n->is3DNode()) {
            if (n->className == "GltfModel") {
                props.push_back({"AnimAuto", n->animAutoPlay ? "true" : "false", [this, n]() {
                    n->animAutoPlay = !n->animAutoPlay;
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }});
                props.push_back({"AnimLoop", n->animLoop ? "true" : "false", [this, n]() {
                    n->animLoop = !n->animLoop;
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }});
            } else {
                std::string animLbl = n->animPath.empty() ? "None (Pick File)" : n->animPath;
                auto sl = animLbl.find_last_of('/');
                if (sl != std::string::npos) animLbl = animLbl.substr(sl + 1);
                props.push_back({"Animation", animLbl, [this, n]() { openAnimator(n); }});
                if (!n->animPath.empty()) {
                    props.push_back({"AnimAuto", n->animAutoPlay ? "true" : "false", [this, n]() {
                        n->animAutoPlay = !n->animAutoPlay;
                        scene.saveToFile(currentProjectDir + "/scene.json");
                    }});
                }
            }
        }
        if (n->isGroup()) {
            // Containers can own a clip that plays on their parts, but they are not
            // keyframable themselves (Roblox: folders/models have no animation track).
            std::string clipLbl = n->animPath.empty() ? "None (Pick File)" : n->animPath;
            auto sl = clipLbl.find_last_of('/');
            if (sl != std::string::npos) clipLbl = clipLbl.substr(sl + 1);
            props.push_back({"Model Clip", clipLbl, [this, n]() { openAnimator(n); }});
            if (!n->animPath.empty()) {
                props.push_back({"AnimAuto", n->animAutoPlay ? "true" : "false", [this, n]() {
                    n->animAutoPlay = !n->animAutoPlay;
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }});
            }
            props.push_back({"Animate", "container - pick a part", [this]() {
                appendOutput("Folders and models cannot be animated - select a part inside.", Col::muted());
            }});
        }
        if (n->isMeshNode() || n->isCollisionNode()) {
            props.push_back({"Collidable", n->collidable ? "true" : "false", [this, n]() {
                n->collidable = !n->collidable; scene.saveToFile(currentProjectDir + "/scene.json");
            }});
            props.push_back({"Static", n->staticBody ? "true" : "false", [this, n]() {
                n->staticBody = !n->staticBody; scene.saveToFile(currentProjectDir + "/scene.json");
            }});
            if (!n->staticBody || n->className == "RigidBody3D") {
                props.push_back({"Mass", fmtNum(n->mass), [this, n]() {
                    promptTitle = "Mass (kg)"; promptValue = fmtNum(n->mass);
                    promptTargetKey = "Mass"; modal = ModalKind::TEXT_PROMPT;
                }});
                props.push_back({"Gravity", fmtNum(n->gravityScale), [this, n]() {
                    promptTitle = "Gravity Scale"; promptValue = fmtNum(n->gravityScale);
                    promptTargetKey = "Gravity"; modal = ModalKind::TEXT_PROMPT;
                }});
            }
        }
        if (n->className == "Camera3D") {
            props.push_back({"FOV", fmtNum(n->fov), [this, n]() {
                promptTitle = "Camera3D FOV"; promptValue = fmtNum(n->fov);
                promptTargetKey = "FOV"; modal = ModalKind::TEXT_PROMPT;
            }});
        } else if (n->className == "DirectionalLight3D" || n->className == "PointLight3D") {
            props.push_back({"Energy", fmtNum(n->energy), [this, n]() {
                promptTitle = "Light Energy"; promptValue = fmtNum(n->energy);
                promptTargetKey = "Energy"; modal = ModalKind::TEXT_PROMPT;
            }});
        } else if (n->isScript()) {
            props.push_back({"Open Code", "Edit Script", [this, n]() { openScript(n->scriptPath); }});
            props.push_back({"Path", n->scriptPath, [this, n]() { openScript(n->scriptPath); }});
            props.push_back({"Disabled", n->disabled ? "true" : "false", [this, n]() {
                n->disabled = !n->disabled; scene.saveToFile(currentProjectDir + "/scene.json");
            }});
        } else if (n->className == "Environment" || n->className == "Lighting") {
            props.push_back({"Sky Preset", n->skyPreset, [this, n]() {
                skyEditBot = false;
                syncWheelFromArgb(n->skyTopColor);
                modal = ModalKind::SKY;
            }});
            props.push_back({"Sky Top", fmtHexColor(n->skyTopColor), [this, n]() {
                promptTargetKey = "SkyTop";
                syncWheelFromArgb(n->skyTopColor);
                modal = ModalKind::COLOR;
            }});
            props.push_back({"Sky Horizon", fmtHexColor(n->skyBotColor), [this, n]() {
                promptTargetKey = "SkyBot";
                syncWheelFromArgb(n->skyBotColor);
                modal = ModalKind::COLOR;
            }});
            props.push_back({"ClockTime", fmtNum(n->clockTime), [this, n]() {
                promptTitle = "ClockTime (0..24)"; promptValue = fmtNum(n->clockTime);
                promptExtra.clear(); promptTargetKey = "ClockTime"; modal = ModalKind::TEXT_PROMPT;
            }});
            {
                std::string skyTex = n->skyTexture;
                auto sl = skyTex.find_last_of('/');
                if (sl != std::string::npos) skyTex = skyTex.substr(sl + 1);
                if (skyTex.empty()) skyTex = "none (gradient)";
                props.push_back({"Sky Image", skyTex, [this, n]() {
                    if (callbacks.openTexturePicker) callbacks.openTexturePicker(currentProjectName, n->id);
                }});
                props.push_back({"Sky Rotation", fmtNum(n->skyTextureRotation) + "\xC2\xB0", [this, n]() {
                    n->skyTextureRotation = std::fmod(n->skyTextureRotation + 15.0f, 360.0f);
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }});
            }
        } else if (n->isUi()) {
            props.push_back({"Text", n->text, [this, n]() {
                promptTitle = "Label Text"; promptValue = n->text;
                promptTargetKey = "Text"; modal = ModalKind::TEXT_PROMPT;
            }});
        }

        float maxScroll = std::max(0.0f, props.size() * rowH - pArea.h);
        propsScrollY = std::clamp(propsScrollY, 0.0f, maxScroll);
        float y = pArea.y - propsScrollY;
        float splitX = pArea.x + pArea.w * 0.45f;
        for (const auto &p : props) {
            if (y + rowH >= pArea.y && y <= pArea.y + pArea.h) {
                Rect pr{pArea.x, y, pArea.w, rowH};
                emitRect(pr.x, pr.y + rowH - 1, pr.w, 1, Col::border());
                emitText(p.k, pr.x + 4 * density, pr.y + 3 * density, 7.8f * density, Col::muted(), splitX - pr.x - 4);
                if (p.k == "Color") {
                    emitRect(splitX + 2, pr.y + 3 * density, 24 * density, rowH - 6 * density, Col::argbToUi(n->argbColor));
                } else if (p.k == "Sky Top") {
                    emitRect(splitX + 2, pr.y + 3 * density, 24 * density, rowH - 6 * density, Col::argbToUi(n->skyTopColor));
                } else if (p.k == "Sky Horizon") {
                    emitRect(splitX + 2, pr.y + 3 * density, 24 * density, rowH - 6 * density, Col::argbToUi(n->skyBotColor));
                } else {
                    emitText(p.v, splitX + 2, pr.y + 3 * density, 7.8f * density,
                             p.onTap ? Col::text() : Col::muted(), pr.x + pr.w - splitX - 4);
                }
                if (p.onTap) addHitBox(pr, p.onTap);
            }
            y += rowH;
        }
    }
}

void StudioApp::buildAnimatorDock(const Rect &area) {
    rAnimTrack = {0, 0, 0, 0};
    pushBatch(true, area);
    emitRect(area.x, area.y, area.w, area.h, Col::panel());
    emitRect(area.x, area.y, area.w, 1, Col::border());

    float pad = 4.0f * density;
    float hdrH = 22.0f * density;
    float fs = 7.8f * density;
    emitRect(area.x, area.y, area.w, hdrH, Col::header());
    emitRect(area.x, area.y + hdrH - 1, area.w, 1, Col::border());

    SceneNode *tn = animOwner();
    GltfModelAsset *gm = (tn && tn->className == "GltfModel" && !tn->modelPath.empty())
        ? getOrLoadGltf(tn->modelPath) : nullptr;
    if (gm && !gm->nodes.empty()) {
        animBoneNodeIdx = std::clamp(animBoneNodeIdx, 0, (int)gm->nodes.size() - 1);
    }

    std::string targetName = tn ? tn->name : "None";
    if (tn && tn->isGroup()) targetName += " (model)";
    std::string fileLbl;
    if (gm) {
        fileLbl = (tn->modelAnimIndex >= 0 && tn->modelAnimIndex < (int)gm->animations.size())
            ? gm->animations[(size_t)tn->modelAnimIndex].name : "No glTF clip";
    } else if (!activeAnimFile.empty()) {
        fileLbl = activeAnimFile;
        if (auto sl = fileLbl.find_last_of('/'); sl != std::string::npos) fileLbl = fileLbl.substr(sl + 1);
    } else {
        fileLbl = "No clip";
    }

    float bx = area.x + pad;
    float by = area.y + 2 * density;
    float bh = hdrH - 4 * density;
    float infoW = std::min(150.0f * density, area.w * 0.30f);
    emitText("Anim: " + targetName + " [" + fileLbl + "]", bx, area.y + 5 * density, fs, Col::text(), infoW);
    bx += infoW + pad;

    auto topBtn = [&](const std::string &lbl, bool act, std::function<void()> cb) {
        float w = std::max(34.0f * density, font.measureWidth(lbl, fs) + 10.0f * density);
        if (bx + w > area.x + area.w - 44 * density) return;
        addBtn({bx, by, w, bh}, lbl, act ? Col::btnAct() : Col::btn(), Col::text(), fs, std::move(cb));
        bx += w + 3 * density;
    };

    if (gm) {
        topBtn("+ Clip", false, [this]() {
            promptTitle = "New glTF Clip Name";
            promptValue = "Clip_" + std::to_string(scene.nextId);
            promptTargetKey = "NewGltfClip";
            modal = ModalKind::TEXT_PROMPT;
        });
        topBtn(animPlaying ? "Pause" : "Play", animPlaying, [this, tn, gm]() {
            if (animPlaying) animPlaying = false;
            else if (tn->modelAnimIndex >= 0 && tn->modelAnimIndex < (int)gm->animations.size()) {
                float dur = gm->animations[(size_t)tn->modelAnimIndex].duration;
                if (dur > 1e-4f) {
                    if (animTime >= dur) animTime = 0.0f;
                    animPlaying = true;
                }
            }
        });
        topBtn(tn->animLoop ? "Loop:ON" : "Loop:OFF", tn->animLoop, [this, tn]() {
            tn->animLoop = !tn->animLoop;
            scene.saveToFile(currentProjectDir + "/scene.json");
        });
        topBtn("+ Key", false, [this, tn, gm]() {
            if (gm->nodes.empty()) return;
            if (tn->modelAnimIndex < 0 || tn->modelAnimIndex >= (int)gm->animations.size()) {
                tn->modelAnimIndex = gm->addAnimationClip("Clip_0");
            }
            float tr[3], rq[4], sc[3];
            gm->sampleNodeTRS(tn->modelAnimIndex, animBoneNodeIdx, animTime, tr, rq, sc);
            gm->setNodeKeyframe(tn->modelAnimIndex, animBoneNodeIdx, animTime, tr, rq, sc);
            gm->saveAnimationsToFile();
            tn->animAutoPlay = true;
            scene.saveToFile(currentProjectDir + "/scene.json");
            animTime += 0.4f;
        });
        topBtn("Del Key", false, [this, tn, gm]() {
            if (tn->modelAnimIndex >= 0 && tn->modelAnimIndex < (int)gm->animations.size()) {
                gm->removeKeyframeNear(tn->modelAnimIndex, animBoneNodeIdx, animTime);
                gm->saveAnimationsToFile();
            }
        });
        topBtn("t-", false, [this]() {
            animPlaying = false;
            animTime = std::max(0.0f, animTime - 0.25f);
        });
        topBtn("t+", false, [this, tn, gm]() {
            animPlaying = false;
            float dur = (tn->modelAnimIndex >= 0 && tn->modelAnimIndex < (int)gm->animations.size())
                ? gm->animations[(size_t)tn->modelAnimIndex].duration : 2.0f;
            animTime = std::min(std::max(4.0f, dur + 1.0f), animTime + 0.25f);
        });
    } else {
        topBtn("New", false, [this]() {
            promptTitle = "New Animation Name";
            promptValue = "anim_" + std::to_string(scene.nextId);
            promptTargetKey = "NewAnim";
            modal = ModalKind::TEXT_PROMPT;
        });
        topBtn("Save", false, [this]() {
            if (activeAnimFile.empty()) {
                appendOutput("Nothing to save yet - add a part track first.", Col::muted());
                return;
            }
            animSaveActive();
            appendOutput("Saved " + activeAnimFile, Col::muted());
        });
        topBtn(animPlaying ? "Pause" : "Play", animPlaying, [this]() {
            if (animPlaying) {
                animPlaying = false;
                return;
            }
            if (activeAnim.empty()) {
                appendOutput("Add a part track first (folders cannot be animated).", Col::muted());
                return;
            }
            if (animTime >= activeAnim.duration()) animTime = 0.0f;
            animPlaying = true;
        });
        topBtn(activeAnim.loop ? "Loop:ON" : "Loop:OFF", activeAnim.loop, [this]() {
            activeAnim.loop = !activeAnim.loop;
            animSaveActive();
        });
    }
    addBtn({area.x + area.w - 40 * density, by, 36 * density, bh}, "Close", Col::btn(), Col::muted(), fs, [this]() {
        animPlaying = false;
        animAutoKeyDirty = false;
        animSaveActive();
        showAnimator = false;
    });

    // Body: left = clip list, right = tracks + timeline
    Rect body{area.x, area.y + hdrH, area.w, std::max(24.0f, area.h - hdrH)};
    float listW = std::min(130.0f * density, body.w * 0.28f);
    Rect fileRect{body.x, body.y, listW, body.h};
    Rect tlRect{body.x + listW, body.y, body.w - listW, body.h};

    pushBatch(true, fileRect);
    emitRect(fileRect.x + fileRect.w - 1, fileRect.y, 1, fileRect.h, Col::border());
    float fy = fileRect.y + 3 * density;
    if (gm) {
        for (size_t ci = 0; ci < gm->animations.size(); ++ci) {
            if (fy + 18 * density > fileRect.y + fileRect.h) break;
            bool sel = (tn->modelAnimIndex == (int)ci);
            addBtn({fileRect.x + 3 * density, fy, fileRect.w - 6 * density, 16 * density},
                   gm->animations[ci].name, sel ? Col::btnAct() : Col::btn(), Col::text(), 7.3f * density, [this, tn, ci]() {
                       tn->modelAnimIndex = (int)ci;
                       animTime = 0.0f;
                       animPlaying = false;
                       scene.saveToFile(currentProjectDir + "/scene.json");
                   });
            fy += 18 * density;
        }
        if (gm->animations.empty()) {
            emitText("Tap + Clip", fileRect.x + 4 * density, fy + 2 * density, 7.3f * density, Col::muted(), fileRect.w - 8 * density);
        }
    } else {
        auto files = listAnimationFiles();
        for (const auto &fp : files) {
            if (fy + 18 * density > fileRect.y + fileRect.h) break;
            std::string fn = fp;
            if (auto sl = fn.find_last_of('/'); sl != std::string::npos) fn = fn.substr(sl + 1);
            bool sel = (fp == activeAnimFile);
            addBtn({fileRect.x + 3 * density, fy, fileRect.w - 6 * density, 16 * density}, fn,
                   sel ? Col::btnAct() : Col::btn(), Col::text(), 7.3f * density, [this, fp]() {
                       activeAnimFile = fp;
                       AnimDoc loaded;
                       if (AnimDoc::loadFromFile(currentProjectDir + "/" + fp, loaded)) activeAnim = std::move(loaded);
                       else activeAnim = AnimDoc{};
                       animDocCache[fp] = activeAnim;
                       animTrackIdx = 0;
                       animTime = 0.0f;
                       animPlaying = false;
                       if (SceneNode *o = animOwner()) {
                           o->animPath = fp;
                           o->animAutoPlay = true;
                           o->animLoop = activeAnim.loop;
                           scene.saveToFile(currentProjectDir + "/scene.json");
                       }
                       animApplyActive(0.0f);
                   });
            fy += 18 * density;
        }
        if (files.empty()) {
            emitText("Tap New", fileRect.x + 4 * density, fy + 2 * density, 7.3f * density, Col::muted(), fileRect.w - 8 * density);
        }
    }

    pushBatch(true, tlRect);
    if (gm) {
        float curDur = (tn->modelAnimIndex >= 0 && tn->modelAnimIndex < (int)gm->animations.size())
            ? gm->animations[(size_t)tn->modelAnimIndex].duration : 0.0f;
        float maxT = std::max(2.5f, curDur);
        float rx = tlRect.x + pad;
        float row1Y = tlRect.y + 3 * density;
        std::string boneName = gm->nodes.empty() ? "No nodes" : gm->nodes[(size_t)animBoneNodeIdx].name;
        addBtn({rx, row1Y, 18 * density, 16 * density}, "<", Col::btn(), Col::text(), 7.5f * density, [this, gm]() {
            if (!gm->nodes.empty()) animBoneNodeIdx = (animBoneNodeIdx + (int)gm->nodes.size() - 1) % (int)gm->nodes.size();
        });
        float bnW = std::min(100.0f * density, tlRect.w * 0.25f);
        emitText("Bone: " + boneName, rx + 21 * density, row1Y + 2 * density, 7.3f * density, Col::text(), bnW);
        addBtn({rx + 23 * density + bnW, row1Y, 18 * density, 16 * density}, ">", Col::btn(), Col::text(), 7.5f * density, [this, gm]() {
            if (!gm->nodes.empty()) animBoneNodeIdx = (animBoneNodeIdx + 1) % (int)gm->nodes.size();
        });

        float rotBx = rx + 46 * density + bnW;
        struct RotCmd { const char *lbl; int axis; float deg; };
        static const RotCmd rCmds[] = {{"RX-",0,-15},{"RX+",0,15},{"RY-",1,-15},{"RY+",1,15},{"RZ-",2,-15},{"RZ+",2,15}};
        float rbw = 26 * density;
        for (int i = 0; i < 6; ++i) {
            if (rotBx + rbw > tlRect.x + tlRect.w - pad) break;
            addBtn({rotBx, row1Y, rbw, 16 * density}, rCmds[i].lbl, Col::btn(), Col::text(), 7.0f * density, [this, tn, gm, i]() {
                if (gm->nodes.empty()) return;
                if (tn->modelAnimIndex < 0 || tn->modelAnimIndex >= (int)gm->animations.size()) {
                    tn->modelAnimIndex = gm->addAnimationClip("Clip_0");
                }
                float tr[3], rq[4], sc[3];
                gm->sampleNodeTRS(tn->modelAnimIndex, animBoneNodeIdx, animTime, tr, rq, sc);
                float ex = 0, ey = 0, ez = 0;
                GltfModelAsset::eulerDegFromQuat(rq, ex, ey, ez);
                if (rCmds[i].axis == 0) ex += rCmds[i].deg;
                else if (rCmds[i].axis == 1) ey += rCmds[i].deg;
                else ez += rCmds[i].deg;
                GltfModelAsset::quatFromEulerDeg(ex, ey, ez, rq);
                gm->setNodeKeyframe(tn->modelAnimIndex, animBoneNodeIdx, animTime, tr, rq, sc);
                gm->saveAnimationsToFile();
                tn->animAutoPlay = true;
                scene.saveToFile(currentProjectDir + "/scene.json");
            });
            rotBx += rbw + 2 * density;
        }

        float row2Y = tlRect.y + 22 * density;
        emitText("t=" + fmtNum(animTime) + "s / " + fmtNum(maxT) + "s",
                 tlRect.x + pad, row2Y, 7.4f * density, Col::muted(), tlRect.w - pad * 2);

        Rect track{tlRect.x + pad, tlRect.y + 36 * density, std::max(40.0f, tlRect.w - pad * 2), 24 * density};
        emitRect(track.x, track.y, track.w, track.h, Col::bg());
        emitRectOutline(track.x, track.y, track.w, track.h, 1.0f, Col::border());
        float prog = std::clamp(animTime / maxT, 0.0f, 1.0f);
        emitRect(track.x, track.y, track.w * prog, track.h, StudioFont::rgba(52, 52, 52, 180));
        emitRect(track.x + track.w * prog - 1.5f * density, track.y, 3.0f * density, track.h, Col::accent());
        for (int sg = 0; sg < 8; ++sg) {
            float sw = track.w / 8.0f;
            addHitBox({track.x + sg * sw, track.y, sw, track.h}, [this, sg, maxT]() {
                animPlaying = false;
                animTime = ((float)sg + 0.5f) / 8.0f * maxT;
            });
        }
        if (tn->modelAnimIndex >= 0 && tn->modelAnimIndex < (int)gm->animations.size()) {
            for (const auto &ch : gm->animations[(size_t)tn->modelAnimIndex].channels) {
                if (ch.targetNode != animBoneNodeIdx) continue;
                for (const auto &kf : ch.keys) {
                    float u = std::clamp(kf.t / maxT, 0.0f, 1.0f);
                    emitRect(track.x + u * track.w - 2 * density, track.y + 3 * density, 4 * density, track.h - 6 * density, Col::text());
                }
                break;
            }
        }
        return;
    }

    // ---- multi-track clip editor -------------------------------------------
    float toolbarY = tlRect.y + 3 * density;
    float tbH = 16 * density;
    float tx = tlRect.x + pad;
    float tfs = 7.3f * density;
    auto toolBtn = [&](const std::string &lbl, bool act, std::function<void()> cb) {
        float w = std::max(30.0f * density, font.measureWidth(lbl, tfs) + 8.0f * density);
        if (tx + w > tlRect.x + tlRect.w - pad) return;
        addBtn({tx, toolbarY, w, tbH}, lbl, act ? Col::btnAct() : Col::btn(), Col::text(), tfs, std::move(cb));
        tx += w + 2 * density;
    };
    toolBtn("+ Part", false, [this]() { animAddTrackForSelection(); });
    toolBtn("+ Key", false, [this]() { animCaptureKey(); });
    toolBtn("Del", false, [this]() { animDeleteKey(); });
    toolBtn("- Trk", false, [this]() {
        if (activeAnim.tracks.empty()) return;
        int idx = std::clamp(animTrackIdx, 0, (int)activeAnim.tracks.size() - 1);
        activeAnim.tracks.erase(activeAnim.tracks.begin() + idx);
        animTrackIdx = std::max(0, idx - 1);
        animSaveActive();
    });
    toolBtn("Len-", false, [this]() {
        if (activeAnim.tracks.empty()) return;
        activeAnim.length = std::max(0.5f, std::max(activeAnim.duration(), activeAnim.length) - 0.5f);
        animSaveActive();
    });
    toolBtn("Len+", false, [this]() {
        activeAnim.length = std::max(activeAnim.duration(), activeAnim.length) + 0.5f;
        animSaveActive();
    });
    toolBtn("FPS " + std::to_string(activeAnim.fps), false, [this]() {
        promptTitle = "Animation FPS (1..240)";
        promptValue = std::to_string(activeAnim.fps);
        promptTargetKey = "AnimFps";
        modal = ModalKind::TEXT_PROMPT;
    });
    toolBtn("Len " + fmtNum(activeAnim.length) + "s", false, [this]() {
        promptTitle = "Animation Length (seconds)";
        promptValue = fmtNum(std::max(0.5f, activeAnim.length));
        promptTargetKey = "AnimLen";
        modal = ModalKind::TEXT_PROMPT;
    });
    toolBtn(animAutoKey ? "AutoKey:ON" : "AutoKey:OFF", animAutoKey, [this]() {
        animAutoKey = !animAutoKey;
    });

    int ntracks = (int)activeAnim.tracks.size();
    if (ntracks > 0) animTrackIdx = std::clamp(animTrackIdx, 0, ntracks - 1);
    else animTrackIdx = 0;
    std::string trkName = ntracks > 0 ? activeAnim.tracks[(size_t)animTrackIdx].nodeName : "no track";
    int keyCount = ntracks > 0 ? (int)activeAnim.tracks[(size_t)animTrackIdx].keys.size() : 0;
    float maxT = std::max(2.5f, activeAnim.duration());

    int curFrame = (int)std::lround(animTime * (float)std::max(1, activeAnim.fps));
    emitText("t=" + fmtNum(animTime) + "s  f" + std::to_string(curFrame) + "/" +
                 std::to_string(std::max(1, activeAnim.frameCount())) + " @ " +
                 std::to_string(activeAnim.fps) + "fps   track: " + trkName +
                 "   keys: " + std::to_string(keyCount),
             tlRect.x + pad, tlRect.y + 22 * density, 7.4f * density, Col::muted(), tlRect.w - pad * 2);

    float chipY = tlRect.y + 33 * density;
    float chipH = 16 * density;
    float chipX = tlRect.x + pad;
    for (int i = 0; i < ntracks; ++i) {
        const auto &tr = activeAnim.tracks[(size_t)i];
        float w = std::max(40.0f * density, font.measureWidth(tr.nodeName, 7.2f * density) + 10.0f * density);
        if (chipX + w > tlRect.x + tlRect.w - pad) break;
        int idx = i;
        addBtn({chipX, chipY, w, chipH}, tr.nodeName,
               i == animTrackIdx ? Col::btnAct() : Col::btn(), Col::text(), 7.2f * density, [this, idx]() {
                   animTrackIdx = idx;
                   if (idx >= 0 && idx < (int)activeAnim.tracks.size()) {
                       const std::string nid = activeAnim.tracks[(size_t)idx].nodeId;
                       if (auto *n = scene.findById(nid)) {
                           selectedId = n->id;
                           camTargetX = n->posX; camTargetY = n->posY; camTargetZ = n->posZ;
                       }
                   }
               });
        chipX += w + 3 * density;
    }
    if (ntracks == 0) {
        emitText("Select a part, then tap + Part (folders/models cannot be animated)",
                 tlRect.x + pad, chipY + 3 * density, 7.3f * density, Col::muted(), tlRect.w - pad * 2);
    }

    float tlY = chipY + chipH + 6 * density;
    Rect track{tlRect.x + pad, tlY, std::max(40.0f, tlRect.w - pad * 2), 26 * density};
    float avail = tlRect.y + tlRect.h - track.y - 2 * density;
    if (track.h > avail) track.h = std::max(10.0f, avail);
    if (track.h <= 8.0f) return;

    emitRect(track.x, track.y, track.w, track.h, Col::bg());
    emitRectOutline(track.x, track.y, track.w, track.h, 1.0f, Col::border());
    float prog = std::clamp(animTime / maxT, 0.0f, 1.0f);
    emitRect(track.x, track.y, track.w * prog, track.h, StudioFont::rgba(52, 52, 52, 180));
    emitRect(track.x + track.w * prog - 1.5f * density, track.y, 3.0f * density, track.h, Col::accent());

    // The whole bar is a scrub surface (touchMode 14 in onTouch): drag anywhere on it and
    // the playhead follows with frame snapping, so 1.14s is reachable by hand.
    rAnimTrack = track;
    animScrubMaxT = maxT;
    addHitBox({track.x, track.y, track.w, track.h}, [this]() {
        // The move handler already applied the time; a tap keeps the scrubbed position.
    });

    if (ntracks > 0) {
        const auto &keys = activeAnim.tracks[(size_t)animTrackIdx].keys;
        for (const auto &kf : keys) {
            float u = std::clamp(kf.t / maxT, 0.0f, 1.0f);
            bool near = std::fabs(kf.t - animTime) < 0.08f;
            emitRect(track.x + u * track.w - 2.0f * density, track.y + 2 * density,
                     4.0f * density, track.h - 4 * density, near ? Col::accent() : Col::text());
        }
        float ky = track.y + track.h + 3 * density;
        float kx = track.x;
        for (size_t i = 0; i < keys.size(); ++i) {
            if (ky + 16 * density > tlRect.y + tlRect.h) break;
            std::string kl = fmtNum(keys[i].t) + "s";
            float kw = std::max(28.0f * density, font.measureWidth(kl, 7.2f * density) + 8 * density);
            if (kx + kw > tlRect.x + tlRect.w - pad) break;
            bool near = std::fabs(keys[i].t - animTime) < 0.08f;
            addBtn({kx, ky, kw, 16 * density}, kl, near ? Col::btnAct() : Col::btn(), Col::text(),
                   7.2f * density, [this, i]() {
                       if (animTrackIdx < 0 || animTrackIdx >= (int)activeAnim.tracks.size()) return;
                       const auto &ks = activeAnim.tracks[(size_t)animTrackIdx].keys;
                       if (i >= ks.size()) return;
                       animPlaying = false;
                       animTime = ks[i].t;
                       animApplyActive(animTime);
                   });
            kx += kw + 3 * density;
        }
    }
}

void StudioApp::buildBottomDock() {
    if (showAnimator && !showProjectsTab && activeScript.empty()) {
        buildAnimatorDock(rBottomDock);
        return;
    }
    pushBatch(true, rBottomDock);
    emitRect(rBottomDock.x, rBottomDock.y, rBottomDock.w, rBottomDock.h, Col::panel());
    emitRect(rBottomDock.x, rBottomDock.y, rBottomDock.w, 1, Col::border());

    if (showOutput && rOutLog.h > 1.0f) {
        float hdrH = rOutLog.y - rBottomDock.y;
        emitRect(rBottomDock.x, rBottomDock.y, rBottomDock.w, hdrH, Col::header());
        emitText("Output", rBottomDock.x + 6 * density, rBottomDock.y + 1.5f * density, 7.8f * density, Col::muted());
        Rect rClr{rBottomDock.x + rBottomDock.w - 38 * density, rBottomDock.y + 1, 34 * density, hdrH - 2};
        addBtn(rClr, "Clear", Col::btn(), Col::muted(), 7.3f * density, [this]() { outputLines.clear(); });

        pushBatch(true, rOutLog);
        float lh = 11.0f * density;
        float maxScroll = std::max(0.0f, outputLines.size() * lh - rOutLog.h);
        outputScrollY = std::clamp(outputScrollY, 0.0f, maxScroll);
        float y = rOutLog.y - outputScrollY;
        for (const auto &ol : outputLines) {
            if (y + lh >= rOutLog.y && y <= rOutLog.y + rOutLog.h) {
                emitText(ol.text, rOutLog.x + 6 * density, y + 1, 7.8f * density, ol.color, rOutLog.w - 12 * density);
            }
            y += lh;
        }
    }

    pushBatch(true, rCmdBar);
    emitRect(rCmdBar.x, rCmdBar.y, rCmdBar.w, rCmdBar.h, Col::bg());
    emitRect(rCmdBar.x, rCmdBar.y, rCmdBar.w, 1, Col::border());
    float runW = 38.0f * density;
    Rect rInput{rCmdBar.x + 2 * density, rCmdBar.y + 2 * density, rCmdBar.w - runW - 6 * density, rCmdBar.h - 4 * density};
    emitRect(rInput.x, rInput.y, rInput.w, rInput.h, commandFocused ? Col::header() : Col::panel());
    if (commandFocused) emitRectOutline(rInput.x, rInput.y, rInput.w, rInput.h, 1.0f, Col::accent());
    std::string disp = commandText.empty() ? "> Run a command" : ("> " + commandText + (commandFocused ? "_" : ""));
    emitText(disp, rInput.x + 4 * density, rInput.y + 3 * density, 8.2f * density,
             commandText.empty() ? Col::muted() : Col::text(), rInput.w - 8 * density);
    addHitBox(rInput, [this]() {
        commandFocused = true;
        editorFocused = false;
        if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(true);
    });
    Rect rRun{rCmdBar.x + rCmdBar.w - runW - 2 * density, rCmdBar.y + 2 * density, runW, rCmdBar.h - 4 * density};
    addBtn(rRun, "Run", Col::btnAct(), Col::text(), 8.2f * density, [this]() {
        std::string cmd = commandText;
        commandText.clear();
        execCommand(cmd);
    });
}

void StudioApp::buildCodeEditor(const Rect &area) {
    float hdrH  = 30.0f * density;
    float tabsH = 22.0f * density;
    float barH  = 24.0f * density;
    float botH  = tabsH + barH;
    Rect hdrRect {area.x, area.y, area.w, hdrH};
    Rect codeRect{area.x, area.y + hdrH, area.w, std::max(40.0f, area.h - hdrH - botH)};
    Rect tabsRect{area.x, area.y + hdrH + codeRect.h, area.w, tabsH};
    Rect barRect {area.x, area.y + hdrH + codeRect.h + tabsH, area.w, barH};

    // Minimal top bar: Back | file - Obsidronium | Vert/Horiz
    pushBatch(true, hdrRect);
    emitRect(hdrRect.x, hdrRect.y, hdrRect.w, hdrRect.h, Col::header());
    emitRect(hdrRect.x, hdrRect.y + hdrRect.h - 1, hdrRect.w, 1, Col::border());
    float backW = 58.0f * density;
    float oriW  = 58.0f * density;
    addBtn({hdrRect.x + 4 * density, hdrRect.y + 4 * density, backW, hdrH - 8 * density},
           "< Back", Col::btn(), Col::text(), 8.5f * density, [this]() {
               saveActiveScript();
               activeScript.clear();
               editorFocused = false;
               if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
               syncOrientation();
           });
    std::string shortName = activeScript;
    if (auto sl = shortName.find_last_of('/'); sl != std::string::npos) shortName = shortName.substr(sl + 1);
    Rect titleRect{hdrRect.x + backW + 8 * density, hdrRect.y, std::max(40.0f, hdrRect.w - backW - oriW - 16 * density), hdrH};
    std::string hdrTitle = editorStatus.empty() ? (shortName + " - Obsidronium") : editorStatus;
    uint32_t hdrCol = editorStatus.empty() ? Col::accent() : editorStatusCol;
    emitTextCentered(hdrTitle, titleRect, 8.6f * density, hdrCol);
    addBtn({hdrRect.x + hdrRect.w - oriW - 4 * density, hdrRect.y + 4 * density, oriW, hdrH - 8 * density},
           editorPortrait ? "Vert" : "Horiz", Col::btnAct(), Col::text(), 8.5f * density, [this]() {
               editorPortrait = !editorPortrait;
               syncOrientation();
           });

    pushBatch(true, codeRect);
    uint32_t edBg = prefTheme == 1 ? StudioFont::rgba(248, 248, 248) : Col::bg();
    uint32_t edFg = prefTheme == 1 ? StudioFont::rgba(24, 24, 24) : Col::text();
    emitRect(codeRect.x, codeRect.y, codeRect.w, codeRect.h, edBg);

    float fs = std::max(9.0f, (float)prefFontSize * 0.72f) * density;
    float lh = fs * 1.28f;
    int totalLines = lc_editor_line_count();
    float maxScroll = std::max(0.0f, totalLines * lh - codeRect.h + lh * 2);
    editorScrollY = std::clamp(editorScrollY, 0.0f, maxScroll);

    int curLine = lc_editor_cursor_line();
    int curCol  = lc_editor_cursor_col();
    float gutterW = prefLineNumbers ? 26.0f * density : 4.0f * density;

    int firstLine = std::max(0, (int)(editorScrollY / lh));
    int lastLine  = std::min(totalLines - 1, (int)((editorScrollY + codeRect.h) / lh) + 1);
    char buf[4096];
    int toks[256 * 3];

    for (int ln = firstLine; ln <= lastLine; ++ln) {
        float y = codeRect.y + ln * lh - editorScrollY;
        if (ln == curLine) {
            emitRect(codeRect.x, y, codeRect.w, lh,
                     prefTheme == 1 ? StudioFont::rgba(224, 224, 224) : StudioFont::rgba(32, 32, 32));
        }
        if (prefLineNumbers) {
            emitText(std::to_string(ln + 1), codeRect.x + 3 * density, y + 2, fs * 0.85f, Col::muted(), gutterW - 4);
        }
        int bytes = lc_editor_get_line(ln, buf, sizeof(buf));
        std::string lineStr(buf, bytes);
        int ntok = lc_editor_tokenize_line(ln, toks, 256);

        std::vector<uint32_t> colAt(lineStr.size() + 1, edFg);
        for (int ti = 0; ti < ntok; ++ti) {
            int c0 = toks[ti * 3 + 0], len = toks[ti * 3 + 1], k = toks[ti * 3 + 2];
            uint32_t tc = edFg;
            if (prefTheme == 1) {
                if (k == 1) tc = StudioFont::rgba(10, 10, 10);
                else if (k == 2) tc = StudioFont::rgba(56, 56, 56);
                else if (k == 3) tc = StudioFont::rgba(36, 36, 36);
                else if (k == 4) tc = StudioFont::rgba(72, 72, 72);
                else if (k == 5) tc = StudioFont::rgba(64, 64, 64);
                else if (k == 6) tc = StudioFont::rgba(130, 130, 130);
                else if (k == 7) tc = StudioFont::rgba(48, 48, 48);
            } else {
                if (k == 1) tc = StudioFont::rgba(255, 255, 255);
                else if (k == 2) tc = StudioFont::rgba(220, 220, 220);
                else if (k == 3) tc = StudioFont::rgba(235, 235, 235);
                else if (k == 4) tc = StudioFont::rgba(202, 202, 202);
                else if (k == 5) tc = StudioFont::rgba(212, 212, 212);
                else if (k == 6) tc = StudioFont::rgba(128, 128, 128);
                else if (k == 7) tc = StudioFont::rgba(228, 228, 228);
            }
            for (int c = c0; c < c0 + len && c < (int)colAt.size(); ++c) colAt[(size_t)c] = tc;
        }
        float px = codeRect.x + gutterW + 3 * density;
        const char *p = lineStr.data(), *end = p + lineStr.size();
        int charIdx = 0;
        float s = fs / font.basePixelHeight;
        while (p < end) {
            uint32_t cp = StudioFont::nextUtf8(p, end);
            if (ln == curLine && charIdx == curCol && editorFocused) {
                emitRect(px, y + 1, 2.0f, lh - 2, Col::accent());
            }
            auto it = font.glyphs.find(cp);
            if (it == font.glyphs.end()) it = font.glyphs.find('?');
            if (it != font.glyphs.end()) {
                const FontGlyph &g = it->second;
                uint32_t gc = charIdx < (int)colAt.size() ? colAt[(size_t)charIdx] : edFg;
                if (g.x1 > g.x0 && g.y1 > g.y0 && !uiBatches.empty()) {
                    float gx0 = px + g.x0 * s, gy0 = y + g.y0 * s, gx1 = px + g.x1 * s, gy1 = y + g.y1 * s;
                    auto &v = uiBatches.back().verts;
                    UiVertex a{gx0, gy0, g.u0, g.v0, gc}, b{gx1, gy0, g.u1, g.v0, gc};
                    UiVertex c{gx1, gy1, g.u1, g.v1, gc}, d{gx0, gy1, g.u0, g.v1, gc};
                    v.push_back(a); v.push_back(b); v.push_back(c);
                    v.push_back(a); v.push_back(c); v.push_back(d);
                }
                px += g.advance * s;
            }
            charIdx++;
        }
        if (ln == curLine && curCol >= charIdx && editorFocused) {
            emitRect(px, y + 1, 2.0f, lh - 2, Col::accent());
        }
    }

    // Bottom script tabs bar
    pushBatch(true, tabsRect);
    emitRect(tabsRect.x, tabsRect.y, tabsRect.w, tabsRect.h, Col::panel());
    emitRect(tabsRect.x, tabsRect.y, tabsRect.w, 1, Col::border());
    float tx = tabsRect.x + 3 * density;
    float tfs = 8.0f * density;
    float plusW = 24.0f * density;
    for (const auto &sp : openScripts) {
        std::string tabLbl = sp;
        if (auto sl = tabLbl.find_last_of('/'); sl != std::string::npos) tabLbl = tabLbl.substr(sl + 1);
        float tw = std::max(54 * density, font.measureWidth(tabLbl, tfs) + 22 * density);
        if (tx + tw > tabsRect.x + tabsRect.w - plusW - 6 * density) break;
        bool act = (activeScript == sp);
        addBtn({tx, tabsRect.y + 2, tw - 15 * density, tabsH - 3}, tabLbl,
               act ? Col::btnAct() : Col::btn(), act ? Col::text() : Col::muted(), tfs, [this, sp]() {
                   openScript(sp);
               });
        addBtn({tx + tw - 15 * density, tabsRect.y + 2, 15 * density, tabsH - 3}, "x",
               act ? Col::btnAct() : Col::btn(), Col::muted(), tfs, [this, sp]() {
                   if (activeScript == sp) saveActiveScript();
                   openScripts.erase(std::remove(openScripts.begin(), openScripts.end(), sp), openScripts.end());
                   if (activeScript == sp) {
                       if (!openScripts.empty()) {
                           activeScript.clear();
                           openScript(openScripts.back());
                       } else {
                           activeScript.clear();
                           editorFocused = false;
                           if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
                           syncOrientation();
                       }
                   }
               });
        tx += tw + 3 * density;
    }
    addBtn({tabsRect.x + tabsRect.w - plusW - 3 * density, tabsRect.y + 2, plusW, tabsH - 3}, "+",
           Col::btn(), Col::accent(), 9.5f * density, [this]() {
               if (auto *sss = scene.findService("Scripts")) {
                   auto *s = scene.createNode(sss, "Script", "Script" + std::to_string(scene.nextId));
                   if (s) {
                       s->scriptPath = "scripts/" + s->name + ".obs";
                       openScript(s->scriptPath);
                       scene.saveToFile(currentProjectDir + "/scene.json");
                   }
               } else {
                   openScript("scripts/script_" + std::to_string(openScripts.size() + 1) + ".obs");
               }
           });

    // Bottom compact action bar (4 essential buttons only)
    pushBatch(true, barRect);
    emitRect(barRect.x, barRect.y, barRect.w, barRect.h, Col::header());
    const char *keys[] = {"Tab", "Undo", "Check", "Save"};
    float kx = barRect.x + 3 * density;
    float kw = (barRect.w - 6 * density) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        Rect kr{kx + i * kw, barRect.y + 2, kw - 2, barRect.h - 4};
        addBtn(kr, keys[i], Col::btn(), Col::text(), 8.2f * density, [this, i]() {
            if (i == 0) lc_editor_insert(std::string(prefTabSpaces, ' ').c_str());
            else if (i == 1) lc_editor_undo();
            else if (i == 2) {
                char *err = nullptr;
                int ok = obsidian_check(lc_editor_get_text(), activeScript.c_str(), &err);
                editorStatus = ok ? "Syntax OK" : (err ? err : "Syntax error");
                editorStatusCol = ok ? Col::text() : Col::muted();
                appendOutput(ok ? (activeScript + ": syntax OK") : editorStatus, editorStatusCol);
                if (err) obsidian_free(err);
            } else if (i == 3) {
                saveActiveScript();
                editorStatus = "Saved";
                editorStatusCol = Col::text();
                appendOutput("Saved " + activeScript, Col::text());
            }
        });
    }
}

// =========================================================================
// AI assistant (OpenRouter)
// =========================================================================
// The prompt is deliberately short: every extra kilobyte costs first-token latency, and the
// models follow a compact protocol better than a long prose manual. The script example comes
// from ai_examples.hpp, which CI compiles with the engine parser, so it is always valid.
std::string StudioApp::aiEngineBrief() const {
    std::string s = R"BRIEF(YOU ARE THE BUILT-IN AI OF OBSIDIAN CORE STUDIO, an Android 3D game engine and
studio. You do not explain what the user could do: you DO it by returning actions that the
studio executes immediately on the open project.
You receive the whole conversation, so remember what was already asked and created. When the
user says "ещё", "исправь", "а теперь", continue from the earlier turns.

OUTPUT - exactly one JSON object, nothing else (no markdown, no code fences):
{"say":"1-3 sentences in the user's language","actions":[...]}
Questions get "actions":[]. Valid JSON only: double quotes, no trailing commas, \n inside strings.

PUNCTUATION - ASCII only: write "-" instead of an em dash, "..." instead of the ellipsis
character, straight quotes. Russian text only inside "say" and inside user visible label text.

THE LANGUAGE IS OBSIDRONIUM - Lua-like, but it is NOT Roblox and NOT LÖVE. These do not exist
and will break the game: game:GetService, Instance.new, Workspace, wait(), task.wait, spawn,
script.Parent, Enum.*, CFrame, UDim2, TweenService, love.*, console.log, semicolons, braces.
Only the API in this message exists.

PROJECT (on the device)
  main.obs              entry script, runs once at start; it loads scene.json and your modules
  scene.json            node tree (you change it through actions)
  scripts/*.obs,*.lua   game scripts, loaded with require('scripts.name') - both extensions work
  animations/*.anim.json clips
  assets/               images, panoramas, .gltf models
New script files only come alive when something requires them: the studio adds the require to
main.obs itself, so just write scripts/<name>.lua.

NODES (op add/set). Services that always exist: World3D, Environment, Scripts, HUD, Camera3D.
  classes: Box Wedge Sphere Cylinder Plane Part GltfModel Model Folder Camera3D
           DirectionalLight3D PointLight3D StaticBody3D RigidBody3D CollisionBox
           CollisionSphere Area3D Script TextLabel Frame
  props: the ONLY dials. pos[x,y,z] center, size[x,y,z] full extent, rot[x,y,z] degrees,
  color "#RRGGBB", transparent 0..0.95, collidable, static, visible, castShadow, segments 6..64,
  fov 25..110 (Camera3D), energy/range (PointLight3D), modelPath (GltfModel), scriptPath
  (Script), animPath/animAutoPlay/animLoop, text/textSize (TextLabel).
  THE SKY (Environment node): clockTime 0..24, skyPreset "Day|Sunset|Night|Overcast|Space|Custom",
  skyTop "#RRGGBB" (zenith), skyBottom "#RRGGBB" (horizon), skyTexture "assets/pano.jpg"
  (equirect panorama) and skyRotation degrees. The sky lives in scene.json like everything else.
  Units: 1 = 1 stud, Y is up, rotations in degrees.
  material is a LABEL with no visual effect - the look comes from color, transparency, texture
  and light. There is no bloom, no PBR, no shader material.

ACTIONS
  {"op":"add","parent":"World3D","name":"Wall","class":"Box","pos":[0,3,0],"size":[12,6,1],"color":"#8A8F98"}
  {"op":"set","node":"Wall","rot":[0,90,0],"color":"#FF8800"}     node = name or id
  {"op":"delete","node":"OldCube"}
  {"op":"script","path":"scripts/spin.lua","content":"<FULL file source>"}
  {"op":"anim","path":"animations/w.anim.json","fps":30,"length":2,"loop":true,
   "tracks":[{"node":"Wall","name":"Wall","keys":[
    {"t":0,"px":0,"py":3,"pz":0,"rx":0,"ry":0,"rz":0,"sx":12,"sy":6,"sz":1},
    {"t":1,"px":0,"py":5,"pz":0,"rx":0,"ry":90,"rz":0,"sx":12,"sy":6,"sz":1}]}]}
   key fields: t seconds (snapped to 1/fps), p* position, r* rotation degrees, s* size.
  {"op":"cmd","cmd":"print(#world:GetChildren())"}   one console statement

SCRIPT DIALECT
  Blocks are indentation (4 spaces) and "end" is also accepted. "func name(args):" or
  "function name(args)" both work. "local" is allowed but pointless. Comments start with "--".
  Typed parameters are optional: func on_update(float dt):
  ONLY THIS API:
   require('scripts.obsidian_sdk'); sdk.Scene(); scene:GetNode('World3D');
   sdk.load_scene('scene.json', world); scene:step(dt) every frame; scene.OnUpdate:Connect(fn)
   node:FindFirstChild(name), node:GetChildren(), Node.new('Box', parent), node:Destroy()
   node.Position/.Size/.Rotation (Vector3.new(x,y,z)), node.Color (Color3.fromRGB),
   node.Transparency, node.Name, node.Parent
   print, tostring, tonumber, #t, table.*, math.*, string.*, json.encode/decode, os.time, fs.*
   on_touch(int id, float x, float y, bool down); screen_width(); screen_height();
   draw_circle(x,y,r,r,g,b,a); draw_circle_outline(...); draw_text(text,x,y,size,r,g,b,a);
   set_text_align("left"|"center")
  Where the game logic goes: a function connected to scene.OnUpdate (or named on_update /
  update) - never straight into the top of the file. scene:step(dt) must run every frame.
  No "while true", no recursion without a depth limit, no busy waiting. Check for nil before use.
  Scripts are compiled by the engine before they are saved: invalid syntax is rejected and the
  error comes back to you. main.obs is protected - never send it; write scripts/<name>.lua.
)BRIEF";
    if (scriptLang == StudioLang::LUA) {
        s += R"BRIEF(
  THIS PROJECT IS PINNED TO PLAIN LUA SYNTAX. Write exactly that:
   function name(args) ... end, local x = 1, if c then ... elseif ... else ... end,
   for i = 1, n do ... end, while c do ... end.
   Forbidden: "func", typed declarations ("float x = 0", "int n"), indentation-only blocks
   (a line ending with ":" and no "end"), "elif". The engine rejects them in this mode.
)BRIEF";
    } else {
        s += R"BRIEF(
  THIS PROJECT USES OUR LUA (Obsidronium): everything above, plus "func name(args):" and
   indentation blocks. TWO RULES THAT BREAK GAMES:
   (1) a typed declaration at the top of a file ("float speed = 3") is LOCAL to that file.
       To share a value between scripts write it without the type: "speed = 3".
   (2) each required module must publish what others need as plain globals; see
       scripts/camera.obs (cam_yaw, cam_pitch, cam_dist) and scripts/joystick.obs (move_x).
)BRIEF";
    }
    s += R"BRIEF(

WORKED EXAMPLE (valid, compiled by CI - copy this style):
)";
    s += AiExamples::kScript;
    s += R"BRIEF(

WORKFLOW
1. Look at the project context (node tree, clips, script sources) and reuse the existing names.
2. Decide the nodes, clips and scripts; prefer an "anim" clip for canned motion and a script
   for logic (input, spawning, collisions).
3. Emit few, complete actions. Never rewrite a file partially.
4. ONE FEATURE = ONE FILE. Never put the whole game into one script: joystick input goes to
   scripts/joystick.lua, camera to scripts/camera.lua, movement/physics to scripts/player.lua,
   score/HUD to scripts/hud.lua, and so on. Each file under 60 lines, each its own "script"
   action, and the modules share globals - define "func joy_update(dt):" in one and call it from
   the file that owns scene.OnUpdate. A single 300-line file is a bug, not a shortcut.
5. Keep the files small enough to read: if a file needs more than ~60 lines, split it.
6. If a request cannot be done, do the closest thing and say so in "say".
7. Never add permissions, network access, ads or installs to the game.
)BRIEF";
    return s;
}

std::string StudioApp::asciiOnly(const std::string &in) {
    static const struct { const char *from; const char *to; } kMap[] = {
        {"\xE2\x80\x94", "-"}, {"\xE2\x80\x93", "-"}, {"\xE2\x88\x92", "-"},
        {"\xE2\x80\xA6", "..."}, {"\xE2\x80\x9C", "\""}, {"\xE2\x80\x9D", "\""},
        {"\xE2\x80\x98", "'"}, {"\xE2\x80\x99", "'"}, {"\xC2\xAB", "\""}, {"\xC2\xBB", "\""},
        {"\xC2\xA0", " "}, {"\xE2\x86\x92", "->"},
    };
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size();) {
        bool hit = false;
        for (const auto &m : kMap) {
            size_t len = std::strlen(m.from);
            if (in.compare(i, len, m.from) == 0) {
                out += m.to;
                i += len;
                hit = true;
                break;
            }
        }
        if (!hit) out.push_back(in[i++]);
    }
    return out;
}

std::string StudioApp::aiProjectContext() {
    std::string ctx = "PROJECT CONTEXT\nname: " + currentProjectName +
                      (currentIs3D ? "\ntype: 3D\n" : "\ntype: 2D\n");
    if (SceneNode *sel = selectedNode())
        ctx += "selected: " + sel->name + " (" + sel->className + ")\n";
    ctx += "nodes:\n";
    int budget = AiPrompt::kMaxNodes;
    std::function<void(const SceneNode &, int)> walk = [&](const SceneNode &n, int depth) {
        if (budget <= 0) return;
        --budget;
        ctx.append((size_t)std::min(depth, 6) * 2, ' ');
        ctx += "- " + n.name + " (" + n.className + ")";
        if (n.is3DNode()) {
            ctx += " pos[" + fmtNum(n.posX) + "," + fmtNum(n.posY) + "," + fmtNum(n.posZ) + "]";
            ctx += " size[" + fmtNum(n.sizeX) + "," + fmtNum(n.sizeY) + "," + fmtNum(n.sizeZ) + "]";
        }
        if (!n.scriptPath.empty()) ctx += " script=" + n.scriptPath;
        if (!n.animPath.empty()) ctx += " anim=" + n.animPath;
        if (!n.skyTexture.empty()) ctx += " sky=" + n.skyTexture;
        ctx += "\n";
        for (const auto &c : n.children) walk(c, depth + 1);
    };
    walk(scene.root, 0);
    if (budget <= 0) ctx += "... (tree truncated)\n";

    auto scripts = listScriptFiles();
    if (!scripts.empty()) {
        ctx += "script files: ";
        for (size_t i = 0; i < scripts.size(); ++i) ctx += (i ? ", " : "") + scripts[i];
        ctx += "\n";
    }
    auto anims = listAnimationFiles();
    for (const auto &rel : anims) {
        std::string full = currentProjectDir + "/" + rel;
        AnimDoc doc;
        if (AnimDoc::loadFromFile(full, doc)) {
            ctx += "clip " + rel + ": " + std::to_string(doc.tracks.size()) + " tracks, " +
                   fmtNum((float)doc.fps) + " fps, " + fmtNum(doc.length) + " s" +
                   (doc.loop ? ", loop" : ", once") + "\n";
        }
    }
    // Source of main.obs and of the scripts the nodes point at: lets the model patch real code.
    auto dumpFile = [&](const std::string &rel, size_t limit) {
        std::ifstream in(currentProjectDir + "/" + rel);
        if (!in) return;
        std::stringstream ss;
        ss << in.rdbuf();
        std::string src = ss.str();
        if (src.size() > limit) src = src.substr(0, limit) + "\n-- (truncated)";
        ctx += "\n--- " + rel + " ---\n" + src + "\n";
    };
    if (!scripts.empty()) {
        bool mainDone = false;
        for (size_t i = 0; i < scripts.size() && i < 4; ++i) {
            if (scripts[i] == "main.obs" || scripts[i] == "main.lua") {
                dumpFile(scripts[i], AiPrompt::kMainSourceCap);
                mainDone = true;
            }
        }
        if (!mainDone && scripts.size() > 0) {
            if (std::find(scripts.begin(), scripts.end(), std::string("main.obs")) != scripts.end())
                dumpFile("main.obs", AiPrompt::kMainSourceCap);
        }
        int extra = 0;
        for (const auto &rel : scripts) {
            if (rel == "main.obs" || rel == "main.lua") continue;
            if (rel.find("obsidian_sdk") != std::string::npos) continue;
            if (extra >= AiPrompt::kMaxScriptSources) break;
            if (rel.rfind("scripts/", 0) != 0) continue;
            dumpFile(rel, AiPrompt::kScriptSourceCap);
            ++extra;
        }
    }
    return ctx;
}

SceneNode *StudioApp::aiFindNode(const std::string &ref) {
    if (ref.empty()) return nullptr;
    if (SceneNode *byId = scene.findById(ref)) return byId;
    std::function<SceneNode *(SceneNode &)> walk = [&](SceneNode &n) -> SceneNode * {
        if (n.name == ref) return &n;
        for (auto &c : n.children) {
            if (SceneNode *r = walk(c)) return r;
        }
        return nullptr;
    };
    if (SceneNode *found = walk(scene.root)) return found;
    std::string lower = ref;
    for (char &ch : lower) ch = (char)std::tolower((unsigned char)ch);
    std::function<SceneNode *(SceneNode &)> walk2 = [&](SceneNode &n) -> SceneNode * {
        std::string ln = n.name;
        for (char &ch : ln) ch = (char)std::tolower((unsigned char)ch);
        if (ln == lower) return &n;
        for (auto &c : n.children) {
            if (SceneNode *r = walk2(c)) return r;
        }
        return nullptr;
    };
    return walk2(scene.root);
}

void StudioApp::aiApplyProps(SceneNode &n, const JsonVal &a) {
    auto vec3 = [&](const char *key, float &x, float &y, float &z) {
        const JsonVal *v = a.get(key);
        if (!v || v->type != JsonVal::J_ARR || v->arr.size() < 3) return;
        x = (float)v->arr[0].num;
        y = (float)v->arr[1].num;
        z = (float)v->arr[2].num;
    };
    std::string nm = a.s("name", "");
    if (!nm.empty()) n.name = asciiOnly(nm);
    vec3("pos", n.posX, n.posY, n.posZ);
    vec3("size", n.sizeX, n.sizeY, n.sizeZ);
    vec3("rot", n.rotX, n.rotY, n.rotZ);
    std::string cls = a.s("class", "");
    if (cls.empty()) cls = a.s("className", "");
    if (!cls.empty() && n.className != "SceneTree") n.className = cls;
    std::string colorStr = a.s("color", "");
    if (!colorStr.empty()) {
        uint32_t argb = 0;
        if (parseHexColor(colorStr, argb)) n.argbColor = argb;
    }
    std::string mat = a.s("material", "");
    if (!mat.empty()) n.material = mat;
    if (a.get("transparent")) n.transparency = std::clamp((float)a.d("transparent", 0.0), 0.0f, 0.95f);
    if (a.get("transparency")) n.transparency = std::clamp((float)a.d("transparency", 0.0), 0.0f, 0.95f);
    if (a.get("collidable")) n.collidable = a.bl("collidable", n.collidable);
    if (a.get("static")) n.staticBody = a.bl("static", n.staticBody);
    if (a.get("visible")) n.visible = a.bl("visible", n.visible);
    if (a.get("castShadow")) n.castShadow = a.bl("castShadow", n.castShadow);
    if (a.get("segments")) n.segments = std::clamp((int)a.d("segments", n.segments), 6, 64);
    if (a.get("fov")) n.fov = std::clamp((float)a.d("fov", n.fov), 20.0f, 120.0f);
    if (a.get("energy")) n.energy = std::max(0.0f, (float)a.d("energy", n.energy));
    if (a.get("range")) n.range = std::max(0.1f, (float)a.d("range", n.range));
    bool timeChanged = false;
    if (a.get("clockTime")) {
        n.clockTime = std::clamp((float)a.d("clockTime", n.clockTime), 0.0f, 24.0f);
        timeChanged = true;
    }
    std::string pres = a.s("skyPreset", "");
    if (!pres.empty()) n.skyPreset = pres;
    std::string sky = a.s("skyTexture", "");
    if (!sky.empty()) {
        n.skyTexture = sky;
        loadSkyTexture(sky);
    }
    std::string animPath = a.s("animPath", "");
    if (!animPath.empty()) n.animPath = animPath;
    if (a.get("animAutoPlay")) n.animAutoPlay = a.bl("animAutoPlay", n.animAutoPlay);
    if (a.get("animLoop")) n.animLoop = a.bl("animLoop", n.animLoop);
    std::string scriptPath = a.s("scriptPath", "");
    if (!scriptPath.empty()) n.scriptPath = scriptPath;
    std::string text = a.s("text", "");
    if (!text.empty()) n.text = text;
    if (a.get("textSize")) n.textSize = std::clamp((float)a.d("textSize", n.textSize), 6.0f, 200.0f);
    std::string modelPath = a.s("modelPath", "");
    if (!modelPath.empty()) {
        n.modelPath = modelPath;
        applyNodeModel(n.id, modelPath);
    }
    // Time of day drives the sky gradient, which is derived rather than stored.
    if (timeChanged) applyClockTimeToEnv(&n, true);
    // Explicit sky colours come after the clock, so "make the sky dark blue" wins over the
    // gradient the clock would have picked.
    std::string skyTopStr = a.s("skyTop", "");
    if (!skyTopStr.empty()) {
        uint32_t c = 0;
        if (parseHexColor(skyTopStr, c)) {
            n.skyTopColor = c;
            n.skyPreset = "Custom";
        }
    }
    std::string skyBotStr = a.s("skyBottom", "");
    if (!skyBotStr.empty()) {
        uint32_t c = 0;
        if (parseHexColor(skyBotStr, c)) {
            n.skyBotColor = c;
            n.skyPreset = "Custom";
        }
    }
    if (a.get("skyRotation")) n.skyTextureRotation = (float)a.d("skyRotation", n.skyTextureRotation);
}

bool StudioApp::aiApplyAction(const JsonVal &a) {
    if (a.type != JsonVal::J_OBJ) return false;
    std::string op = a.s("op", "");
    if (op == "add") {
        std::string cls = a.s("class", "Box");
        SceneNode *parent = aiFindNode(a.s("parent", "World3D"));
        if (!parent) parent = scene.findService("World3D");
        if (!parent) return false;
        std::string nodeName = asciiOnly(a.s("name", ""));
        if (nodeName.empty()) nodeName = cls;
        SceneNode node = StudioScene::makeNode(scene.genId(), nodeName, cls);
        if (cls == "Script") {
            std::string sp = a.s("scriptPath", "");
            node.scriptPath = sp.empty() ? "scripts/ai_script.lua" : sp;
        }
        aiApplyProps(node, a);
        if (cls == "TextLabel" && node.textSize < 10) node.textSize = 24;
        std::string addedId = node.id;
        std::string addedName = node.name;
        parent->children.push_back(std::move(node));
        aiCreatedThisTurn.insert(addedId);
        selectedId = addedId;
        camTargetX = parent->children.back().posX;
        camTargetY = parent->children.back().posY;
        camTargetZ = parent->children.back().posZ;
        aiActionSummary += (aiActionSummary.empty() ? "" : ", ") + std::string("add ") + cls + " '" + addedName + "'";
        appendOutput("AI: added " + cls + " '" + addedName + "'", Col::green());
        return true;
    }
    if (op == "set") {
        SceneNode *n = aiFindNode(a.s("node", ""));
        if (!n) return false;
        aiApplyProps(*n, a);
        aiActionSummary += (aiActionSummary.empty() ? "" : ", ") + std::string("set ") + n->name;
        appendOutput("AI: updated '" + n->name + "'", Col::green());
        return true;
    }
    if (op == "delete") {
        SceneNode *n = aiFindNode(a.s("node", ""));
        if (!n || n == &scene.root) return false;
        std::string name = n->name;
        std::string id = n->id;
        // Only what this answer created, or an explicit "delete X" from the user, may remove parts.
        if (!aiTurnMayDelete && aiCreatedThisTurn.find(id) == aiCreatedThisTurn.end()) {
            ++aiSkippedDeletes;
            appendOutput("AI: kept '" + name + "' - say \"delete " + name + "\" to remove it",
                         Col::muted());
            return false;
        }
        if (SceneNode *parent = scene.findParentOf(id)) {
            auto &kids = parent->children;
            kids.erase(std::remove_if(kids.begin(), kids.end(),
                                      [&](const SceneNode &c) { return c.id == id; }), kids.end());
            if (selectedId == id) selectedId.clear();
            aiActionSummary += (aiActionSummary.empty() ? "" : ", ") + std::string("delete ") + name;
            appendOutput("AI: deleted '" + name + "'", Col::green());
            return true;
        }
        return false;
    }
    if (op == "script") {
        std::string rel = a.s("path", "scripts/ai_script.lua");
        std::string content = asciiOnly(a.s("content", ""));
        if (rel.empty() || content.empty()) return false;
        std::string err;
        if (!aiWriteScript(rel, content, err)) {
            aiLastScriptError = err;
            appendOutput("AI: rejected " + err, Col::red());
            return false;
        }
        return true;
    }
    if (op == "anim") {
        std::string rel = a.s("path", "");
        if (rel.empty()) return false;
        for (char &ch : rel) if (ch == '\\') ch = '/';
        if (rel.find("..") != std::string::npos) return false;
        AnimDoc doc;
        doc.name = asciiOnly(a.s("name", ""));
        if (doc.name.empty()) {
            std::string nm = rel;
            auto sl = nm.find_last_of('/');
            if (sl != std::string::npos) nm = nm.substr(sl + 1);
            auto dot = nm.find(".anim.json");
            if (dot != std::string::npos) nm = nm.substr(0, dot);
            doc.name = nm;
        }
        doc.loop = a.bl("loop", true);
        doc.fps = std::clamp((int)a.d("fps", 30.0), 1, 240);
        doc.length = std::max(0.0f, (float)a.d("length", 0.0));
        if (const JsonVal *tracks = a.get("tracks"); tracks && tracks->type == JsonVal::J_ARR) {
            for (const auto &t : tracks->arr) {
                AnimTrack tr;
                std::string ref = t.s("node", "");
                if (SceneNode *owner = aiFindNode(ref)) {
                    tr.nodeId = owner->id;
                    tr.nodeName = owner->name;
                } else {
                    tr.nodeName = t.s("name", "");
                    if (tr.nodeName.empty()) tr.nodeName = ref.empty() ? "Part" : ref;
                }
                if (const JsonVal *keys = t.get("keys"); keys && keys->type == JsonVal::J_ARR) {
                    for (const auto &k : keys->arr) {
                        AnimKeyframe kf;
                        kf.t = (float)k.d("t", 0.0);
                        kf.px = (float)k.d("px", 0.0); kf.py = (float)k.d("py", 0.0); kf.pz = (float)k.d("pz", 0.0);
                        kf.rx = (float)k.d("rx", 0.0); kf.ry = (float)k.d("ry", 0.0); kf.rz = (float)k.d("rz", 0.0);
                        kf.sx = (float)k.d("sx", 2.0); kf.sy = (float)k.d("sy", 2.0); kf.sz = (float)k.d("sz", 2.0);
                        kf.t = doc.snap(kf.t);
                        tr.keys.push_back(kf);
                    }
                    tr.sortKeys();
                }
                if (!tr.keys.empty()) doc.tracks.push_back(std::move(tr));
            }
        }
        if (doc.tracks.empty()) return false;
        std::string full = currentProjectDir + "/" + rel;
        auto slash = full.find_last_of('/');
        if (slash != std::string::npos) mkdir(full.substr(0, slash).c_str(), 0755);
        if (!doc.saveToFile(full)) return false;
        animDocCache[rel] = doc;
        activeAnimFile = rel;
        activeAnim = doc;
        animTrackIdx = 0;
        animTime = 0.0f;
        aiActionSummary += (aiActionSummary.empty() ? "" : ", ") + std::string("anim ") + rel;
        appendOutput("AI: animation " + rel + " (" + std::to_string(doc.tracks.size()) +
                         " tracks, " + std::to_string(doc.fps) + " fps)", Col::green());
        return true;
    }
    if (op == "cmd") {
        std::string cmd = a.s("cmd", "");
        if (cmd.empty()) return false;
        execCommand(cmd);
        appendOutput("AI: " + cmd, Col::muted());
        return true;
    }
    return false;
}

static int countNodesStatic(const SceneNode &n);

bool StudioApp::aiApplyResponse(const std::string &content) {
    std::string text = content;
    auto fence = text.find("```");
    if (fence != std::string::npos) {
        auto nl = text.find('\n', fence);
        if (nl != std::string::npos) text = text.substr(nl + 1);
        auto endFence = text.rfind("```");
        if (endFence != std::string::npos) text = text.substr(0, endFence);
    }
    auto first = text.find('{');
    auto last = text.rfind('}');
    JsonVal j;
    if (first != std::string::npos && last != std::string::npos && last > first)
        j = MiniJson::parse(text.substr(first, last - first + 1));
    if (j.type != JsonVal::J_OBJ) return false;

    std::string say = asciiOnly(j.s("say", ""));
    if (!say.empty()) appendOutput("AI: " + say, Col::accent());
    aiActionSummary.clear();
    int applied = 0, failed = 0;
    int total = 0;
    if (const JsonVal *acts = j.get("actions"); acts && acts->type == JsonVal::J_ARR) {
        total = (int)acts->arr.size();
        for (const auto &a : acts->arr) {
            if (aiApplyAction(a)) ++applied;
            else ++failed;
        }
    }
    aiAppliedActions = applied;
    obsidianSetBreadcrumb("ai_apply");
    // Safety net: a model that "starts over" can quietly drop most of the scene. If the node
    // count collapses without an explicit delete request, put the snapshot back instead of
    // keeping the loss. This is the "добавил поезд, а потом всё вернулось назад" bug.
    int nodesAfter = countNodesStatic(scene.root);
    if (applied > 0 && !aiTurnMayDelete && AiGuards::dropsTooMuch(aiSceneNodesBefore, nodesAfter)) {
        std::ifstream backup(currentProjectDir + "/_ai_backup/scene.json", std::ios::binary);
        if (backup) {
            std::stringstream ss;
            ss << backup.rdbuf();
            std::ofstream out(currentProjectDir + "/scene.json", std::ios::binary | std::ios::trunc);
            if (out) {
                out << ss.str();
                out.close();
                scene = StudioScene::loadOrCreate(currentProjectDir);
                if (currentIs3D && scene.ensureEnvironment())
                    scene.saveToFile(currentProjectDir + "/scene.json");
                appendOutput("AI: that answer would have removed " +
                                 std::to_string(aiSceneNodesBefore - nodesAfter) +
                                 " part(s), so the scene was restored from the snapshot",
                             Col::red());
                aiPushMsg(false, "[scene restored: the answer tried to drop existing parts]");
                aiStatus = "Scene restored - nothing was lost";
                aiBusy = false;
                return true;
            }
        }
    }
    if (applied > 0) {
        scene.saveToFile(currentProjectDir + "/scene.json");
        if (!animAutoKeyDirty) animSaveActive();
    }
    aiStatus = "Applied " + std::to_string(applied) + " action" + (applied == 1 ? "" : "s");
    if (failed > 0) aiStatus += ", " + std::to_string(failed) + " skipped";
    if (aiSkippedDeletes > 0)
        aiStatus += ", kept " + std::to_string(aiSkippedDeletes) + " existing part(s)";
    // The chat remembers what the model did, not the raw JSON: that keeps the next turn
    // cheap while still telling the model which files and nodes it created.
    std::string memory = say;
    if (!aiActionSummary.empty()) {
        memory += (memory.empty() ? "" : "\n");
        memory += "[done: " + aiActionSummary + "]";
    }
    if (memory.empty()) memory = total > 0 ? "[no action was applied]" : "[answer]";
    aiPushMsg(false, memory);
    return true;
}

// ---------------------------------------------------------------------------
// Safety net for AI-generated code: syntax check, backups, crash recovery.
// ---------------------------------------------------------------------------
// Parser-only validation with the engine's own front end (no execution), so a broken
// script can never reach the JIT and take the process down.
bool StudioApp::validateScripts(std::string &firstError) {
    auto scripts = listScriptFiles();
    for (const auto &rel : scripts) {
        std::ifstream in(currentProjectDir + "/" + rel, std::ios::binary);
        if (!in) continue;
        std::stringstream ss;
        ss << in.rdbuf();
        std::string src = ss.str();
        if (src.empty()) continue;
        char *err = nullptr;
        int ok = obsidian_check(src.c_str(), rel.c_str(), &err);
        if (!ok) {
            firstError = rel + ": " + (err ? err : "syntax error");
            if (err) obsidian_free(err);
            return false;
        }
        if (err) obsidian_free(err);
        // The project can be pinned to strict Lua syntax; then Obsidronium-only sugar is an
        // error with the line to fix it, instead of silently working in one dialect only.
        // main.obs and the SDK are generated by the studio, so they are not held to the dialect.
        const bool engineFile = rel == "main.obs" || rel == "scripts/obsidian_sdk.obs" ||
                                rel == "scripts/studio_sdk.lua";
        std::string langIssue = engineFile ? std::string() : StudioLang::firstBlockingIssue(scriptLang, src);
        if (!langIssue.empty()) {
            firstError = rel + " (" + StudioLang::name(scriptLang) + " mode): " + langIssue;
            return false;
        }
    }
    return true;
}

// Every file the AI is about to overwrite is copied to _ai_backup/<relative path> first,
// so "Undo AI" and the crash recovery on the next launch can put the project back.
void StudioApp::aiBackupFile(const std::string &rel) {
    if (rel.empty() || currentProjectDir.empty()) return;
    if (rel.find("..") != std::string::npos) return;
    std::string src = currentProjectDir + "/" + rel;
    std::ifstream in(src, std::ios::binary);
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    std::string data = ss.str();
    std::string dst = currentProjectDir + "/_ai_backup/" + rel;
    auto slash = dst.find_last_of('/');
    if (slash != std::string::npos) {
        std::string dir = dst.substr(0, slash);
        // mkdir -p
        std::string acc;
        for (size_t i = 1; i < dir.size(); ++i) {
            if (dir[i] == '/') { acc = dir.substr(0, i); mkdir(acc.c_str(), 0755); }
        }
        mkdir(dir.c_str(), 0755);
    }
    std::ofstream out(dst, std::ios::binary | std::ios::trunc);
    if (out) out.write(data.data(), (std::streamsize)data.size());
}

int StudioApp::restoreAiBackups(bool report) {
    std::string base = currentProjectDir + "/_ai_backup";
    DIR *d = opendir(base.c_str());
    if (!d) return 0;
    int restored = 0;
    std::vector<std::string> dirs{""};
    std::function<void(const std::string &)> walk = [&](const std::string &rel) {
        std::string full = base + (rel.empty() ? "" : "/" + rel);
        DIR *dd = opendir(full.c_str());
        if (!dd) return;
        struct dirent *e;
        while ((e = readdir(dd)) != nullptr) {
            std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            std::string childRel = rel.empty() ? name : rel + "/" + name;
            std::string childFull = base + "/" + childRel;
            struct stat st{};
            if (stat(childFull.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) {
                walk(childRel);
                continue;
            }
            std::ifstream in(childFull, std::ios::binary);
            if (!in) continue;
            std::stringstream ss;
            ss << in.rdbuf();
            std::string data = ss.str();
            std::string target = currentProjectDir + "/" + childRel;
            auto slash = target.find_last_of('/');
            if (slash != std::string::npos) mkdir(target.substr(0, slash).c_str(), 0755);
            std::ofstream out(target, std::ios::binary | std::ios::trunc);
            if (!out) continue;
            out.write(data.data(), (std::streamsize)data.size());
            out.close();
            ++restored;
        }
        closedir(dd);
    };
    walk("");
    closedir(d);
    if (restored > 0) {
        std::string cmd = "rm -rf '" + base + "'";
        (void)system(cmd.c_str());
        if (!currentProjectDir.empty()) {
            scene = StudioScene::loadOrCreate(currentProjectDir);
            if (currentIs3D && scene.ensureEnvironment())
                scene.saveToFile(currentProjectDir + "/scene.json");
            animDocCache.clear();
            activeAnim = AnimDoc{};
            activeAnimFile.clear();
        }
        if (report)
            appendOutput("Restored " + std::to_string(restored) + " file(s) from the AI backup",
                         Col::green());
    }
    return restored;
}

// "Delete that", "remove the walls", "убери куб": only an explicit request may remove existing
// nodes. Models like to "clean up" the scene while doing something else, which used to wipe work.
bool StudioApp::aiTextAsksToDelete(const std::string &text) { return AiGuards::textAsksToDelete(text); }

static int countNodesStatic(const SceneNode &n) {
    int total = 1;
    for (const auto &c : n.children) total += countNodesStatic(c);
    return total;
}

// A script written by the AI exists as a file and a tab, but the Explorer draws the scene tree,
// so without a node the file looked missing ("я его сверху вижу, а в панельке нет").
void StudioApp::aiRegisterScriptNode(const std::string &rel) {
    if (rel.empty() || currentProjectDir.empty()) return;
    bool present = false;
    std::function<void(const SceneNode &)> scan = [&](const SceneNode &n) {
        if (n.scriptPath == rel) present = true;
        for (const auto &c : n.children) scan(c);
    };
    scan(scene.root);
    if (present) return;
    SceneNode *service = scene.findService("Scripts");
    if (!service) {
        SceneNode scripts = StudioScene::makeNode(scene.genId(), "Scripts", "Scripts");
        scripts.expanded = true;
        scene.root.children.push_back(std::move(scripts));
        service = &scene.root.children.back();
    }
    std::string stem = rel;
    auto slash = stem.find_last_of('/');
    if (slash != std::string::npos) stem = stem.substr(slash + 1);
    auto dot = stem.find('.');
    if (dot != std::string::npos) stem = stem.substr(0, dot);
    if (stem.empty()) stem = "Script";
    SceneNode node = StudioScene::makeNode(scene.genId(), stem, "Script");
    node.scriptPath = rel;
    service->children.push_back(std::move(node));
    service->expanded = true;
    scene.saveToFile(currentProjectDir + "/scene.json");
    appendOutput("AI: '" + stem + "' is in the Scripts folder of the tree", Col::muted());
}

// Writes one script through the guard: syntax check, main.obs protection, backup.
// "main.obs" is never replaced by the AI: its content is stored as an extra module and
// a single require() line is injected, so the entry point of the template keeps working.
bool StudioApp::aiWriteScript(const std::string &relIn, const std::string &contentIn,
                              std::string &err) {
    std::string rel = relIn;
    for (char &ch : rel) if (ch == '\\') ch = '/';
    while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());
    if (rel.empty() || rel.find("..") != std::string::npos) {
        err = "invalid script path";
        return false;
    }
    std::string content = contentIn;
    bool isEntry = (rel == "main.obs" || rel == "main.lua");
    if (isEntry) {
        static int entrySeq = 0;
        ++entrySeq;
        rel = "scripts/ai_main_" + std::to_string(entrySeq) + ".lua";
        appendOutput("AI: main.obs is protected, stored as " + rel + " and require()d",
                     Col::muted());
    }
    char *e = nullptr;
    if (!obsidian_check(content.c_str(), rel.c_str(), &e)) {
        err = std::string(rel) + ": " + (e ? e : "syntax error");
        if (e) obsidian_free(e);
        return false;
    }
    if (e) obsidian_free(e);
    aiBackupFile(rel);
    std::string full = currentProjectDir + "/" + rel;
    auto slash = full.find_last_of('/');
    if (slash != std::string::npos) mkdir(full.substr(0, slash).c_str(), 0755);
    std::ofstream out(full, std::ios::binary | std::ios::trunc);
    if (!out) {
        err = "cannot write " + rel;
        return false;
    }
    out << content;
    out.close();
    if (isEntry) {
        std::string module = rel;
        if (module.size() > 4 && module.compare(module.size() - 4, 4, ".lua") == 0)
            module = module.substr(0, module.size() - 4);
        if (module.rfind("scripts/", 0) == 0) module = module.substr(8);
        aiInjectRequire("scripts." + module);
    }
    aiActionSummary += (aiActionSummary.empty() ? "" : ", ") + std::string("script ") + rel;
    pushGameConsole("AI wrote " + rel, false);
    // Make the generated file reachable: it shows up as a tab in the script bar immediately,
    // and as a Script node in the Explorer tree (that is what the panel draws).
    if (std::find(openScripts.begin(), openScripts.end(), rel) == openScripts.end())
        openScripts.push_back(rel);
    aiRegisterScriptNode(rel);
    appendOutput("AI: wrote " + rel + " (" + std::to_string(content.size()) + " bytes, syntax ok)",
                 Col::green());
    return true;
}

// Makes sure main.obs/main.lua loads `module` exactly once, appending the require at the end.
bool StudioApp::aiInjectRequire(const std::string &module) {
    std::string rel;
    if (std::ifstream(currentProjectDir + "/main.obs")) rel = "main.obs";
    else if (std::ifstream(currentProjectDir + "/main.lua")) rel = "main.lua";
    else return false;
    std::string full = currentProjectDir + "/" + rel;
    std::ifstream in(full, std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    std::string src = ss.str();
    in.close();
    if (src.find("require('" + module + "')") != std::string::npos) return true;
    std::string line = "\nrequire('" + module + "')\n";
    std::string merged = src;
    if (!merged.empty() && merged.back() != '\n') merged.push_back('\n');
    merged += line;
    char *e = nullptr;
    bool ok = obsidian_check(merged.c_str(), rel.c_str(), &e) != 0;
    if (e) obsidian_free(e);
    std::string backup = rel + ".before_ai";
    if (!ok) {
        // Keep the entry point intact no matter what: the require goes first, after the header.
        auto firstLine = merged.find('\n');
        if (firstLine == std::string::npos) return false;
        appendOutput("AI: entry script left unchanged (require could not be merged)", Col::red());
        return false;
    }
    // Only back up the very first time, so repeated AI turns still undo to the original.
    if (!std::ifstream(currentProjectDir + "/_ai_backup/" + rel)) aiBackupFile(rel);
    (void)backup;
    std::ofstream out(full, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << merged;
    out.close();
    return true;
}

void StudioApp::onGameSaved(bool ok, const std::string &msg) {
    appendOutput(msg, ok ? Col::green() : Col::red());
    aiStatus = msg;
}

// ---------------------------------------------------------------------------
// Chat memory
// ---------------------------------------------------------------------------
void StudioApp::aiPushMsg(bool user, const std::string &textIn) {
    if (textIn.empty()) return;
    std::string text = textIn;
    const size_t limit = user ? 4000 : 3000;
    if (text.size() > limit) text = text.substr(0, limit) + "\n...";
    AiMsg m;
    m.user = user;
    m.text = text;
    aiChatLog.push_back(std::move(m));
    if (aiChatLog.size() > 60)
        aiChatLog.erase(aiChatLog.begin(), aiChatLog.begin() + (aiChatLog.size() - 60));
    aiChatScroll = 0;
    aiSaveChat();
}

void StudioApp::aiSaveChat() {
    if (currentProjectDir.empty()) return;
    std::string json = "[\n";
    for (size_t i = 0; i < aiChatLog.size(); ++i) {
        json += "  {\"role\":\"";
        json += aiChatLog[i].user ? "user" : "assistant";
        json += "\",\"text\":" + MiniJson::esc(aiChatLog[i].text) + "}";
        if (i + 1 < aiChatLog.size()) json += ",";
        json += "\n";
    }
    json += "]\n";
    std::ofstream out(currentProjectDir + "/ai_chat.json", std::ios::trunc);
    if (out) out << json;
    aiChatProject = currentProjectName;
}

void StudioApp::aiLoadChat() {
    aiChatLog.clear();
    aiChatScroll = 0;
    aiChatProject = currentProjectName;
    if (currentProjectDir.empty()) return;
    std::ifstream in(currentProjectDir + "/ai_chat.json");
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    JsonVal j = MiniJson::parse(ss.str());
    if (j.type != JsonVal::J_ARR) return;
    for (const auto &m : j.arr) {
        if (m.type != JsonVal::J_OBJ) continue;
        AiMsg msg;
        msg.user = m.s("role", "assistant") == "user";
        msg.text = m.s("text", "");
        if (!msg.text.empty()) aiChatLog.push_back(std::move(msg));
    }
}

void StudioApp::aiClearChat() {
    aiChatLog.clear();
    aiChatScroll = 0;
    aiStatus.clear();
    aiSaveChat();
}

// The whole conversation plus a fresh project snapshot, as an OpenRouter messages array.
// The static brief is cached: it is ~7 KB of literal text that only changes when the project or
// the scripting dialect changes, and rebuilding it on every turn was pure waste.
std::string StudioApp::aiBuildMessages(const std::string &extraSystem) {
    if (aiBriefCache.empty() || aiBriefLang != scriptLang || aiBriefProject != currentProjectName) {
        aiBriefCache = aiEngineBrief();
        aiBriefLang = scriptLang;
        aiBriefProject = currentProjectName;
    }
    std::string system = aiBriefCache;
    system += "\n\n" + aiProjectContext();
    if (!extraSystem.empty()) system += "\n\n" + extraSystem;
    system = AiPrompt::fitToBudget(system);
    std::string json = "[{\"role\":\"system\",\"content\":" + MiniJson::esc(system) + "}";
    size_t start = AiPrompt::historyStart(aiChatLog.size());
    for (size_t i = start; i < aiChatLog.size(); ++i) {
        const AiMsg &m = aiChatLog[i];
        std::string text = AiPrompt::clampText(
            m.text, (size_t)(m.user ? AiPrompt::kUserCap : AiPrompt::kAssistantCap));
        json += ",{\"role\":\"";
        json += m.user ? "user" : "assistant";
        json += "\",\"content\":" + MiniJson::esc(text) + "}";
    }
    json += "]";
    return json;
}

// ---------------------------------------------------------------------------------------------
// Effort slider (the card with the bolt, the title and the blue track).
//
// Looks like a phone settings control: rounded card, badge with a bolt, a blue title, the model
// under it and a track whose filled part is accent blue with a white thumb. Dragging the thumb
// shows a small bubble above it ("Speed 1.5x / More usage"), so the trade-off is visible while
// moving instead of after the answer arrives. Tapping anywhere on the track jumps to that stop.
// ---------------------------------------------------------------------------------------------
static const char *kEffortNames[] = {"Low", "Normal", "High", "Very high"};
static const char *kEffortSpeed[] = {"2.0x", "1.5x", "1.0x", "0.7x"};
static const int kEffortTokens[] = {700, 1500, 2600, 4000};

int StudioApp::aiEffort() const {
    int stops = aiEffortStops();
    int i = (int)std::lround(std::clamp(aiEffortT, 0.0f, 1.0f) * (float)(stops - 1));
    return std::clamp(i, 0, stops - 1);
}

int StudioApp::aiMaxTokens() const { return kEffortTokens[aiEffort()]; }

void StudioApp::setAiEffortFromX(float px) {
    if (rEffortTrack.w <= 1.0f) return;
    aiEffortT = std::clamp((px - rEffortTrack.x) / rEffortTrack.w, 0.0f, 1.0f);
}

void StudioApp::snapAiEffort() {
    int stops = aiEffortStops();
    aiEffortT = (float)aiEffort() / (float)(stops - 1);
    saveAiSettings();
}

void StudioApp::loadAiSettings() {
    std::ifstream in(projectsRoot + "/ai.json");
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    JsonVal j = MiniJson::parse(ss.str());
    if (j.type != JsonVal::J_OBJ) return;
    aiEffortT = std::clamp((float)j.d("effort", (double)aiEffortT), 0.0f, 1.0f);
}

void StudioApp::saveAiSettings() {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "{\n  \"effort\": %.4f\n}\n", aiEffortT);
    std::ofstream out(projectsRoot + "/ai.json", std::ios::trunc);
    if (out) out << buf;
}

void StudioApp::drawEffortCard(const Rect &card, float pxSize) {
    const float rad = 12.0f * density;
    const int effort = aiEffort();
    emitRoundRect(card.x, card.y, card.w, card.h, rad, Col::panel());
    emitRoundRect(card.x, card.y, card.w, card.h, rad, StudioFont::rgba(255, 255, 255, 10));

    // Badge with a bolt.
    float badge = 30.0f * density;
    Rect rBadge{card.x + 10.0f * density, card.y + 9.0f * density, badge, badge};
    emitRoundRect(rBadge.x, rBadge.y, rBadge.w, rBadge.h, 8.0f * density, Col::btn());
    {
        float cx = rBadge.x + rBadge.w * 0.5f;
        float cy = rBadge.y + rBadge.h * 0.5f;
        float s = badge * 0.42f;
        uint32_t bolt = Col::accent();
        emitTriangle(cx + 0.10f * s, cy - 1.05f * s, cx - 0.62f * s, cy + 0.16f * s,
                     cx - 0.02f * s, cy + 0.16f * s, bolt);
        emitTriangle(cx - 0.10f * s, cy + 1.05f * s, cx + 0.62f * s, cy - 0.16f * s,
                     cx + 0.02f * s, cy - 0.16f * s, bolt);
    }

    float titleX = rBadge.x + rBadge.w + 9.0f * density;
    emitText(kEffortNames[effort], titleX, card.y + 8.0f * density, 11.0f * density,
             Col::accent(), card.w - (titleX - card.x) - 44.0f * density);
    std::string sub = aiModel.empty() ? std::string("no model") : aiModel;
    if (sub.size() > 30) sub = sub.substr(0, 29) + "..";
    emitText(sub + "  >", titleX, card.y + 24.0f * density, 7.4f * density, Col::muted(),
             card.w - (titleX - card.x) - 12.0f * density);

    // Refresh arrow on the right, like the screenshot's reset control.
    float raX = card.x + card.w - 30.0f * density;
    float raY = card.y + 12.0f * density;
    emitCircleOutline(raX + 7.0f * density, raY + 7.0f * density, 6.0f * density,
                      1.6f * density, Col::muted());
    addHitBox({raX - 6.0f * density, raY - 6.0f * density, 26.0f * density, 26.0f * density},
              [this]() { aiEffortT = 0.3334f; saveAiSettings(); });

    // Track.
    float trackH = 15.0f * density;
    float trackY = card.y + card.h - trackH - 9.0f * density;
    float trackX = card.x + 10.0f * density;
    float trackW = card.w - 20.0f * density;
    rEffortTrack = {trackX, trackY, trackW, trackH};
    emitRoundRect(trackX, trackY, trackW, trackH, trackH * 0.5f, Col::btn());
    float t = std::clamp(aiEffortT, 0.0f, 1.0f);
    float fillW = std::max(trackH, trackW * t);
    emitRoundRect(trackX, trackY, fillW, trackH, trackH * 0.5f, Col::accent());
    // Three faint dots in the filled part, as in the reference.
    for (int i = 0; i < 3; ++i) {
        if (fillW < 46.0f * density) break;
        emitCircle(trackX + 16.0f * density + (float)i * 9.0f * density,
                   trackY + trackH * 0.5f, 1.3f * density, StudioFont::rgba(255, 255, 255, 120));
    }
    // Thumb.
    float thumbR = std::max(9.0f * density, trackH * 0.62f);
    float thumbX = std::clamp(trackX + trackW * t, trackX + thumbR * 0.5f, trackX + trackW - thumbR * 0.5f);
    float thumbY = trackY + trackH * 0.5f;
    emitCircle(thumbX, thumbY, thumbR + 1.0f * density, StudioFont::rgba(0, 0, 0, 60));
    emitCircle(thumbX, thumbY, thumbR, StudioFont::rgba(255, 255, 255, 255));

    // Bubble while dragging: what this setting costs.
    if (aiEffortActive) {
        float w = 132.0f * density;
        float h = 34.0f * density;
        float bx = std::clamp(thumbX - w * 0.5f, card.x, card.x + card.w - w);
        float by = card.y - h - 4.0f * density;
        emitRoundRect(bx, by, w, h, 9.0f * density, StudioFont::rgba(17, 24, 39, 245));
        emitText(std::string("Speed ") + kEffortSpeed[effort], bx + 9.0f * density,
                 by + 6.0f * density, 8.6f * density, StudioFont::rgba(255, 255, 255, 255),
                 w - 18.0f * density);
        emitText("More usage", bx + 9.0f * density, by + 19.0f * density, 7.4f * density,
                 StudioFont::rgba(203, 213, 225, 255), w - 18.0f * density);
    }
    // Whole track is a hit area: tap to jump, drag the thumb to sweep.
    addHitBox(rEffortTrack, [this]() {});
}

void StudioApp::aiRequest(const std::string &extraSystem) {
    if (!callbacks.aiChat) {
        aiBusy = false;
        aiStatus = "Network bridge unavailable";
        return;
    }
    obsidianSetBreadcrumb("ai_chat");
    callbacks.aiChat(aiKey, aiModel, aiBuildMessages(extraSystem), aiMaxTokens());
}

// Wraps the conversation and paints the visible page. Scrolling is measured in lines from
// the newest message, so the newest answer is always on screen after a reply.
void StudioApp::renderAiChat(float x, float y, float w, float h, float pxSize) {
    float maxW = w - 22.0f * density;
    // Re-wrap only when something actually changed: the size of the log, the size of the newest
    // message, the panel width, the font size or the busy marker.
    unsigned long long key = 1469598103934665603ull;
    auto mix = [&key](unsigned long long v) {
        key ^= v;
        key *= 1099511628211ull;
    };
    mix((unsigned long long)aiChatLog.size());
    mix((unsigned long long)maxW);
    mix((unsigned long long)(pxSize * 100.0f));
    mix(aiBusy ? 1u : 0u);
    if (!aiChatLog.empty()) mix((unsigned long long)aiChatLog.back().text.size());
    if (key != aiLinesKey) {
        aiLinesKey = key;
        aiLines.clear();
        buildAiLines(maxW, pxSize);
    }
    const std::vector<AiLine> &lines = aiLines;
    float lineH = pxSize + 3.0f * density;
    int visible = std::max(1, (int)(h / lineH));
    int total = (int)lines.size();
    int maxScroll = std::max(0, total - visible);
    if (aiChatScroll > maxScroll) aiChatScroll = maxScroll;
    if (aiChatScroll < 0) aiChatScroll = 0;
    int startIdx = std::max(0, total - visible - aiChatScroll);
    float ly = y;
    for (int i = startIdx; i < std::min(total, startIdx + visible); ++i) {
        if (!lines[(size_t)i].text.empty())
            emitText(lines[(size_t)i].text, x + (lines[(size_t)i].user ? 10.0f * density : 2.0f * density),
                     ly, pxSize, lines[(size_t)i].col, maxW);
        ly += lineH;
    }
    if (total > visible) {
        addBtn({x + w - 40.0f * density, y, 18.0f * density, 16.0f * density}, "^",
               Col::btn(), Col::text(), 7.5f * density, [this, visible]() {
                   aiChatScroll += visible;
               });
        addBtn({x + w - 20.0f * density, y, 18.0f * density, 16.0f * density}, "v",
               Col::btn(), Col::text(), 7.5f * density, [this, visible]() {
                   aiChatScroll = std::max(0, aiChatScroll - visible);
               });
    }
}

// The actual wrap. Called from renderAiChat only when the cache key changes.
void StudioApp::buildAiLines(float maxW, float pxSize) {
    for (const auto &m : aiChatLog) {
        std::string body = (m.user ? "> " : "") + m.text;
        uint32_t col = m.user ? Col::accent() : Col::text();
        std::string cur;
        for (size_t i = 0; i < body.size(); ++i) {
            char ch = body[i];
            bool brk = (ch == '\n');
            if (!brk && font.measureWidth(cur + ch, pxSize) > maxW) brk = true;
            if (brk) {
                aiLines.push_back({cur, col, m.user});
                cur.clear();
                if (ch == '\n') continue;
            }
            cur.push_back(ch);
        }
        if (!cur.empty()) aiLines.push_back({cur, col, m.user});
        aiLines.push_back({"", Col::muted(), false});
    }
    if (aiBusy) aiLines.push_back({"... thinking", Col::accent(), false});
}

void StudioApp::aiSend() {
    if (aiBusy) return;
    if (currentProjectDir.empty()) {
        aiStatus = "Open a project first";
        return;
    }
    if (aiChatProject != currentProjectName) aiLoadChat();
    if (aiKey.empty()) {
        aiStatus = "Enter your OpenRouter API key first";
        if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
        promptTitle = "OpenRouter API Key (sk-or-...)";
        promptValue.clear();
        promptExtra = "AI";
        promptTargetKey = "AiKey";
        modal = ModalKind::TEXT_PROMPT;
        return;
    }
    std::string text = aiPrompt;
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
    while (!text.empty() && (text.front() == '\n' || text.front() == ' ')) text.erase(text.begin());
    if (text.empty()) {
        aiStatus = "Type a message";
        return;
    }
    if (runningLua) stopSim();
    if (currentIs3D) scene.saveToFile(currentProjectDir + "/scene.json");
    saveActiveScript();
    // Snapshot the project files and the scene as they are now, so "Undo AI" can put the whole
    // turn back - not just the scripts. This is also what brings a project back after a crash.
    aiBackupFile("scene.json");
    aiTurnMayDelete = aiTextAsksToDelete(text);
    aiCreatedThisTurn.clear();
    aiSkippedDeletes = 0;
    aiSceneNodesBefore = countNodesStatic(scene.root);
    aiPrompt.clear();
    aiPromptFocused = false;
    if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
    aiPushMsg(true, text);
    aiBusy = true;
    aiRetryUsed = false;
    aiLastScriptError.clear();
    aiAppliedActions = 0;
    aiStatus = "Thinking...";
    aiRequest("");
}

void StudioApp::aiRepairStep(const std::string &reason) {
    aiBusy = true;
    aiStatus = "Fixing the answer...";
    std::string extra = "IMPORTANT: your previous answer was rejected: " + reason +
                       "\nReturn the SAME intent as ONE valid JSON object and nothing else.\n"
                       "YOUR PREVIOUS ANSWER WAS:\n" + aiLastRaw;
    aiRequest(extra);
}

// One request, one answer: the panel says "Thinking..." until it arrives. Streaming used to push
// the partial text into this function several times a second, which re-copied the whole answer
// every time and made the chat flicker.
void StudioApp::onAiResult(bool ok, const std::string &content) {
    if (!ok) {
        aiBusy = false;
        aiStatus = "Error: " + content;
        appendOutput("AI error: " + content, Col::red());
        aiPushMsg(false, "! " + content);
        return;
    }
    aiLastRaw = content;
    aiLastScriptError.clear();
    bool applied = aiApplyResponse(content);
    if ((!applied || !aiLastScriptError.empty()) && !aiRetryUsed) {
        aiRetryUsed = true;
        std::string reason = !aiLastScriptError.empty()
            ? ("a script was rejected by the engine parser: " + aiLastScriptError +
               ". Use indentation blocks and 'func name(args):', no braces, no semicolons")
            : "the answer could not be parsed as the JSON object described in the brief";
        aiRepairStep(reason);
        return;
    }
    aiBusy = false;
    if (!applied) {
        aiStatus = "Model answer was not valid JSON";
        appendOutput("AI: " + content, Col::text());
        aiPushMsg(false, content);
    }
}

void StudioApp::onAiModels(const std::string &list) {
    aiModels.clear();
    std::istringstream ss(list);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        aiModels.push_back(line);
    }
    aiStatus = aiModels.empty() ? "Model list is empty"
                                : (std::to_string(aiModels.size()) + " free models from OpenRouter");
}

// ---------------------------------------------------------------------------
// In-game HUD: FPS + console. Works in Play mode and in exported games, so a crash-free
// game can also tell the player what its script printed or why it stopped.
// ---------------------------------------------------------------------------
void StudioApp::pushGameConsole(const std::string &text, bool error) {
    if (text.empty()) return;
    std::string cur;
    for (char ch : text) {
        if (ch == '\n') {
            if (!cur.empty()) {
                gameConsole.push_back({gameTime, cur, error});
                cur.clear();
            }
        } else if (ch != '\r') {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) gameConsole.push_back({gameTime, cur, error});
    while (gameConsole.size() > 40) gameConsole.erase(gameConsole.begin());
}

void StudioApp::renderGameOverlay(const Rect &area) {
    if (area.w < 40 || area.h < 40) return;
    pushBatch(true, area);
    float fs = 8.4f * density;
    if (gfx.showFps) {
        // Parts drawn + culled tells you whether a scene is heavy on the CPU side at all, and the
        // frame time is what actually decides between 30 and 60 Hz.
        char buf[64];
        if (drawnMeshCount > 0 || culledMeshCount > 0) {
            std::snprintf(buf, sizeof(buf), "FPS %d  %d parts%s", (int)std::lround(fpsValue),
                          drawnMeshCount,
                          culledMeshCount > 0 ? ("  " + std::to_string(culledMeshCount) + " culled").c_str() : "");
        } else {
            std::snprintf(buf, sizeof(buf), "FPS %d", (int)std::lround(fpsValue));
        }
        float w = font.measureWidth(buf, fs) + 12 * density;
        Rect r{area.x + 6 * density, area.y + 6 * density, w, fs + 8 * density};
        emitRect(r.x, r.y, r.w, r.h, StudioFont::rgba(12, 12, 12, 190));
        emitRectOutline(r.x, r.y, r.w, r.h, 1.0f, StudioFont::rgba(60, 60, 60, 220));
        emitText(buf, r.x + 6 * density, r.y + 4 * density, fs,
                 fpsValue >= 50.0f ? Col::green() : (fpsValue >= 28.0f ? Col::accent() : Col::red()),
                 r.w - 8 * density);
    }
    if (gfx.showConsole && !gameConsole.empty()) {
        // Errors stay; prints fade after 8 seconds.
        std::vector<const GameLogLine *> visible;
        for (const auto &line : gameConsole) {
            if (line.error || gameTime - line.time < 8.0f) visible.push_back(&line);
        }
        while (visible.size() > 6) visible.erase(visible.begin());
        if (!visible.empty()) {
            float lh = fs + 3 * density;
            float boxH = (float)visible.size() * lh + 8 * density;
            float boxW = area.w - 12 * density;
            Rect r{area.x + 6 * density, area.y + area.h - boxH - 6 * density, boxW, boxH};
            emitRect(r.x, r.y, r.w, r.h, StudioFont::rgba(10, 10, 10, 200));
            emitRectOutline(r.x, r.y, r.w, r.h, 1.0f, StudioFont::rgba(60, 60, 60, 220));
            float ly = r.y + 4 * density;
            for (const auto *line : visible) {
                emitText(line->text, r.x + 5 * density, ly, fs,
                         line->error ? StudioFont::rgba(255, 96, 96, 255) : Col::text(),
                         r.w - 10 * density);
                ly += lh;
            }
        }
    }
}

void StudioApp::buildModal() {
    pushBatch(false, {});
    emitRect(0, 0, width, height, StudioFont::rgba(0, 0, 0, 165));
    addHitBox({0, 0, width, height}, [this]() {
        if (modal != ModalKind::TEXT_PROMPT) modal = ModalKind::NONE;
    });

    bool wideModal = (modal == ModalKind::SKY || modal == ModalKind::COLOR || modal == ModalKind::EXPORT ||
                      modal == ModalKind::AI || modal == ModalKind::AI_MODELS);
    float mw = std::min(width - 20 * density, wideModal ? 440.0f * density : 350.0f * density);
    float mh = std::min(height - 20 * density, wideModal ? 330.0f * density : 350.0f * density);
    if (modal == ModalKind::TEXT_PROMPT) mh = 132.0f * density;
    Rect box{(width - mw) * 0.5f, (height - mh) * 0.5f, mw, mh};
    emitRect(box.x, box.y, box.w, box.h, Col::panel());
    emitRectOutline(box.x, box.y, box.w, box.h, 1.5f, Col::border());
    addHitBox(box, []() {});

    float fs = 9.0f * density;
    float pad = 9.0f * density;
    float y = box.y + pad;

    auto closeBtn = [&](const std::string &title) {
        emitText(title, box.x + pad, y, 10.5f * density, Col::text(), mw - 44 * density);
        Rect rc{box.x + box.w - 30 * density, y - 3 * density, 24 * density, 24 * density};
        addBtn(rc, "X", Col::btn(), Col::muted(), fs, [this]() {
            modal = ModalKind::NONE;
            if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
        });
        y += 26.0f * density;
    };

    if (modal == ModalKind::INSERT) {
        closeBtn("Add Node (3D / Group / Logic)");
        const char *cls[] = {
            "Box", "Wedge", "Sphere", "Cylinder",
            "Plane", "GltfModel", "Model", "Folder",
            "StaticBody3D", "RigidBody3D", "CollisionBox", "CollisionSphere",
            "Area3D", "Camera3D", "DirectionalLight3D", "PointLight3D",
            "Script"
        };
        float cw = (mw - pad * 3) * 0.5f;
        for (int i = 0; i < 17; ++i) {
            float x = box.x + pad + (i % 2) * (cw + pad);
            float ry = y + (i / 2) * 22 * density;
            if (ry + 19 * density > box.y + box.h - 4) break;
            std::string cn = cls[i];
            addBtn({x, ry, cw, 19 * density}, cn, Col::btn(), Col::text(), 8.1f * density, [this, cn]() {
                if (cn == "GltfModel") {
                    modal = ModalKind::NONE;
                    if (callbacks.openModelPicker) callbacks.openModelPicker(currentProjectName, "");
                    return;
                }
                SceneNode *parent = insertParentId.empty() ? nullptr : scene.findById(insertParentId);
                if (!parent) {
                    if (cn == "Script") parent = scene.findService("Scripts");
                    else parent = scene.findService("World3D");
                }
                if (auto *created = scene.createNode(parent, cn, cn + std::to_string(scene.nextId))) {
                    selectedId = created->id;
                    if (cn == "Script") {
                        created->scriptPath = "scripts/" + created->name + ".obs";
                        openScript(created->scriptPath);
                    }
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }
                modal = ModalKind::NONE;
            });
        }
    } else if (modal == ModalKind::NEW_PROJECT) {
        closeBtn("Create New Project");
        addBtn({box.x + pad, y, mw - pad * 2, 34 * density},
               "3D Example (Demo World)", Col::btnAct(), Col::text(), fs, [this]() {
                   promptTitle = "New 3D Example Name"; promptValue = "Demo3D"; promptTargetKey = "New3DExample";
                   modal = ModalKind::TEXT_PROMPT;
               });
        y += 42 * density;
        addBtn({box.x + pad, y, mw - pad * 2, 34 * density},
               "3D From Scratch (With Player)", Col::green(), Col::text(), fs, [this]() {
                   promptTitle = "New 3D Scratch Name"; promptValue = "MyGame3D"; promptTargetKey = "New3DScratch";
                   modal = ModalKind::TEXT_PROMPT;
               });
        y += 42 * density;
        addBtn({box.x + pad, y, mw - pad * 2, 34 * density},
               "2D Canvas (Obsidronium)", Col::btn(), Col::text(), fs, [this]() {
                   promptTitle = "New 2D Project Name"; promptValue = "Game2D"; promptTargetKey = "New2D";
                   modal = ModalKind::TEXT_PROMPT;
               });
    } else if (modal == ModalKind::REPARENT) {
        closeBtn("Move Into Folder / Model");
        std::vector<const SceneNode *> containers;
        scene.collectContainers(containers);
        for (size_t i = 0; i < containers.size(); ++i) {
            float ry = y + i * 26 * density;
            if (ry + 22 * density > box.y + box.h - 4) break;
            std::string dstId = containers[i]->id;
            std::string dstLabel = containers[i]->name + "  [" + containers[i]->className + "]";
            addBtn({box.x + pad, ry, mw - pad * 2, 22 * density}, dstLabel, Col::btn(), Col::text(), 8.5f * density, [this, dstId]() {
                std::vector<std::string> ids = multiSelectedIds;
                if (ids.empty() && !selectedId.empty()) ids.push_back(selectedId);
                for (const auto &id : ids) scene.reparentNode(id, dstId);
                multiSelectedIds.clear();
                multiSelectMode = false;
                scene.saveToFile(currentProjectDir + "/scene.json");
                modal = ModalKind::NONE;
            });
        }
    } else if (modal == ModalKind::COLOR) {
        std::string title = (promptTargetKey == "SkyTop") ? "Sky Top Color"
                          : ((promptTargetKey == "SkyBot") ? "Sky Horizon Color" : "Object Color");
        closeBtn(title);
        float areaH = (box.y + box.h - pad) - y;
        float barW = 20.0f * density;
        float rightW = std::max(106.0f * density, mw * 0.34f);
        float maxRadW = (mw - pad * 4 - barW - rightW) * 0.5f;
        float rad = std::max(34.0f * density, std::min(areaH * 0.48f, maxRadW));
        float cx = box.x + pad + rad;
        float cy = y + areaH * 0.5f;
        Rect valBar{cx + rad + pad, cy - rad, barW, rad * 2.0f};
        emitColorWheel(cx, cy, rad, valBar);

        float rx = valBar.x + valBar.w + pad;
        float rw = box.x + box.w - pad - rx;
        float ry = y + 2 * density;
        uint32_t curArgb = wheelArgb();
        emitRect(rx, ry, rw, 28 * density, Col::argbToUi(curArgb));
        emitRectOutline(rx, ry, rw, 28 * density, 1.0f, Col::border());
        ry += 34 * density;

        addBtn({rx, ry, rw, 24 * density}, "Hex " + fmtHexColor(curArgb), Col::btn(), Col::text(), 8.3f * density, [this, curArgb]() {
            promptTitle = "Custom Hex (#RRGGBB)";
            promptValue = fmtHexColor(curArgb);
            promptExtra = "COLOR";
            promptTargetKey = "HexColor";
            modal = ModalKind::TEXT_PROMPT;
        });
        ry += 30 * density;

        static const uint32_t quick[6] = {
            0xFFF8FAFC, 0xFFDC4C46, 0xFF3B82F6,
            0xFF22C55E, 0xFFFACC15, 0xFF1E293B
        };
        float sw = (rw - 8 * density) / 3.0f;
        for (int i = 0; i < 6; ++i) {
            Rect sr{rx + (i % 3) * (sw + 4 * density), ry + (i / 3) * 24 * density, sw, 20 * density};
            emitRect(sr.x, sr.y, sr.w, sr.h, Col::argbToUi(quick[i]));
            emitRectOutline(sr.x, sr.y, sr.w, sr.h, 1.0f, Col::border());
            uint32_t cval = quick[i];
            addHitBox(sr, [this, cval]() {
                syncWheelFromArgb(cval);
                applyWheelColor(true);
            });
        }
        ry += 54 * density;
        addBtn({rx, std::min(ry, box.y + box.h - pad - 24 * density), rw, 24 * density},
               "Done", Col::btnAct(), Col::text(), fs, [this]() {
                   applyWheelColor(true);
                   if (promptTargetKey == "SkyTop" || promptTargetKey == "SkyBot") {
                       promptTargetKey.clear();
                       modal = ModalKind::SKY;
                   } else {
                       modal = ModalKind::NONE;
                   }
               });
    } else if (modal == ModalKind::SKY) {
        closeBtn("Sky & Atmosphere");
        if (!scene.findEnvironment() && !currentProjectDir.empty()) scene.ensureEnvironment();
        SceneNode *env = scene.findEnvironment();
        struct SkyDef { const char *name; uint32_t top, bot; float ct; };
        static const SkyDef presets[] = {
            {"Day",      0xFF1E6EC4, 0xFF8CC4F2, 14.0f},
            {"Sunset",   0xFF4A2559, 0xFFF97316, 18.5f},
            {"Night",    0xFF0A1224, 0xFF1E2B47, 23.0f},
            {"Overcast", 0xFF64748B, 0xFFCBD5E1, 12.0f},
            {"Space",    0xFF03050C, 0xFF111827,  0.0f}
        };
        // Row 1: 5 presets
        float pw = (mw - pad * 2 - 4 * 4 * density) / 5.0f;
        for (int i = 0; i < 5; ++i) {
            float x = box.x + pad + i * (pw + 4 * density);
            bool cur = env && env->skyPreset == presets[i].name;
            addBtn({x, y, pw, 22 * density}, presets[i].name, cur ? Col::btnAct() : Col::btn(), Col::text(), 8.0f * density, [this, i]() {
                if (auto *e = scene.findEnvironment()) {
                    e->skyPreset = presets[i].name;
                    e->skyTopColor = presets[i].top;
                    e->skyBotColor = presets[i].bot;
                    e->clockTime = presets[i].ct;
                    syncWheelFromArgb(skyEditBot ? e->skyBotColor : e->skyTopColor);
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }
            });
        }
        y += 26 * density;

        // Row 2: Target switch (Sky Top / Horizon) + ClockTime
        uint32_t topC = env ? env->skyTopColor : 0xFF1E6EC4;
        uint32_t botC = env ? env->skyBotColor : 0xFF8CC4F2;
        float ct = env ? env->clockTime : 14.0f;
        float tw = (mw - pad * 2 - 8 * density) / 3.0f;
        addBtn({box.x + pad, y, tw, 22 * density}, "Sky Top",
               !skyEditBot ? Col::btnAct() : Col::btn(), Col::text(), 8.2f * density, [this, topC]() {
                   skyEditBot = false;
                   syncWheelFromArgb(topC);
               });
        emitRect(box.x + pad + tw - 14 * density, y + 4 * density, 10 * density, 14 * density, Col::argbToUi(topC));

        addBtn({box.x + pad + tw + 4 * density, y, tw, 22 * density}, "Horizon",
               skyEditBot ? Col::btnAct() : Col::btn(), Col::text(), 8.2f * density, [this, botC]() {
                   skyEditBot = true;
                   syncWheelFromArgb(botC);
               });
        emitRect(box.x + pad + tw * 2 + 4 * density - 14 * density, y + 4 * density, 10 * density, 14 * density, Col::argbToUi(botC));

        addBtn({box.x + pad + (tw + 4 * density) * 2, y, tw - 44 * density, 22 * density},
               "Time: " + fmtNum(ct) + "h", Col::btn(), Col::text(), 7.8f * density, [this, ct]() {
                   promptTitle = "ClockTime (0..24)"; promptValue = fmtNum(ct);
                   promptExtra = "SKY"; promptTargetKey = "ClockTime"; modal = ModalKind::TEXT_PROMPT;
               });
        addBtn({box.x + pad + (tw + 4 * density) * 2 + tw - 42 * density, y, 20 * density, 22 * density},
               "-", Col::btn(), Col::text(), 8.5f * density, [this]() {
                   if (auto *e = scene.findEnvironment()) {
                       e->clockTime = std::fmod(e->clockTime + 23.0f, 24.0f);
                       applyClockTimeToEnv(e, true);
                       syncWheelFromArgb(skyEditBot ? e->skyBotColor : e->skyTopColor);
                       scene.saveToFile(currentProjectDir + "/scene.json");
                   }
               });
        addBtn({box.x + pad + (tw + 4 * density) * 2 + tw - 20 * density, y, 20 * density, 22 * density},
               "+", Col::btn(), Col::text(), 8.5f * density, [this]() {
                   if (auto *e = scene.findEnvironment()) {
                       e->clockTime = std::fmod(e->clockTime + 1.0f, 24.0f);
                       applyClockTimeToEnv(e, true);
                       syncWheelFromArgb(skyEditBot ? e->skyBotColor : e->skyTopColor);
                       scene.saveToFile(currentProjectDir + "/scene.json");
                   }
               });
        y += 28 * density;

        // Row 2b: panorama sky image (equirectangular) instead of the flat gradient
        {
            SceneNode *env2 = scene.findEnvironment();
            std::string skyTex = env2 ? env2->skyTexture : std::string();
            float rot = env2 ? env2->skyTextureRotation : 0.0f;
            std::string skyLbl = skyTex.empty() ? std::string("Gradient sky") : skyTex;
            auto sl = skyLbl.find_last_of('/');
            if (sl != std::string::npos) skyLbl = skyLbl.substr(sl + 1);
            float bw = std::min(mw * 0.30f, 96.0f * density);
            addBtn({box.x + pad, y, bw, 22 * density},
                   skyTex.empty() ? "Sky Image" : "Change", Col::btn(), Col::text(), 8.0f * density, [this]() {
                       if (auto *e = scene.findEnvironment(); e && callbacks.openTexturePicker) {
                           callbacks.openTexturePicker(currentProjectName, e->id);
                       }
                   });
            addBtn({box.x + pad + bw + 4 * density, y, 52 * density, 22 * density},
                   "Clear", Col::btn(), Col::muted(), 7.8f * density, [this]() {
                       if (auto *e = scene.findEnvironment()) {
                           e->skyTexture.clear();
                           e->skyTextureRotation = 0.0f;
                           skyLoadedPath.clear();
                           skyRgba.clear();
                           skyW = skyH = 0;
                           skyVersion++;
                           skyVerts.clear();
                           scene.saveToFile(currentProjectDir + "/scene.json");
                           appendOutput("Sky texture cleared", Col::muted());
                       }
                   });
            emitText(skyLbl, box.x + pad + bw + 60 * density, y + 5 * density, 7.6f * density,
                     skyTex.empty() ? Col::muted() : Col::accent(),
                     std::max(24.0f, mw - pad * 4 - bw - 62 * density));
            y += 24 * density;
            addBtn({box.x + pad, y, std::min(mw * 0.30f, 96.0f * density), 22 * density},
                   "Rot: " + fmtNum(rot) + "\xC2\xB0", Col::btn(), Col::text(), 7.8f * density, [this]() {
                       if (auto *e = scene.findEnvironment()) {
                           e->skyTextureRotation = 0.0f;
                           scene.saveToFile(currentProjectDir + "/scene.json");
                       }
                   });
            addBtn({box.x + pad + std::min(mw * 0.30f, 96.0f * density) + 4 * density, y, 34 * density, 22 * density},
                   "-15", Col::btn(), Col::text(), 7.8f * density, [this]() {
                       if (auto *e = scene.findEnvironment()) {
                           e->skyTextureRotation = std::fmod(e->skyTextureRotation + 345.0f, 360.0f);
                           scene.saveToFile(currentProjectDir + "/scene.json");
                       }
                   });
            addBtn({box.x + pad + std::min(mw * 0.30f, 96.0f * density) + 40 * density, y, 34 * density, 22 * density},
                   "+15", Col::btn(), Col::text(), 7.8f * density, [this]() {
                       if (auto *e = scene.findEnvironment()) {
                           e->skyTextureRotation = std::fmod(e->skyTextureRotation + 15.0f, 360.0f);
                           scene.saveToFile(currentProjectDir + "/scene.json");
                       }
                   });
            emitText("Panorama 2:1 (equirect) - clouds, space, night sky", 
                     box.x + pad + 80 * density, y + 5 * density, 7.2f * density, Col::muted(),
                     std::max(20.0f, mw - pad * 2 - 82 * density));
            y += 26 * density;
        }

        // Row 3: Live HSV Color Wheel + Brightness bar + Gradient Preview & Hex input
        float areaH = (box.y + box.h - pad) - y;
        float barW = 20.0f * density;
        float rightW = std::max(106.0f * density, mw * 0.34f);
        float maxRadW = (mw - pad * 4 - barW - rightW) * 0.5f;
        float rad = std::max(34.0f * density, std::min(areaH * 0.48f, maxRadW));
        float cx = box.x + pad + rad;
        float cy = y + areaH * 0.5f;
        Rect valBar{cx + rad + pad, cy - rad, barW, rad * 2.0f};
        emitColorWheel(cx, cy, rad, valBar);

        float rx = valBar.x + valBar.w + pad;
        float rw = box.x + box.w - pad - rx;
        float ry = y;
        // Sky gradient preview box (top -> horizon)
        float prevH = std::max(38.0f * density, areaH * 0.34f);
        {
            if (uiBatches.empty()) pushBatch(false, {});
            auto &v = uiBatches.back().verts;
            float u = 1.5f / StudioFont::kAtlasSize;
            uint32_t uiT = Col::argbToUi(topC), uiB = Col::argbToUi(botC);
            v.push_back({rx, ry, u, u, uiT});
            v.push_back({rx + rw, ry, u, u, uiT});
            v.push_back({rx + rw, ry + prevH, u, u, uiB});
            v.push_back({rx, ry, u, u, uiT});
            v.push_back({rx + rw, ry + prevH, u, u, uiB});
            v.push_back({rx, ry + prevH, u, u, uiB});
            emitRectOutline(rx, ry, rw, prevH, 1.0f, Col::border());
        }
        ry += prevH + 6 * density;

        uint32_t activeC = skyEditBot ? botC : topC;
        addBtn({rx, ry, rw, 24 * density}, "Hex " + fmtHexColor(activeC), Col::btn(), Col::text(), 8.2f * density, [this, activeC]() {
            promptTitle = skyEditBot ? "Horizon Hex (#RRGGBB)" : "Sky Top Hex (#RRGGBB)";
            promptValue = fmtHexColor(activeC);
            promptExtra = "SKY";
            promptTargetKey = "HexColor";
            modal = ModalKind::TEXT_PROMPT;
        });
        ry += 29 * density;
        addBtn({rx, std::min(ry, box.y + box.h - pad - 24 * density), rw, 24 * density},
               "Done", Col::btnAct(), Col::text(), fs, [this]() {
                   applyWheelColor(true);
                   modal = ModalKind::NONE;
               });
    } else if (modal == ModalKind::SHAPE) {
        closeBtn("Mesh Shape & Geometry");
        const char *sh[] = {"Box", "Wedge", "Sphere", "Cylinder", "Plane"};
        float sw = (mw - pad * 4) / 3.0f;
        for (int i = 0; i < 5; ++i) {
            std::string sname = sh[i];
            float rx = box.x + pad + (i % 3) * (sw + pad);
            float ry = y + (i / 3) * 26 * density;
            bool cur = selectedNode() && selectedNode()->shape() == sname;
            addBtn({rx, ry, sw, 22 * density}, sname, cur ? Col::btnAct() : Col::btn(), Col::text(), fs, [this, sname]() {
                if (auto *n = selectedNode()) {
                    n->setShape(sname);
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }
            });
        }
        y += 58 * density;
        emitText("Smoothness / Polygons (Circle / Sphere / Cylinder)", box.x + pad, y, 7.8f * density, Col::muted(), mw - pad * 2);
        y += 14 * density;
        static const int segOpts[] = {8, 12, 16, 24, 32, 48};
        float pw = (mw - pad * 2 - 5 * 3 * density) / 6.0f;
        for (int i = 0; i < 6; ++i) {
            int sv = segOpts[i];
            bool cur = selectedNode() && selectedNode()->segments == sv;
            addBtn({box.x + pad + i * (pw + 3 * density), y, pw, 22 * density}, std::to_string(sv),
                   cur ? Col::btnAct() : Col::btn(), Col::text(), 8.0f * density, [this, sv]() {
                       if (auto *n = selectedNode()) {
                           n->segments = sv;
                           scene.saveToFile(currentProjectDir + "/scene.json");
                       }
                   });
        }
        y += 30 * density;
        emitText("Corner Roundness (Box / Square)", box.x + pad, y, 7.8f * density, Col::muted(), mw - pad * 2);
        y += 14 * density;
        static const float radOpts[] = {0.0f, 0.1f, 0.2f, 0.35f, 0.48f};
        float rw = (mw - pad * 2 - 4 * 3 * density) / 5.0f;
        for (int i = 0; i < 5; ++i) {
            float rv = radOpts[i];
            bool cur = selectedNode() && std::fabs(selectedNode()->cornerRadius - rv) < 0.03f;
            addBtn({box.x + pad + i * (rw + 3 * density), y, rw, 22 * density}, fmtNum(rv),
                   cur ? Col::btnAct() : Col::btn(), Col::text(), 8.0f * density, [this, rv]() {
                       if (auto *n = selectedNode()) {
                           n->cornerRadius = rv;
                           scene.saveToFile(currentProjectDir + "/scene.json");
                       }
                   });
        }
    } else if (modal == ModalKind::SETTINGS) {
        closeBtn("Studio & Font Settings");
        auto save = [this]() {
            if (callbacks.savePrefs) callbacks.savePrefs(prefFontFamily, prefFontSize, prefTheme, prefTabSpaces, prefLineNumbers, prefCustomFontPath);
        };
        const char *famNames[] = {"Mono", "Sans", "Serif", "Bold"};
        addBtn({box.x + pad, y, mw - pad * 2, 24 * density},
               std::string("Font Family: ") + famNames[prefFontFamily & 3], Col::btn(), Col::text(), fs, [this, save]() {
                   prefFontFamily = (prefFontFamily + 1) % 4;
                   applyFont(prefCustomFontPath, prefFontFamily);
                   save();
               });
        y += 28 * density;
        addBtn({box.x + pad, y, mw - pad * 2, 24 * density},
               "Import Custom .TTF / .OTF Font", Col::btnAct(), Col::text(), fs, [this]() {
                   if (callbacks.openFontPicker) callbacks.openFontPicker();
               });
        y += 28 * density;
        if (!prefCustomFontPath.empty()) {
            addBtn({box.x + pad, y, mw - pad * 2, 22 * density},
                   "Reset Custom Font", Col::btn(), Col::muted(), fs, [this, save]() {
                       prefCustomFontPath.clear();
                       applyFont("", prefFontFamily);
                       save();
                   });
            y += 26 * density;
        }
        addBtn({box.x + pad, y, (mw - pad * 3) * 0.5f, 24 * density},
               "Size: " + std::to_string(prefFontSize) + "sp", Col::btn(), Col::text(), fs, [this, save]() {
                   prefFontSize = (prefFontSize >= 20) ? 11 : prefFontSize + 2;
                   save();
               });
        addBtn({box.x + pad + (mw - pad * 3) * 0.5f + pad, y, (mw - pad * 3) * 0.5f, 24 * density},
               prefTheme == 1 ? "Theme: Light" : "Theme: Dark", Col::btn(), Col::text(), fs, [this, save]() {
                   prefTheme = (prefTheme + 1) % 2;
                   save();
               });
        y += 28 * density;
        addBtn({box.x + pad, y, (mw - pad * 3) * 0.5f, 24 * density},
               prefLineNumbers ? "Line Nums: ON" : "Line Nums: OFF", Col::btn(), Col::text(), fs, [this, save]() {
                   prefLineNumbers = !prefLineNumbers;
                   save();
               });
        addBtn({box.x + pad + (mw - pad * 3) * 0.5f + pad, y, (mw - pad * 3) * 0.5f, 24 * density},
               "Tab: " + std::to_string(prefTabSpaces) + " sp", Col::btn(), Col::text(), fs, [this, save]() {
                   prefTabSpaces = (prefTabSpaces == 2) ? 4 : 2;
                   save();
               });
        y += 28 * density;
        addBtn({box.x + pad, y, mw - pad * 2, 24 * density},
               "2D Circle Polys: " + std::to_string(circleSegments), Col::btn(), Col::text(), fs, [this]() {
                   static const int cOpts[] = {8, 12, 16, 24, 32, 48, 64};
                   int next = 32;
                   for (int i = 0; i < 7; ++i) {
                       if (cOpts[i] == circleSegments) { next = cOpts[(i + 1) % 7]; break; }
                   }
                   circleSegments = next;
               });
        y += 28 * density;
        addBtn({box.x + pad, y, mw - pad * 2, 24 * density},
               "Graphics / Shaders...", Col::btnAct(), Col::text(), fs, [this]() {
                   modal = ModalKind::GRAPHICS;
               });
        y += 30 * density;
        addBtn({box.x + pad, y, mw - pad * 2, 24 * density},
               std::string("Script lang: ") + StudioLang::name(scriptLang), Col::btnAct(), Col::text(), fs,
               [this]() {
                   scriptLang = scriptLang == StudioLang::LUA ? StudioLang::OBSIDRONIUM : StudioLang::LUA;
                   saveProjectSettings();
                   appendOutput(std::string("Script language: ") + StudioLang::name(scriptLang) + " - " +
                                    StudioLang::describe(scriptLang),
                                Col::muted());
               });
        y += 22 * density;
        emitText(std::string(StudioLang::name(scriptLang)) + " - " + StudioLang::describe(scriptLang),
                 box.x + pad, y, 7.2f * density, Col::muted(), mw - pad * 2);
    } else if (modal == ModalKind::GRAPHICS) {
        closeBtn("Graphics / Shaders");
        float half = (mw - pad * 3) * 0.5f;
        auto rowBtn = [&](const std::string &label, const std::string &val, int col,
                          std::function<void()> cb) {
            float x = box.x + pad + (col == 0 ? 0.0f : half + pad);
            addBtn({x, y, half, 24 * density}, label + ": " + val, Col::btn(), Col::text(),
                   7.8f * density, std::move(cb));
        };
        auto touchCustom = [this]() { gfx.preset = 3; };
        static const char *presetNames[] = {"Performance", "Balanced", "Quality", "Custom"};
        addBtn({box.x + pad, y, mw - pad * 2, 24 * density},
               std::string("Preset: ") + presetNames[std::clamp(gfx.preset, 0, 3)],
               Col::btnAct(), Col::text(), 8.4f * density, [this]() {
                   applyGraphicsPreset((gfx.preset + 1) % 3);
               });
        y += 28 * density;

        static const char *shadowNames[] = {"Off", "Fast", "Soft 3x3"};
        rowBtn("Shadows", shadowNames[std::clamp(gfx.shadowMode, 0, 2)], 0, [this, touchCustom]() {
            gfx.shadowMode = (gfx.shadowMode + 1) % 3;
            touchCustom();
            saveGraphics();
        });
        {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%d%%", (int)std::lround(gfx.shadowStrength * 100.0f));
            rowBtn("Shadow", buf, 1, [this, touchCustom, buf]() {
                gfx.shadowStrength = gfx.shadowStrength > 0.95f ? 0.4f
                                   : (gfx.shadowStrength > 0.65f ? 1.0f : 0.7f);
                touchCustom();
                saveGraphics();
            });
        }
        y += 28 * density;

        static const char *detailNames[] = {"Low", "Normal", "High"};
        rowBtn("Mesh", detailNames[std::clamp(gfx.meshDetail, 0, 2)], 0, [this, touchCustom]() {
            gfx.meshDetail = (gfx.meshDetail + 1) % 3;
            touchCustom();
            saveGraphics();
        });
        rowBtn("Sky", detailNames[std::clamp(gfx.skyDetail, 0, 2)], 1, [this, touchCustom]() {
            gfx.skyDetail = (gfx.skyDetail + 1) % 3;
            touchCustom();
            saveGraphics();
        });
        y += 28 * density;

        {
            std::string dist = gfx.cullDistance <= 0.0f ? "Off"
                             : (std::to_string((int)std::lround(gfx.cullDistance)) + " u");
            rowBtn("In-game dist", dist, 0, [this, touchCustom]() {
                static const float opts[] = {0.0f, 30.0f, 45.0f, 60.0f, 90.0f};
                int idx = 1;
                for (int i = 0; i < 5; ++i) {
                    if (std::fabs(opts[i] - gfx.cullDistance) < 0.5f) { idx = (i + 1) % 5; break; }
                }
                gfx.cullDistance = opts[idx];
                touchCustom();
                saveGraphics();
            });
        }
        rowBtn("Grid", showGrid ? "On" : "Off", 1, [this, touchCustom]() {
            showGrid = !showGrid;
            gfx.gridInGame = showGrid;
            touchCustom();
            saveGraphics();
        });
        y += 28 * density;

        y += 28 * density;
        rowBtn("FPS badge", gfx.showFps ? "On" : "Off", 0, [this]() {
            gfx.showFps = !gfx.showFps;
            saveGraphics();
        });
        rowBtn("Console", gfx.showConsole ? "On" : "Off", 1, [this]() {
            gfx.showConsole = !gfx.showConsole;
            saveGraphics();
        });
        y += 28 * density;

        emitText("FPS and console are drawn inside Play mode and in exported games. "
                 "Errors stay on screen, prints fade after 8 s.",
                 box.x + pad, y, 7.2f * density, Col::muted(), mw - pad * 2);
        y += 26 * density;
        addBtn({box.x + pad, y, half, 24 * density}, "Reset", Col::btn(), Col::muted(),
               8.2f * density, [this]() {
                   applyGraphicsPreset(1);
                   appendOutput("Graphics reset to Balanced", Col::muted());
               });
        addBtn({box.x + pad + half + pad, y, half, 24 * density}, "Done", Col::btn(), Col::text(),
               8.4f * density, [this]() { modal = ModalKind::NONE; });
    } else if (modal == ModalKind::SCRIPTS) {
        closeBtn("Open Script");
        auto files = listScriptFiles();
        if (files.empty()) {
            emitText("No script files in this project yet.", box.x + pad, y, 8.0f * density,
                     Col::muted(), mw - pad * 2);
        }
        int perPage = std::max(3, (int)((box.h - 70 * density) / (23 * density)));
        int total = (int)files.size();
        int start = std::clamp((int)scriptPickScroll, 0, std::max(0, total - 1));
        if (start + perPage > total) start = std::max(0, total - perPage);
        float pageW = (mw - pad * 3) * 0.5f;
        addBtn({box.x + pad, y, pageW, 20 * density}, "^ newer", Col::btn(), Col::text(),
               7.6f * density, [this, perPage]() {
                   scriptPickScroll = std::max(0.0f, scriptPickScroll - (float)perPage);
               });
        addBtn({box.x + pad + pageW + pad, y, pageW, 20 * density}, "v older", Col::btn(),
               Col::text(), 7.6f * density, [this, perPage, total]() {
                   scriptPickScroll = std::min((float)std::max(0, total - 1),
                                               scriptPickScroll + (float)perPage);
               });
        y += 24 * density;
        for (int i = start; i < std::min(total, start + perPage); ++i) {
            std::string rel = files[(size_t)i];
            bool act = (rel == activeScript);
            addBtn({box.x + pad, y, mw - pad * 2, 21 * density}, rel,
                   act ? Col::btnAct() : Col::btn(), Col::text(), 7.6f * density,
                   [this, rel]() {
                       openScript(rel);
                       modal = ModalKind::NONE;
                   });
            y += 23 * density;
        }
        addBtn({box.x + pad, box.y + box.h - 28 * density, mw - pad * 2, 22 * density},
               "New script", Col::btn(), Col::accent(), 7.8f * density, [this]() {
                   if (auto *sss = scene.findService("Scripts")) {
                       auto *sn = scene.createNode(sss, "Script",
                                                   "Script" + std::to_string(scene.nextId));
                       if (sn) {
                           sn->scriptPath = "scripts/" + sn->name + ".obs";
                           openScript(sn->scriptPath);
                           scene.saveToFile(currentProjectDir + "/scene.json");
                       }
                   } else {
                       openScript("scripts/script_" + std::to_string(openScripts.size() + 1) + ".obs");
                   }
                   modal = ModalKind::NONE;
               });
    } else if (modal == ModalKind::AI || modal == ModalKind::AI_MODELS) {
        if (modal == ModalKind::AI) {
            closeBtn("AI Chat");
            if (aiChatProject != currentProjectName) aiLoadChat();
            float chipW = std::min(150.0f * density, mw * 0.42f);
            std::string shortModel = aiModel;
            if (shortModel.size() > 24) shortModel = shortModel.substr(0, 23) + "..";
            addBtn({box.x + pad, y, chipW, 20 * density}, shortModel, Col::btn(),
                   Col::accent(), 7.2f * density, [this]() {
                       aiModelsScrollY = 0;
                       modal = ModalKind::AI_MODELS;
                   });
            float restW = mw - pad * 3 - chipW;
            float half = restW * 0.5f;
            addBtn({box.x + pad + chipW + pad, y, half, 20 * density},
                   aiKey.empty() ? "Key: not set" : "Key: set",
                   aiKey.empty() ? Col::red() : Col::btn(),
                   aiKey.empty() ? Col::text() : Col::muted(), 7.2f * density, [this]() {
                       promptTitle = "OpenRouter API Key (sk-or-...)";
                       promptValue = aiKey;
                       promptExtra = "AI";
                       promptTargetKey = "AiKey";
                       modal = ModalKind::TEXT_PROMPT;
                   });
            addBtn({box.x + pad + chipW + pad + half + pad, y, half, 20 * density}, "New chat",
                   Col::btn(), Col::muted(), 7.2f * density, [this]() { aiClearChat(); });
            y += 23 * density;

            Rect rEffort{box.x + pad, y, mw - pad * 2, 66.0f * density};
            drawEffortCard(rEffort, 8.0f * density);
            y += rEffort.h + 6.0f * density;

            float inputH = 30.0f * density;
            float buttonsH = 27.0f * density;
            float chatH = std::max(60.0f * density,
                                   box.y + box.h - y - inputH - buttonsH - 30 * density);
            Rect rChat{box.x + pad, y, mw - pad * 2, chatH};
            emitRect(rChat.x, rChat.y, rChat.w, rChat.h, Col::bg());
            emitRectOutline(rChat.x, rChat.y, rChat.w, rChat.h, 1.0f, Col::border());
            if (aiChatLog.empty()) {
                emitText("Ask for anything: parts, scripts, animations, lighting, fixes.",
                         rChat.x + 4 * density, rChat.y + 4 * density, 7.6f * density,
                         Col::muted(), rChat.w - 8 * density);
            }
            renderAiChat(rChat.x, rChat.y + 3 * density, rChat.w, rChat.h - 6 * density,
                         7.6f * density);
            y += chatH + 4 * density;

            // Input row: tap to type, keyboard is the system one.
            Rect rInput{box.x + pad, y, mw - pad * 2 - 58 * density, inputH};
            emitRect(rInput.x, rInput.y, rInput.w, rInput.h, Col::panel());
            emitRectOutline(rInput.x, rInput.y, rInput.w, rInput.h, 1.0f,
                            aiPromptFocused ? Col::accent() : Col::border());
            {
                float ifs = 7.8f * density;
                std::string body = aiPrompt.empty() && !aiPromptFocused ? "Message..." : aiPrompt;
                std::string cur;
                std::string shown;
                auto visibleLen = [&](const std::string &src) {
                    std::string acc;
                    for (char ch : src) {
                        if (font.measureWidth(acc + ch, ifs) > rInput.w - 10 * density) break;
                        acc.push_back(ch);
                    }
                    return acc;
                };
                (void)cur;
                shown = visibleLen(body);
                // keep the tail visible while typing a long line
                if (shown.size() < body.size()) {
                    std::string tail;
                    for (size_t i = body.size(); i > 0; --i) {
                        std::string cand = body.substr(i - 1);
                        if (font.measureWidth(cand, ifs) > rInput.w - 10 * density) break;
                        tail = cand;
                    }
                    shown = tail;
                }
                emitText(shown, rInput.x + 5 * density, rInput.y + 5 * density, ifs,
                         aiPrompt.empty() ? Col::muted() : Col::text(), rInput.w - 10 * density);
            }
            addHitBox(rInput, [this]() {
                aiPromptFocused = true;
                if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(true);
            });
            addBtn({rInput.x + rInput.w + 6 * density, y, 52 * density, inputH},
                   aiBusy ? "..." : "Send", aiBusy ? Col::btn() : Col::btnAct(), Col::text(),
                   8.6f * density, [this]() { aiSend(); });
            y += inputH + 3 * density;

            float fw = (mw - pad * 3) * 0.5f;
            emitText(aiStatus, box.x + pad, y + 3 * density, 7.2f * density,
                     aiBusy ? Col::accent() : Col::muted(), fw);
            addBtn({box.x + pad + fw + pad, y, fw * 0.55f, 22 * density}, "Undo AI", Col::btn(),
                   Col::accent(), 7.4f * density, [this]() {
                       int n = restoreAiBackups(true);
                       aiStatus = n > 0 ? ("Rolled back " + std::to_string(n) + " file(s)")
                                        : "Nothing to roll back";
                   });
            addBtn({box.x + pad + fw + pad + fw * 0.55f + pad, y,
                    std::max(40.0f, fw * 0.45f - pad), 22 * density}, "Close", Col::btn(),
                   Col::muted(), 7.4f * density, [this]() {
                       aiPromptFocused = false;
                       if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
                       modal = ModalKind::NONE;
                   });
        } else {
            closeBtn("Model");
            // Verified against openrouter.ai/api/v1/models on 2026-12-24. Only ids that are
            // listed right now: an id that disappeared from the catalogue answers 404, which is
            // what made "half of the models are missing". Order = fast first, heavy last.
            static const char *kCurated[] = {
                "recursive/flint-v1.1:free",
                "nvidia/nemotron-3.5-lightning:free",
                "particle-ai/particle-1:free",
                "google/gemma-4-31b-it:free",
                "google/gemma-4-26b-a4b-it:free",
                "liquid/lfm-3-1.7b:free",
                "z-ai/glm-5.3:free",
                "prime-intellect/intellect-4:free",
                "nvidia/nemotron-3-ultra-550b-a55b:free",
                "nvidia/nemotron-3.5-super-vl:free",
            };
            std::vector<std::string> shown;
            for (const char *m : kCurated) shown.push_back(m);
            for (const auto &m : aiModels) {
                if (std::find(shown.begin(), shown.end(), m) == shown.end()) shown.push_back(m);
            }
            int perPage = std::max(3, (int)((box.h - 96 * density) / (23 * density)));
            int total = (int)shown.size();
            int start = std::clamp((int)aiModelsScrollY, 0, std::max(0, total - 1));
            if (start + perPage > total) start = std::max(0, total - perPage);
            addBtn({box.x + pad, y, 30 * density, 20 * density}, "^", Col::btn(), Col::text(),
                   8.5f * density, [this, perPage]() {
                       aiModelsScrollY = std::max(0.0f, aiModelsScrollY - (float)perPage);
                   });
            addBtn({box.x + pad + 34 * density, y, 30 * density, 20 * density}, "v", Col::btn(),
                   Col::text(), 8.5f * density, [this, perPage, total]() {
                       aiModelsScrollY = std::min((float)std::max(0, total - 1),
                                                  aiModelsScrollY + (float)perPage);
                   });
            emitText(std::to_string(start + 1) + "-" +
                         std::to_string(std::min(total, start + perPage)) + " of " +
                         std::to_string(total) + "  (free only; 404? pick another)",
                     box.x + pad + 72 * density, y + 5 * density, 7.2f * density, Col::muted(),
                     mw - pad * 2 - 76 * density);
            y += 24 * density;
            for (int i = start; i < std::min(total, start + perPage); ++i) {
                std::string mid = shown[(size_t)i];
                bool cur = (mid == aiModel);
                addBtn({box.x + pad, y, mw - pad * 2, 21 * density}, mid,
                       cur ? Col::btnAct() : Col::btn(), Col::text(), 7.2f * density,
                       [this, mid]() {
                           aiModel = mid;
                           modal = ModalKind::AI;
                       });
                y += 23 * density;
            }
            float bw = (mw - pad * 3) * 0.5f;
            float by = box.y + box.h - 28 * density;
            addBtn({box.x + pad, by, bw, 22 * density}, "Other id...", Col::btn(), Col::accent(),
                   7.8f * density, [this]() {
                       promptTitle = "OpenRouter model id";
                       promptValue = aiModel;
                       promptExtra = "AI";
                       promptTargetKey = "AiModelCustom";
                       modal = ModalKind::TEXT_PROMPT;
                   });
            addBtn({box.x + pad + bw + pad, by, bw, 22 * density}, "Fetch free", Col::btn(),
                   Col::muted(), 7.8f * density, [this]() {
                       if (callbacks.aiListModels && !aiKey.empty()) {
                           aiStatus = "Loading catalogue...";
                           callbacks.aiListModels(aiKey);
                       } else {
                           aiStatus = "Set the API key first";
                       }
                   });
        }
    } else if (modal == ModalKind::EXPORT) {
        closeBtn("Export APK - Player Build");
        auto slugify = [](const std::string &in) {
            std::string out;
            for (char ch : in) {
                char c = (char)std::tolower((unsigned char)ch);
                if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out.push_back(c);
                else if (!out.empty() && out.back() != '_') out.push_back('_');
            }
            while (!out.empty() && out.back() == '_') out.pop_back();
            if (out.empty()) out = "game";
            if (out[0] >= '0' && out[0] <= '9') out = "g_" + out;
            return out;
        };
        if (exportSettings.appName.empty()) {
            exportSettings.appName = currentProjectName.empty() ? "MyGame" : currentProjectName;
        }
        if (exportSettings.pkgId.empty()) {
            exportSettings.pkgId = "com.obsidiancore.game." + slugify(exportSettings.appName);
        }
        exportSettingsInit = true;

        auto row = [&](const std::string &label, const std::string &value,
                       const std::string &hint, std::function<void()> cb) {
            float lw = std::min(104.0f * density, mw * 0.30f);
            emitText(label, box.x + pad, y + 6 * density, 8.2f * density, Col::muted(), lw);
            Rect rv{box.x + pad + lw, y, mw - pad * 2 - lw, 24 * density};
            addBtn(rv, value, Col::btnAct(), Col::text(), 8.2f * density, std::move(cb));
            if (!hint.empty()) {
                emitText(hint, box.x + pad + lw + 4 * density, y + 25 * density, 6.9f * density,
                         Col::muted(), mw - pad * 2 - lw);
                y += 11 * density;
            }
            y += 27 * density;
        };

        row("Application", exportSettings.appName, "", [this]() {
            promptTitle = "Application Name";
            promptValue = exportSettings.appName;
            promptExtra = "EXPORT";
            promptTargetKey = "ExpAppName";
            modal = ModalKind::TEXT_PROMPT;
        });
        row("Package id", exportSettings.pkgId, "com.yourstudio.yourgame", [this]() {
            promptTitle = "Package Id";
            promptValue = exportSettings.pkgId;
            promptExtra = "EXPORT";
            promptTargetKey = "ExpPkgId";
            modal = ModalKind::TEXT_PROMPT;
        });
        row("Version name", exportSettings.versionName, "", [this]() {
            promptTitle = "Version Name (e.g. 1.0.0)";
            promptValue = exportSettings.versionName;
            promptExtra = "EXPORT";
            promptTargetKey = "ExpVerName";
            modal = ModalKind::TEXT_PROMPT;
        });
        row("Version code", std::to_string(exportSettings.versionCode), "", [this]() {
            promptTitle = "Version Code (integer)";
            promptValue = std::to_string(exportSettings.versionCode);
            promptExtra = "EXPORT";
            promptTargetKey = "ExpVerCode";
            modal = ModalKind::TEXT_PROMPT;
        });

        std::string iconLbl = "Default studio icon";
        if (!exportSettings.iconPath.empty()) {
            iconLbl = exportSettings.iconPath;
            auto sl = iconLbl.find_last_of('/');
            if (sl != std::string::npos) iconLbl = iconLbl.substr(sl + 1);
        }
        row("App icon", iconLbl, "PNG/JPG, square is best", [this]() {
            if (callbacks.pickAppIcon) callbacks.pickAppIcon();
        });
        if (!exportSettings.iconPath.empty()) {
            addBtn({box.x + box.w - pad - 54 * density, y - 38 * density, 50 * density, 24 * density},
                   "Reset", Col::btn(), Col::muted(), 7.6f * density, [this]() {
                       exportSettings.iconPath.clear();
                   });
        }

        row("Signing key", exportSettings.keyAlias.empty() ? "Studio release key" : exportSettings.keyAlias,
            "empty alias = studio key, type a name to create a new one", [this]() {
                promptTitle = "Signing Key Alias (empty = studio key)";
                promptValue = exportSettings.keyAlias;
                promptExtra = "EXPORT";
                promptTargetKey = "ExpKeyAlias";
                modal = ModalKind::TEXT_PROMPT;
            });
        if (!exportSettings.keyAlias.empty()) {
            row("Key password", std::string(std::max<size_t>(8, exportSettings.keyPassword.size()), '*'), "",
                [this]() {
                    promptTitle = "Key Password";
                    promptValue = exportSettings.keyPassword;
                    promptExtra = "EXPORT";
                    promptTargetKey = "ExpKeyPass";
                    modal = ModalKind::TEXT_PROMPT;
                });
        }

        float btnY = box.y + box.h - 32 * density;
        // The exported APK embeds the Obsidronium runtime, so the MIT licence asks for this notice
        // to travel with the game. It is printed here instead of hidden in the docs.
        emitText("Uses Obsidronium (Obsidian Core) - MIT License", box.x + pad,
                 btnY - 12 * density, 6.8f * density, Col::muted(), mw - pad * 2);
        float bw2 = (mw - pad * 3) * 0.62f;
        addBtn({box.x + pad, btnY, bw2, 26 * density}, "Build APK", Col::btnAct(), Col::text(), 9.0f * density,
               [this]() {
                   std::string appName = exportSettings.appName.empty() ? currentProjectName : exportSettings.appName;
                   std::string pkg = exportSettings.pkgId;
                   if (pkg.empty()) pkg = "com.obsidiancore.game.game";
                   modal = ModalKind::NONE;
                   appendOutput("Building " + appName + " (" + pkg + " " + exportSettings.versionName + " +" +
                                    std::to_string(exportSettings.versionCode) + ")...", Col::muted());
                   if (callbacks.buildApk) {
                       callbacks.buildApk(currentProjectName, appName, currentIs3D, pkg,
                                          exportSettings.versionName, exportSettings.versionCode,
                                          exportSettings.iconPath, exportSettings.keyAlias,
                                          exportSettings.keyPassword);
                   }
               });
        addBtn({box.x + pad + bw2 + pad, btnY, mw - pad * 2 - bw2 - pad, 26 * density}, "Cancel",
               Col::btn(), Col::muted(), 8.6f * density, [this]() { modal = ModalKind::NONE; });
    } else if (modal == ModalKind::TEXT_PROMPT) {
        closeBtn(promptTitle);
        Rect rIn{box.x + pad, y, mw - pad * 2, 25 * density};
        emitRect(rIn.x, rIn.y, rIn.w, rIn.h, Col::bg());
        emitRectOutline(rIn.x, rIn.y, rIn.w, rIn.h, 1.0f, Col::accent());
        emitText(promptValue + "_", rIn.x + 6 * density, rIn.y + 5 * density, fs, Col::text(), rIn.w - 12 * density);
        addHitBox(rIn, [this]() {
            if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(true);
        });
        y += 32 * density;
        Rect rOk{box.x + pad, y, mw - pad * 2, 25 * density};
        addBtn(rOk, "Apply", Col::btnAct(), Col::text(), fs, [this]() {
            if ((promptTargetKey == "New3DExample" || promptTargetKey == "New3D") && callbacks.createProject && !promptValue.empty()) {
                callbacks.createProject("3d_example", promptValue);
                modal = ModalKind::NONE;
                openProject(promptValue, true);
            } else if (promptTargetKey == "New3DScratch" && callbacks.createProject && !promptValue.empty()) {
                callbacks.createProject("3d_scratch", promptValue);
                modal = ModalKind::NONE;
                openProject(promptValue, true);
            } else if (promptTargetKey == "New2D" && callbacks.createProject && !promptValue.empty()) {
                callbacks.createProject("2d", promptValue);
                modal = ModalKind::NONE;
                openProject(promptValue, false);
            } else if (promptTargetKey == "RenameProj" && callbacks.renameProject && !promptValue.empty()) {
                callbacks.renameProject(promptExtra, promptValue);
                if (currentProjectName == promptExtra) {
                    currentProjectName = promptValue;
                    currentProjectDir = projectsRoot + "/" + promptValue;
                    loadProjectSettings();
                }
                modal = ModalKind::NONE;
            } else if (promptTargetKey == "ClockTime") {
                if (auto *env = scene.findEnvironment()) {
                    env->clockTime = std::clamp((float)std::atof(promptValue.c_str()), 0.0f, 24.0f);
                    applyClockTimeToEnv(env, true);
                    syncWheelFromArgb(skyEditBot ? env->skyBotColor : env->skyTopColor);
                    scene.saveToFile(currentProjectDir + "/scene.json");
                }
                modal = (promptExtra == "SKY") ? ModalKind::SKY : ModalKind::NONE;
                promptExtra.clear();
            } else if (promptTargetKey == "NewAnim") {
                std::string clean;
                for (char ch : promptValue) {
                    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-') clean.push_back(ch);
                }
                if (clean.empty()) clean = "anim";
                std::string dirPath = currentProjectDir + "/animations";
                mkdir(dirPath.c_str(), 0755);
                activeAnimFile = "animations/" + clean + ".anim.json";
                activeAnim = AnimDoc{};
                activeAnim.name = clean;
                activeAnim.loop = true;
                activeAnim.length = 2.0f;
                animTrackIdx = 0;
                SceneNode *owner = animOwner();
                // A new clip starts with a track for whichever part is selected; containers
                // (folders / models) may own the clip but never become tracks themselves.
                if (SceneNode *sel = selectedNode(); sel && sel->canAnimate()) {
                    AnimTrack &tr = activeAnim.ensureTrack(*sel);
                    tr.upsert(AnimTrack::capture(*sel, 0.0f));
                    activeAnim.sortTracksByName();
                    animTrackIdx = std::max(0, activeAnim.trackIndex(sel->id));
                } else if (owner && owner->canAnimate()) {
                    AnimTrack &tr = activeAnim.ensureTrack(*owner);
                    tr.upsert(AnimTrack::capture(*owner, 0.0f));
                    animTrackIdx = 0;
                } else {
                    appendOutput("Folders and models cannot be animated - pick a part inside.", Col::muted());
                }
                animSaveActive();
                animApplyActive(0.0f);
                animTime = 0.0f;
                animPlaying = false;
                showAnimator = true;
                modal = ModalKind::NONE;
            } else if (promptTargetKey == "NewGltfClip") {
                SceneNode *tn = animTargetNodeId.empty() ? selectedNode() : scene.findById(animTargetNodeId);
                if (tn && tn->className == "GltfModel") {
                    if (GltfModelAsset *gm = getOrLoadGltf(tn->modelPath)) {
                        int idx = gm->addAnimationClip(promptValue);
                        tn->modelAnimIndex = idx;
                        tn->animAutoPlay = true;
                        gm->saveAnimationsToFile();
                        scene.saveToFile(currentProjectDir + "/scene.json");
                        animTime = 0.0f;
                    }
                }
                showAnimator = true;
                modal = ModalKind::NONE;
            } else if (promptTargetKey == "HexColor") {
                uint32_t parsed = 0;
                if (parseHexColor(promptValue, parsed)) {
                    syncWheelFromArgb(parsed);
                    if (promptExtra == "SKY") {
                        modal = ModalKind::SKY;
                        applyWheelColor(true);
                    } else {
                        modal = ModalKind::COLOR;
                        applyWheelColor(true);
                    }
                } else {
                    modal = (promptExtra == "SKY") ? ModalKind::SKY : ModalKind::COLOR;
                }
            } else if (promptTargetKey == "AnimFps") {
                activeAnim.fps = std::clamp(std::atoi(promptValue.c_str()), 1, 240);
                animTime = activeAnim.snap(animTime);
                animSaveActive();
                modal = ModalKind::NONE;
            } else if (promptTargetKey == "AnimLen") {
                activeAnim.length = std::clamp((float)std::atof(promptValue.c_str()), 0.1f, 600.0f);
                animSaveActive();
                modal = ModalKind::NONE;
            } else if (promptTargetKey == "AiKey") {
                aiKey = promptValue;
                aiKeyLoaded = true;
                if (callbacks.saveAiKey) callbacks.saveAiKey(aiKey);
                if (aiKey.empty()) {
                    aiStatus = "Key cleared";
                } else {
                    aiStatus = "Key saved on device";
                    if (callbacks.aiListModels) callbacks.aiListModels(aiKey);
                }
                modal = ModalKind::AI;
            } else if (promptTargetKey == "AiModelCustom") {
                if (!promptValue.empty()) {
                    std::string id = promptValue;
                    while (!id.empty() && (id.back() == ' ' || id.back() == '\n')) id.pop_back();
                    aiModel = id;
                    if (std::find(aiModels.begin(), aiModels.end(), id) == aiModels.end())
                        aiModels.insert(aiModels.begin(), id);
                }
                modal = ModalKind::AI_MODELS;
            } else if (promptTargetKey == "ExpAppName") {
                if (!promptValue.empty()) {
                    exportSettings.appName = promptValue;
                    if (exportSettings.pkgId.empty() || exportSettings.pkgId.rfind("com.obsidiancore.game.", 0) == 0) {
                        std::string out;
                        for (char ch : promptValue) {
                            char c = (char)std::tolower((unsigned char)ch);
                            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out.push_back(c);
                            else if (!out.empty() && out.back() != '_') out.push_back('_');
                        }
                        while (!out.empty() && out.back() == '_') out.pop_back();
                        if (out.empty()) out = "game";
                        if (out[0] >= '0' && out[0] <= '9') out = "g_" + out;
                        exportSettings.pkgId = "com.obsidiancore.game." + out;
                    }
                }
                modal = ModalKind::EXPORT;
            } else if (promptTargetKey == "ExpPkgId") {
                std::string clean;
                for (char ch : promptValue) {
                    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '.' || ch == '_') {
                        clean.push_back(ch);
                    }
                }
                if (clean.size() > 4 && clean.find('.') != std::string::npos) exportSettings.pkgId = clean;
                modal = ModalKind::EXPORT;
            } else if (promptTargetKey == "ExpVerName") {
                if (!promptValue.empty()) exportSettings.versionName = promptValue;
                modal = ModalKind::EXPORT;
            } else if (promptTargetKey == "ExpVerCode") {
                int code = std::atoi(promptValue.c_str());
                exportSettings.versionCode = std::clamp(code, 1, 2000000000);
                modal = ModalKind::EXPORT;
            } else if (promptTargetKey == "ExpKeyAlias") {
                std::string clean;
                for (char ch : promptValue) {
                    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-') {
                        clean.push_back(ch);
                    }
                }
                if (clean != exportSettings.keyAlias) exportSettings.keyPassword.clear();
                exportSettings.keyAlias = clean;
                modal = ModalKind::EXPORT;
            } else if (promptTargetKey == "ExpKeyPass") {
                exportSettings.keyPassword = promptValue;
                modal = ModalKind::EXPORT;
            } else if (auto *n = selectedNode()) {
                bool keysPose = (promptTargetKey == "Position" || promptTargetKey == "Size" || promptTargetKey == "Rotation");
                if (keysPose) animPrimeTrack(*n);
                float a, b, c;
                if (promptTargetKey == "Rename" && !promptValue.empty()) n->name = promptValue;
                else if (promptTargetKey == "Position" && parseVec3(promptValue, a, b, c)) { n->posX = a; n->posY = b; n->posZ = c; }
                else if (promptTargetKey == "Size" && parseVec3(promptValue, a, b, c)) {
                    n->sizeX = std::max(0.2f, a); n->sizeY = std::max(0.2f, b); n->sizeZ = std::max(0.2f, c);
                } else if (promptTargetKey == "Rotation" && parseVec3(promptValue, a, b, c)) { n->rotX = a; n->rotY = b; n->rotZ = c; }
                else if (promptTargetKey == "Segments") n->segments = std::clamp(std::atoi(promptValue.c_str()), 6, 64);
                else if (promptTargetKey == "CornerRadius") n->cornerRadius = std::clamp((float)std::atof(promptValue.c_str()), 0.0f, 0.48f);
                else if (promptTargetKey == "Transparency") n->transparency = std::clamp((float)std::atof(promptValue.c_str()), 0.0f, 0.95f);
                else if (promptTargetKey == "Mass") n->mass = std::max(0.01f, (float)std::atof(promptValue.c_str()));
                else if (promptTargetKey == "Gravity") n->gravityScale = (float)std::atof(promptValue.c_str());
                else if (promptTargetKey == "FOV") n->fov = std::clamp((float)std::atof(promptValue.c_str()), 20.0f, 120.0f);
                else if (promptTargetKey == "Energy") n->energy = std::max(0.0f, (float)std::atof(promptValue.c_str()));
                else if (promptTargetKey == "ClockTime") n->clockTime = std::clamp((float)std::atof(promptValue.c_str()), 0.0f, 24.0f);
                else if (promptTargetKey == "Text") n->text = promptValue;
                if (keysPose) animAutoKeyFor(*n);
                scene.saveToFile(currentProjectDir + "/scene.json");
                modal = ModalKind::NONE;
            } else {
                modal = ModalKind::NONE;
            }
            if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
        });
    }
}

// =========================================================================
// Projection, Raycast, Touch & Keyboard Input
// =========================================================================
bool StudioApp::projectPoint(Vec3f w, float &sx, float &sy) const {
    float cx = viewProj[0] * w.x + viewProj[4] * w.y + viewProj[8]  * w.z + viewProj[12];
    float cy = viewProj[1] * w.x + viewProj[5] * w.y + viewProj[9]  * w.z + viewProj[13];
    float cw = viewProj[3] * w.x + viewProj[7] * w.y + viewProj[11] * w.z + viewProj[15];
    if (cw <= 0.1f) return false;
    float nx = cx / cw, ny = cy / cw;
    sx = rViewport.x + (nx * 0.5f + 0.5f) * rViewport.w;
    sy = rViewport.y + (ny * 0.5f + 0.5f) * rViewport.h;
    return true;
}

std::string StudioApp::raycastPart(float sx, float sy) {
    float nx = (sx - (rViewport.x + rViewport.w * 0.5f)) / focalLen;
    float ny = ((rViewport.y + rViewport.h * 0.5f) - sy) / focalLen;
    Vec3f dir = norm3(fwd + right * nx + up * ny);
    std::vector<const SceneNode *> nodes;
    scene.collect3DNodes(nodes);
    float bestT = 1e9f;
    std::string bestId;
    for (const auto *p : nodes) {
        if (p->locked || !p->visible || p->transparency >= 0.99f) continue;
        float hx = p->sizeX * 0.5f, hy = p->sizeY * 0.5f, hz = p->sizeZ * 0.5f;
        float tmin = -1e9f, tmax = 1e9f;
        float ro[3] = {eye.x - p->posX, eye.y - p->posY, eye.z - p->posZ};
        float rd[3] = {dir.x, dir.y, dir.z};
        float he[3] = {hx, hy, hz};
        bool hit = true;
        for (int a = 0; a < 3; ++a) {
            if (std::fabs(rd[a]) < 1e-6f) {
                if (ro[a] < -he[a] || ro[a] > he[a]) { hit = false; break; }
            } else {
                float t1 = (-he[a] - ro[a]) / rd[a];
                float t2 = ( he[a] - ro[a]) / rd[a];
                if (t1 > t2) std::swap(t1, t2);
                tmin = std::max(tmin, t1);
                tmax = std::min(tmax, t2);
                if (tmin > tmax) { hit = false; break; }
            }
        }
        if (hit && tmax > 0.2f && tmin < bestT) {
            bestT = std::max(0.2f, tmin);
            bestId = p->id;
        }
    }
    return bestId;
}

void StudioApp::applyGizmoDrag(float dx, float dy) {
    auto *n = selectedNode();
    if (!n || (!n->is3DNode() && !n->isGroup()) || dragAxis < 0) return;
    animPrimeTrack(*n);
    float tipX = 0, tipY = 0, baseX = 0, baseY = 0;
    for (const auto &gt : gizmoTips) {
        if (gt.axis == dragAxis) { tipX = gt.sx; tipY = gt.sy; baseX = gt.bx; baseY = gt.by; break; }
    }
    float vx = tipX - baseX, vy = tipY - baseY;
    float vlen = std::hypot(vx, vy);
    float delta = (vlen > 4.0f) ? ((dx * vx + dy * vy) / vlen) * 0.05f : (dx - dy) * 0.04f;
    if (toolMode == ToolMode::MOVE) {
        float mx = (dragAxis == 0) ? delta : 0.0f;
        float my = (dragAxis == 1) ? delta : 0.0f;
        float mz = (dragAxis == 2) ? delta : 0.0f;
        if (n->isGroup()) StudioScene::moveNodeDelta(*n, mx, my, mz);
        else { n->posX += mx; n->posY += my; n->posZ += mz; }
    } else if (toolMode == ToolMode::SCALE && n->is3DNode()) {
        if (dragAxis == 0) n->sizeX = std::max(0.4f, n->sizeX + delta);
        else if (dragAxis == 1) n->sizeY = std::max(0.4f, n->sizeY + delta);
        else n->sizeZ = std::max(0.4f, n->sizeZ + delta);
    } else if (toolMode == ToolMode::ROTATE && n->is3DNode()) {
        float deg = delta * 18.0f;
        if (dragAxis == 0) n->rotX += deg;
        else if (dragAxis == 1) n->rotY += deg;
        else n->rotZ += deg;
    }
    // Scrub the playhead, drag the part, and the move becomes a keyframe right there.
    animAutoKeyFor(*n);
}

void StudioApp::onTouch(int action, int pointerIndex, int pointerCount, const int *ids, const float *xs, const float *ys) {
    if (pointerCount <= 0) return;
    float x0 = xs[0], y0 = ys[0];
    int baseAct = action & 0xFF;

    // Animation timeline scrubbing: press anywhere on the bar, drag to 1.14s, drag the
    // part, and the key lands on that frame.
    if (showAnimator && !showProjectsTab && modal == ModalKind::NONE && activeScript.empty() &&
        rAnimTrack.w > 4.0f) {
        int spi = (baseAct == 5 || baseAct == 6) ? std::max(0, std::min(pointerIndex, pointerCount - 1)) : 0;
        auto scrubTo = [this](float px) {
            float u = std::clamp((px - rAnimTrack.x) / std::max(1.0f, rAnimTrack.w), 0.0f, 1.0f);
            animSetTime(u * animScrubMaxT);
        };
        if ((baseAct == 0 || baseAct == 5) && rAnimTrack.contains(xs[spi], ys[spi])) {
            touchMode = 14;
            scrubTo(xs[spi]);
            return;
        }
        if (baseAct == 2 && touchMode == 14) { scrubTo(x0); return; }
        if (baseAct == 1 && touchMode == 14) { scrubTo(xs[spi]); touchMode = 0; return; }
        if (baseAct == 6 && touchMode == 14) { scrubTo(xs[spi]); return; }
        if (baseAct == 3 && touchMode == 21) { aiEffortActive = false; touchMode = 0; return; }
        if (baseAct == 3 && touchMode == 14) { touchMode = 0; return; }
    }

    // Intercept top-right Close ('X') button (single-touch or multi-touch) before forwarding to game
    if (runningLua && !showProjectsTab && modal == ModalKind::NONE && activeScript.empty()) {
        int pi = (baseAct == 5 || baseAct == 6) ? std::max(0, std::min(pointerIndex, pointerCount - 1)) : 0;
        if (!playerOnly) {
            Rect rcHit = closePlayBtnRect();
            float pad = 10.0f * density;
            rcHit.x -= pad; rcHit.y -= pad; rcHit.w += pad * 2.0f; rcHit.h += pad * 2.0f;

            if ((baseAct == 0 || baseAct == 5) && rcHit.contains(xs[pi], ys[pi])) {
                closePointerId = ids[pi];
                if (baseAct == 0) {
                    downX = lastX = x0; downY = lastY = y0;
                    moved = false;
                    touchMode = 11;
                    dragAxis = -1;
                    lastPinch = -1;
                }
                return;
            }
            if ((baseAct == 1 || baseAct == 6) && closePointerId != -1 && ids[pi] == closePointerId) {
                bool inside = rcHit.contains(xs[pi], ys[pi]);
                closePointerId = -1;
                if (baseAct == 1) touchMode = 0;
                if (inside) { stopSim(); return; }
            }
            if (baseAct == 3) closePointerId = -1;
        } else {
            closePointerId = -1;
        }

        if (g_obsidianProj) {
            auto sentDown = [this](int id) {
                return std::find(gamePointers.begin(), gamePointers.end(), id) != gamePointers.end();
            };
            auto mark = [this, &sentDown](int id) { if (!sentDown(id)) gamePointers.push_back(id); };
            auto unmark = [this](int id) {
                gamePointers.erase(std::remove(gamePointers.begin(), gamePointers.end(), id), gamePointers.end());
            };
            if (baseAct == 2) {
                for (int i = 0; i < pointerCount; ++i) {
                    if (ids[i] == closePointerId) continue;
                    if (rViewport.contains(xs[i], ys[i])) {
                        obsidian_project_touch(g_obsidianProj, ids[i], xs[i] - rViewport.x, ys[i] - rViewport.y, 1);
                        mark(ids[i]);
                    }
                }
            } else if (baseAct == 3) {
                // Cancel: release everything the game still believes is held down.
                for (int id : gamePointers) {
                    obsidian_project_touch(g_obsidianProj, id, -1.0f, -1.0f, 0);
                }
                gamePointers.clear();
            } else if (ids[pi] != closePointerId) {
                bool isDown = (baseAct == 0 || baseAct == 5);
                bool inside = rViewport.contains(xs[pi], ys[pi]);
                // A finger that started inside the viewport and slides over the ribbon or
                // the dock must still deliver its "up" - otherwise the Lua joystick keeps
                // the stale touch and the player stops responding.
                if (inside || sentDown(ids[pi])) {
                    float gx = std::clamp(xs[pi] - rViewport.x, 0.0f, std::max(1.0f, rViewport.w));
                    float gy = std::clamp(ys[pi] - rViewport.y, 0.0f, std::max(1.0f, rViewport.h));
                    if (isDown) mark(ids[pi]); else unmark(ids[pi]);
                    obsidian_project_touch(g_obsidianProj, ids[pi], gx, gy, isDown ? 1 : 0);
                }
            }
        }
        if (playerOnly) return;
    } else {
        closePointerId = -1;
    }

    auto updateWheelHS = [&](float px, float py, bool saveScene) {
        float wcx = rWheel.x + rWheel.w * 0.5f;
        float wcy = rWheel.y + rWheel.h * 0.5f;
        float wr = std::max(1.0f, rWheel.w * 0.5f);
        float dx = px - wcx, dy = py - wcy;
        float dist = std::hypot(dx, dy);
        float ang = std::atan2(dy, dx);
        if (ang < 0.0f) ang += 6.2831853f;
        wheelH = ang / 6.2831853f;
        wheelS = std::clamp(dist / wr, 0.0f, 1.0f);
        applyWheelColor(saveScene);
    };
    auto updateWheelVal = [&](float py, bool saveScene) {
        wheelV = std::clamp(1.0f - (py - rValBar.y) / std::max(1.0f, rValBar.h), 0.0f, 1.0f);
        applyWheelColor(saveScene);
    };

    if (baseAct == 0) {
        downX = lastX = x0; downY = lastY = y0;
        moved = false;
        touchMode = 0;
        dragAxis = -1;
        lastPinch = -1;

        if (modal == ModalKind::AI && rEffortTrack.w > 1.0f) {
            Rect hit{rEffortTrack.x - 8.0f * density, rEffortTrack.y - 12.0f * density,
                     rEffortTrack.w + 16.0f * density, rEffortTrack.h + 24.0f * density};
            if (hit.contains(x0, y0)) {
                touchMode = 21;
                aiEffortActive = true;
                setAiEffortFromX(x0);
                return;
            }
        }

        if (modal == ModalKind::SKY || modal == ModalKind::COLOR) {
            float wcx = rWheel.x + rWheel.w * 0.5f;
            float wcy = rWheel.y + rWheel.h * 0.5f;
            float wr = rWheel.w * 0.5f;
            if (wr > 1.0f && std::hypot(x0 - wcx, y0 - wcy) <= wr + 8.0f * density) {
                touchMode = 12;
                updateWheelHS(x0, y0, false);
                return;
            }
            Rect vbHit{rValBar.x - 10.0f * density, rValBar.y - 8.0f * density,
                       rValBar.w + 20.0f * density, rValBar.h + 16.0f * density};
            if (rValBar.w > 1.0f && vbHit.contains(x0, y0)) {
                touchMode = 13;
                updateWheelVal(y0, false);
                return;
            }
        }

        if (modal == ModalKind::NONE) {
            if (rRibbon.contains(x0, y0)) touchMode = 5;
            else if (showProjectsTab && rViewport.contains(x0, y0)) touchMode = 10;
            else if (showExplorer && rExplorer.contains(x0, y0)) touchMode = 6;
            else if (showProperties && rProperties.contains(x0, y0)) touchMode = 7;
            else if (showOutput && rOutLog.contains(x0, y0)) touchMode = 9;
            else if (!activeScript.empty() && rViewport.contains(x0, y0)) touchMode = 8;
            else if (currentIs3D && activeScript.empty() && rViewport.contains(x0, y0) && !(runningLua && useCamera3DInPlay)) {
                for (const auto &gt : gizmoTips) {
                    if (std::hypot(x0 - gt.sx, y0 - gt.sy) <= 22.0f * density) {
                        touchMode = 3; dragAxis = gt.axis; break;
                    }
                }
                if (touchMode == 0) touchMode = 1;
            }
        }
        return;
    }

    if (baseAct == 5 && pointerCount >= 2 && rViewport.contains(x0, y0) && currentIs3D && activeScript.empty() && !showProjectsTab && !(runningLua && useCamera3DInPlay)) {
        touchMode = 2;
        lastPinch = std::hypot(xs[1] - xs[0], ys[1] - ys[0]);
        lastX = (xs[0] + xs[1]) * 0.5f;
        lastY = (ys[0] + ys[1]) * 0.5f;
        moved = true;
        return;
    }

    if (baseAct == 2) {
        if (touchMode == 21) { setAiEffortFromX(x0); lastX = x0; lastY = y0; return; }
        if (touchMode == 12) { updateWheelHS(x0, y0, false); lastX = x0; lastY = y0; return; }
        if (touchMode == 13) { updateWheelVal(y0, false); lastX = x0; lastY = y0; return; }
        if (std::hypot(x0 - downX, y0 - downY) > 6.0f * density) moved = true;
        float dx = x0 - lastX, dy = y0 - lastY;
        if (touchMode == 5) {
            float ribbonMaxScroll = std::max(0.0f, ribbonContentW - rRibbon.w + 8.0f * density);
            ribbonScrollX = std::clamp(ribbonScrollX - dx, 0.0f, ribbonMaxScroll);
        }
        else if (touchMode == 10) projectsScrollY = std::max(0.0f, projectsScrollY - dy);
        else if (touchMode == 6) explorerScrollY = std::max(0.0f, explorerScrollY - dy);
        else if (touchMode == 7) propsScrollY = std::max(0.0f, propsScrollY - dy);
        else if (touchMode == 8) editorScrollY = std::max(0.0f, editorScrollY - dy);
        else if (touchMode == 9) outputScrollY = std::max(0.0f, outputScrollY - dy);
        else if (touchMode == 3) applyGizmoDrag(dx, dy);
        else if (touchMode == 2 && pointerCount >= 2) {
            float pinch = std::hypot(xs[1] - xs[0], ys[1] - ys[0]);
            if (lastPinch > 0) {
                float scale = lastPinch / std::max(20.0f, pinch);
                float nextDist = camDist * scale;
                if (nextDist < 1.5f) {
                    float push = 1.5f - nextDist;
                    camTargetX += fwd.x * push;
                    camTargetY += fwd.y * push;
                    camTargetZ += fwd.z * push;
                    camDist = 1.5f;
                } else {
                    camDist = std::min(nextDist, 800.0f);
                }
            }
            lastPinch = pinch;
            float cx = (xs[0] + xs[1]) * 0.5f, cy = (ys[0] + ys[1]) * 0.5f;
            float pdx = cx - lastX, pdy = cy - lastY;
            camTargetX -= (right.x * pdx - up.x * pdy) * 0.04f;
            camTargetY -= (right.y * pdx - up.y * pdy) * 0.04f;
            camTargetZ -= (right.z * pdx - up.z * pdy) * 0.04f;
            lastX = cx; lastY = cy;
            return;
        } else if (touchMode == 1) {
            camYaw -= dx * 0.0075f;
            camPitch = std::clamp(camPitch + dy * 0.0075f, -1.2f, 1.35f);
        }
        lastX = x0; lastY = y0;
        return;
    }

    if (baseAct == 1 || baseAct == 3) {
        if (touchMode == 21) { setAiEffortFromX(x0); snapAiEffort(); aiEffortActive = false; touchMode = 0; return; }
        if (touchMode == 12) { updateWheelHS(x0, y0, true); touchMode = 0; return; }
        if (touchMode == 13) { updateWheelVal(y0, true); touchMode = 0; return; }
        if (touchMode == 3 && moved) scene.saveToFile(currentProjectDir + "/scene.json");
        if (!moved) {
            bool hit = false;
            for (int i = (int)hitBoxes.size() - 1; i >= 0; --i) {
                if (hitBoxes[(size_t)i].r.contains(x0, y0)) {
                    hitBoxes[(size_t)i].onTap();
                    hit = true;
                    break;
                }
            }
            if (!hit && modal == ModalKind::NONE) {
                if (!rCmdBar.contains(x0, y0)) commandFocused = false;
                if (!showProjectsTab && !activeScript.empty() && rViewport.contains(x0, y0)) {
                    editorFocused = true;
                    float fs = std::max(9.0f, (float)prefFontSize * 0.72f) * density;
                    float lh = fs * 1.28f;
                    float gutterW = prefLineNumbers ? 26.0f * density : 4.0f * density;
                    float codeTop = rViewport.y + 30.0f * density;
                    int tapLine = std::max(0, (int)((y0 - codeTop + editorScrollY) / lh));
                    float adv = std::max(4.0f, font.measureWidth("M", fs));
                    int tapCol = std::max(0, (int)((x0 - rViewport.x - gutterW) / adv));
                    lc_editor_set_cursor_line_col(tapLine, tapCol);
                    if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(true);
                } else if (!showProjectsTab && currentIs3D && activeScript.empty() && rViewport.contains(x0, y0) && !runningLua && touchMode == 1) {
                    editorFocused = false;
                    if (callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
                    // Roblox-like picking: the instance under the finger is selected, never
                    // its parent folder/model. Empty space clears the selection.
                    std::string hitId = raycastPart(x0, y0);
                    selectedId = hitId;
                    multiSelectedIds.clear();
                    propsScrollY = 0.0f;
                    if (!hitId.empty()) {
                        // Instances show up in the inspector / tree immediately.
                        showProperties = true;
                        showExplorer = true;
                    }
                    if (!hitId.empty()) {
                        if (auto *n = scene.findById(hitId)) {
                            camTargetX = n->posX; camTargetY = n->posY; camTargetZ = n->posZ;
                        }
                    }
                }
            }
        }
        touchMode = 0; dragAxis = -1; lastPinch = -1;
    }
}

void StudioApp::onTextInput(const std::string &utf8) {
    if (utf8.empty()) return;
    if (modal == ModalKind::AI && aiPromptFocused) aiPrompt += utf8;
    else if (modal == ModalKind::TEXT_PROMPT) promptValue += utf8;
    else if (commandFocused) commandText += utf8;
    else if (!activeScript.empty() && !showProjectsTab) {
        editorStatus.clear();
        lc_editor_insert(utf8.c_str());
    }
}

void StudioApp::onKeyCode(int keyCode) {
    auto popUtf8 = [](std::string &s) {
        while (!s.empty() && ((uint8_t)s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    };
    if (modal == ModalKind::AI && aiPromptFocused) {
        if (keyCode == 67) popUtf8(aiPrompt);
        else if (keyCode == 66) aiPrompt.push_back('\n');
        else if (keyCode == 4 && callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
        return;
    }
    if (modal == ModalKind::TEXT_PROMPT) {
        if (keyCode == 67) popUtf8(promptValue);
        else if (keyCode == 66 && callbacks.setKeyboardVisible) callbacks.setKeyboardVisible(false);
        return;
    }
    if (commandFocused) {
        if (keyCode == 67) popUtf8(commandText);
        else if (keyCode == 66) {
            std::string cmd = commandText;
            commandText.clear();
            execCommand(cmd);
        }
        return;
    }
    if (!activeScript.empty() && !showProjectsTab) {
        if (keyCode == 67) lc_editor_backspace();
        else if (keyCode == 66) lc_editor_newline();
        else if (keyCode == 61) lc_editor_insert(std::string(prefTabSpaces, ' ').c_str());
        else if (keyCode == 19) lc_editor_move_cursor(0, -1);
        else if (keyCode == 20) lc_editor_move_cursor(0, 1);
        else if (keyCode == 21) lc_editor_move_cursor(-1, 0);
        else if (keyCode == 22) lc_editor_move_cursor(1, 0);
    }
}
