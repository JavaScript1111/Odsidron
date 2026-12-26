// Host test for the starter project that "New 3D Game" writes.
//
// The template used to be one 190-line player.obs that mixed input, physics, camera and the
// on-screen controls in a single file. It is now split into scripts/player.obs (controller),
// scripts/joystick.obs (input + controls) and scripts/camera.obs (orbit camera). The three
// sources live inside ProjectStore.java as Java string literals, so this test pulls them back
// out of the Java file exactly the way the compiler would, checks them with the real Obsidronium
// parser, and enforces the split so nobody quietly merges them back into one blob.
#include <cstdio>
#include <string>

#include "obsidian_core.h"
#include "project_template_src.hpp"
#include "studio_lang.hpp"
#include "studio_scene.hpp"

static int failures = 0;

static void check(bool ok, const std::string &what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++failures;
    }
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
    const std::string java = TplSrc::projectStoreSource();
    if (java.empty()) {
        std::printf("FAIL: cannot read ProjectStore.java (run from the repository root)\n");
        return 1;
    }

    const std::string player = TplSrc::jitExtract(java, "playerScriptObs()");
    const std::string joystick = TplSrc::jitExtract(java, "joystickScriptObs()");
    const std::string camera = TplSrc::jitExtract(java, "cameraScriptObs()");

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
    check(has(player, "_joy_ver6"), "player carries the current template tag");

    // Input lives in joystick.obs - it must not move the character itself.
    check(has(joystick, "func joy_on_touch("), "joystick owns touch input");
    check(has(joystick, "func joy_draw("), "joystick draws the on-screen controls");
    check(!has(joystick, "player.Position"), "joystick does not move the player");
    check(!has(joystick, "vy -="), "joystick has no physics");
    check(has(joystick, "_joy_ver6"), "joystick carries the current template tag");

    // Camera lives in camera.obs - it must not touch input or the HUD.
    check(has(camera, "func cam_update("), "camera owns the follow camera");
    check(!has(camera, "draw_circle"), "camera does not draw the controls");
    check(!has(camera, "on_touch"), "camera does not read touches directly");
    check(has(camera, "_joy_ver6"), "camera carries the current template tag");

    // Module state has to be a plain global: a typed declaration is local to its file, which is
    // what made 2.6.0 raise "number expected" on every frame (see test_project_smoke.cpp).
    check(StudioLang::fileLocalIssues(joystick).empty(), "joystick publishes its state without type words");
    check(StudioLang::fileLocalIssues(camera).empty(), "camera publishes its state without type words");

    // Language mode: strict Lua accepts plain Lua and rejects Obsidronium sugar with a line.
    const std::string luaOk =
        "function on_update(dt)\n    local x = 1\n    if x > 0 then\n        print(x)\n    end\nend\n";
    const std::string luaBad = "float speed = 3\nfunc step(dt):\n    speed = speed + dt\n";
    check(StudioLang::firstBlockingIssue(StudioLang::LUA, luaOk).empty(), "plain Lua passes Lua mode");
    check(!StudioLang::firstBlockingIssue(StudioLang::LUA, luaBad).empty(),
          "Obsidronium sugar is rejected in Lua mode");
    check(StudioLang::firstBlockingIssue(StudioLang::OBSIDRONIUM, luaBad).empty(),
          "Obsidronium mode accepts its own syntax");
    check(!StudioLang::fileLocalIssues(luaBad).empty(), "a typed top-level variable is reported as file-local");
    check(StudioLang::fileLocalIssues(luaOk).empty(), "plain globals are not reported");

    // Nothing regressed into one giant file.
    check(lineCount(player) <= 110, "player.obs stays under 110 lines");
    check(lineCount(joystick) <= 110, "joystick.obs stays under 110 lines");
    check(lineCount(camera) <= 60, "camera.obs stays under 60 lines");

    // The project is created with all three files, and old projects are migrated.
    check(has(java, "scripts/joystick.obs"), "New 3D Game writes scripts/joystick.obs");
    check(has(java, "scripts/camera.obs"), "New 3D Game writes scripts/camera.obs");
    check(has(java, "writeModules(project)"), "legacy player.obs is upgraded to the split layout");

    // The sky exists in scene.json for every 3D project, and a hand-painted sky survives the clock.
    const std::string app = TplSrc::readFile("android/app/src/main/cpp/studio_app.cpp");
    const std::string hpp = TplSrc::readFile("android/app/src/main/cpp/studio_app.hpp");
    const std::string scene = TplSrc::readFile("android/app/src/main/cpp/studio_scene.hpp");
    check(!app.empty() && !hpp.empty() && !scene.empty(), "editor sources are readable");
    check(has(scene, "bool ensureEnvironment()"), "StudioScene can create a missing Environment node");
    check(has(app, "scene.ensureEnvironment()"), "the editor creates Environment when it is missing");
    check(has(app, "env->skyPreset == \"Custom\") return;"), "the clock keeps a custom sky");
    check(has(hpp, "bool showGrid = false;"), "the editor grid starts off, so it can be turned off");
    check(has(java, "project.json"), "New 3D Game writes project.json with the script language");
    check(has(app, "StudioLang::firstBlockingIssue(scriptLang"),
          "play refuses scripts that break the chosen language");
    check(has(app, "saveProjectSettings();"), "the language choice is saved with the project");

    // The sky has to be in scene.json from day one, and a scene without the node gets one.
    std::string playable = TplSrc::jitExtract(java, "playableSceneJson()");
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
