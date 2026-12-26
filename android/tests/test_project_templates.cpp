// Host test for the starter project that "New 3D Game" writes.
//
// The template used to be one 190-line player.obs that mixed input, physics, camera and the
// on-screen controls in a single file. It is now split into scripts/player.obs (controller),
// scripts/joystick.obs (input + controls) and scripts/camera.obs (orbit camera). The three
// sources live inside ProjectStore.java as Java string literals, so this test pulls them back
// out of the Java file exactly the way the compiler would, checks them with the real Obsidronium
// parser, and enforces the split so nobody quietly merges them back into one blob.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "obsidian_core.h"
#include "studio_scene.hpp"

static int failures = 0;

static void check(bool ok, const std::string &what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++failures;
    }
}

static std::string readFile(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Pulls the body of "private static String <sig>" out of the Java source and concatenates every
// string literal in it, decoding \n, \t, \" and \\ the way javac does.
static std::string extractJavaMethod(const std::string &java, const std::string &sig) {
    const std::string needle = "private static String " + sig;
    size_t at = java.find(needle);
    if (at == std::string::npos) return std::string();
    size_t bodyStart = java.find('\n', at);
    if (bodyStart == std::string::npos) return std::string();
    size_t end = java.find("\n    }\n", bodyStart);
    if (end == std::string::npos) end = java.size();
    std::string out;
    bool inStr = false;
    for (size_t i = bodyStart; i < end; ++i) {
        char c = java[i];
        if (!inStr) {
            if (c == '"') inStr = true;
            continue;
        }
        if (c == '"') {
            inStr = false;
            continue;
        }
        if (c == '\\' && i + 1 < end) {
            char n = java[++i];
            if (n == 'n') out += '\n';
            else if (n == 't') out += '\t';
            else if (n == 'r') out += '\r';
            else out += n;
            continue;
        }
        out += c;
    }
    return out;
}

static int lineCount(const std::string &src) {
    int n = 1;
    for (char c : src)
        if (c == '\n') ++n;
    return n;
}

static bool has(const std::string &hay, const char *needle) {
    return hay.find(needle) != std::string::npos;
}

static void compile(const std::string &name, const std::string &src) {
    char *err = nullptr;
    if (!obsidian_check(src.c_str(), name.c_str(), &err)) {
        std::printf("FAIL: %s does not compile: %s\n", name.c_str(), err ? err : "syntax error");
        ++failures;
    }
    if (err) obsidian_free(err);
}

int main() {
    const std::string root = "android/app/src/main/java/com/obsidiancore/studio/ProjectStore.java";
    std::string java = readFile(root);
    if (java.empty()) {
        std::printf("FAIL: cannot read %s (run from the repository root)\n", root.c_str());
        return 1;
    }

    std::string player = extractJavaMethod(java, "playerScriptObs()");
    std::string joystick = extractJavaMethod(java, "joystickScriptObs()");
    std::string camera = extractJavaMethod(java, "cameraScriptObs()");

    check(!player.empty(), "playerScriptObs() exists and is not empty");
    check(!joystick.empty(), "joystickScriptObs() exists and is not empty");
    check(!camera.empty(), "cameraScriptObs() exists and is not empty");

    compile("scripts/player.obs", player);
    compile("scripts/joystick.obs", joystick);
    compile("scripts/camera.obs", camera);

    // player.obs is a controller that loads the two modules it needs.
    check(has(player, "require('scripts.joystick')"), "player requires scripts.joystick");
    check(has(player, "require('scripts.camera')"), "player requires scripts.camera");
    check(has(player, "scene.OnUpdate:Connect"), "player connects the frame update once");
    check(has(player, "_joy_ver5"), "player carries the current template tag");

    // Input lives in joystick.obs - it must not move the character itself.
    check(has(joystick, "func joy_on_touch("), "joystick owns touch input");
    check(has(joystick, "func joy_draw("), "joystick draws the on-screen controls");
    check(!has(joystick, "player.Position"), "joystick does not move the player");
    check(!has(joystick, "vy -="), "joystick has no physics");
    check(has(joystick, "_joy_ver5"), "joystick carries the current template tag");

    // Camera lives in camera.obs - it must not touch input or the HUD.
    check(has(camera, "func cam_update("), "camera owns the follow camera");
    check(!has(camera, "draw_circle"), "camera does not draw the controls");
    check(!has(camera, "on_touch"), "camera does not read touches directly");
    check(has(camera, "_joy_ver5"), "camera carries the current template tag");

    // Nothing regressed into one giant file.
    check(lineCount(player) <= 110, "player.obs stays under 110 lines");
    check(lineCount(joystick) <= 110, "joystick.obs stays under 110 lines");
    check(lineCount(camera) <= 60, "camera.obs stays under 60 lines");

    // The project is created with all three files, and old projects are migrated.
    check(has(java, "scripts/joystick.obs"), "New 3D Game writes scripts/joystick.obs");
    check(has(java, "scripts/camera.obs"), "New 3D Game writes scripts/camera.obs");
    check(has(java, "writeModules(project)"), "legacy player.obs is upgraded to the split layout");

    // The sky exists in scene.json for every 3D project, and a hand-painted sky survives the clock.
    std::string app = readFile("android/app/src/main/cpp/studio_app.cpp");
    std::string hpp = readFile("android/app/src/main/cpp/studio_app.hpp");
    std::string scene = readFile("android/app/src/main/cpp/studio_scene.hpp");
    check(!app.empty() && !hpp.empty() && !scene.empty(), "editor sources are readable");
    check(has(scene, "bool ensureEnvironment()"), "StudioScene can create a missing Environment node");
    check(has(app, "scene.ensureEnvironment()"), "the editor creates Environment when it is missing");
    check(has(app, "env->skyPreset == \"Custom\") return;"), "the clock keeps a custom sky");
    check(has(hpp, "bool showGrid = false;"), "the editor grid starts off, so it can be turned off");

    // The sky has to be in scene.json from day one, and a scene without the node gets one.
    std::string playable = extractJavaMethod(java, "playableSceneJson()");
    check(!playable.empty(), "playableSceneJson() exists and is not empty");
    check(has(playable, "skyTopColor"), "the template scene stores the sky colours");
    check(has(playable, "skyPreset"), "the template scene stores the sky preset");
    check(has(playable, "skyTexture"), "the template scene stores the panorama fields");

    namespace fs = std::filesystem;
    std::string dirA = "/tmp/tpl_sky_a";
    std::string dirB = "/tmp/tpl_sky_b";
    std::error_code ec;
    fs::remove_all(dirA, ec);
    fs::remove_all(dirB, ec);
    fs::create_directories(dirA, ec);
    fs::create_directories(dirB, ec);
    {
        std::ofstream out(dirA + "/scene.json", std::ios::binary | std::ios::trunc);
        out << playable;
    }
    {
        // A project whose scene.json predates the Environment node: no sky at all.
        std::ofstream out(dirB + "/scene.json", std::ios::binary | std::ios::trunc);
        out << R"({"nextId":10,"root":{"id":"n0","name":"SceneTree","className":"SceneTree",)"
               R"("expanded":true,"children":[{"id":"n1","name":"World3D","className":"World3D",)"
               R"("expanded":true,"children":[]}]}})";
    }
    StudioScene a = StudioScene::loadOrCreate(dirA);
    const SceneNode *envA = a.findEnvironment();
    check(envA != nullptr, "the template scene loads with an Environment node");
    if (envA) {
        check(envA->skyTopColor == 0xFF1E6EC4u, "template sky top is the Day colour");
        check(envA->skyBotColor == 0xFF8CC4F2u, "template sky horizon is the Day colour");
        check(envA->skyPreset == "Day", "template sky preset is Day");
        check(envA->skyTexture.empty(), "template sky has no panorama until one is picked");
    }

    StudioScene b = StudioScene::loadOrCreate(dirB);
    check(b.findEnvironment() == nullptr, "a scene without a sky has none to begin with");
    check(b.ensureEnvironment(), "ensureEnvironment() reports that it created the node");
    check(b.findEnvironment() != nullptr, "the sky node now exists");
    check(!b.ensureEnvironment(), "ensureEnvironment() is idempotent");
    if (const SceneNode *envB = b.findEnvironment()) {
        check(envB->skyTopColor == 0xFF1E6EC4u, "a created sky starts at the Day colour");
        check(envB->clockTime > 0.0f, "a created sky has a usable hour");
    }
    check(has(b.toJson(), "skyTopColor"), "the created sky is written to scene.json");

    fs::remove_all(dirA, ec);
    fs::remove_all(dirB, ec);

    if (failures == 0) std::printf("project template tests ok\n");
    return failures == 0 ? 0 : 1;
}
