// Shared helper for the host tests that inspect or run the starter project.
//
// "New 3D Game" writes main.obs, scene.json and scripts/{player,joystick,camera,obsidian_sdk}
// from Java string constants in ProjectStore.java. There is no file on disk to test, so the
// tests pull those constants back out of the Java source, decoding escapes exactly like javac
// would, and can then either inspect them or run a real project through the embedded runtime.
#ifndef OBSIDIAN_TESTS_PROJECT_TEMPLATE_SRC_HPP
#define OBSIDIAN_TESTS_PROJECT_TEMPLATE_SRC_HPP

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace TplSrc {

inline std::string readFile(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Body of "private static String <sig>" with every string literal concatenated.
inline std::string jitExtract(const std::string &java, const std::string &sig) {
    const std::string needle = "static String " + sig;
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

inline std::string projectStoreSource() {
    return readFile("android/app/src/main/java/com/obsidiancore/studio/ProjectStore.java");
}

struct Template {
    std::string mainObs;
    std::string sceneJson;
    std::string player;
    std::string joystick;
    std::string camera;
    std::string sdk;
};

inline Template loadTemplate() {
    const std::string java = projectStoreSource();
    Template t;
    t.sceneJson = jitExtract(java, "playableSceneJson()");
    t.player = jitExtract(java, "playerScriptObs()");
    t.joystick = jitExtract(java, "joystickScriptObs()");
    t.camera = jitExtract(java, "cameraScriptObs()");
    t.sdk = jitExtract(java, "obsidianSdkCode()");
    // main.obs is assembled inline by create3DScratchProject(); keep this in step with it.
    t.mainObs = "-- StarterGame (3D Game with Joystick + Animations)\n"
                "json = require('json')\n"
                "sdk = require('scripts.obsidian_sdk')\n"
                "scene = sdk.Scene()\n"
                "world = scene:GetNode('World3D')\n\n"
                "sdk.load_scene('scene.json', world)\n"
                "require('scripts.player')\n\n"
                "func update(float dt):\n"
                "    scene:step(dt)\n";
    return t;
}

inline bool writeFile(const std::string &path, const std::string &body) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << body;
    return true;
}

inline bool writeProject(const std::string &dir, const Template &t) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir + "/scripts", ec);
    return writeFile(dir + "/main.obs", t.mainObs) &&
           writeFile(dir + "/scene.json", t.sceneJson) &&
           writeFile(dir + "/scripts/player.obs", t.player) &&
           writeFile(dir + "/scripts/joystick.obs", t.joystick) &&
           writeFile(dir + "/scripts/camera.obs", t.camera) &&
           writeFile(dir + "/scripts/obsidian_sdk.obs", t.sdk);
}

} // namespace TplSrc

#endif
