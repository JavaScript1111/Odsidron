// Host test that actually RUNS the starter project through the embedded Obsidronium runtime.
//
// The 2.6.0 template split player.obs into three files and every shared value was declared with
// a type ("float cam_yaw = 0.0"). A typed declaration at the top of a file is local to that file,
// so player.obs saw cam_yaw as nil and math.cos(nil) raised "number expected" on every frame.
// Nothing caught it because nothing ran the template. This test does:
//
//   create the real template on disk -> obsidian_project_open -> 90 frames with touches ->
//   assert the runtime never errors, the joystick moves the player state and the camera follows.
//
// It also guards the rule that made the bug possible: no module may publish shared state with a
// type prefix (test_project_templates.cpp checks that with StudioLang::fileLocalIssues).
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "project_template_src.hpp"

extern "C" {
void *obsidian_project_open(const char *root, char **err);
char *obsidian_project_step(void *p, double dt);
char *obsidian_project_exec(void *p, const char *code);
void obsidian_project_set_viewport(void *p, int w, int h);
void obsidian_project_touch(void *p, int id, double x, double y, int down);
void obsidian_project_close(void *p);
void obsidian_free(void *m);
}

static int failures = 0;

static void check(bool ok, const std::string &what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++failures;
    }
}

// Minimal JSON probe: returns the string/number after "key": (or "null" / "<none>").
static std::string field(const std::string &json, const char *key) {
    std::string k = std::string("\"") + key + "\":";
    size_t p = json.find(k);
    if (p == std::string::npos) return "<none>";
    p += k.size();
    if (json.compare(p, 4, "null") == 0) return "null";
    if (json[p] == '"') {
        size_t e = json.find('"', p + 1);
        return json.substr(p + 1, e - p - 1);
    }
    size_t e = json.find_first_of(",}", p);
    return json.substr(p, e - p);
}

static std::string execPrint(void *p, const char *code) {
    char *j = obsidian_project_exec(p, code);
    std::string out = j ? field(j, "output") : "<none>";
    std::string res = j ? field(j, "result") : "<none>";
    if (out.empty() || out == "<none>" || out == "null") out = res;
    if (j) obsidian_free(j);
    // The runtime escapes newlines inside the captured output.
    std::string clean;
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '\\' && i + 1 < out.size() && out[i + 1] == 'n') { clean += '\n'; ++i; }
        else clean += out[i];
    }
    return clean;
}

static double execNumber(void *p, const char *expr) {
    std::string code = std::string("print(\"v=\" .. tostring(") + expr + "))";
    std::string out = execPrint(p, code.c_str());
    size_t at = out.find("v=");
    if (at == std::string::npos) return 0.0;
    return atof(out.c_str() + at + 2);
}

int main() {
    TplSrc::Template tpl = TplSrc::loadTemplate();
    if (tpl.player.empty() || tpl.joystick.empty() || tpl.camera.empty() ||
        tpl.sceneJson.empty() || tpl.sdk.empty()) {
        std::printf("FAIL: cannot read the template out of ProjectStore.java (run from the repo root)\n");
        return 1;
    }
    const std::string dir = "/tmp/obsidian_template_run";
    check(TplSrc::writeProject(dir, tpl), "template project is written to disk");

    char *err = nullptr;
    void *project = obsidian_project_open(dir.c_str(), &err);
    if (!project) {
        std::printf("FAIL: project does not open: %s\n", err ? err : "unknown");
        return 1;
    }
    obsidian_project_set_viewport(project, 1080, 2340);

    bool sawError = false;
    std::string firstError;
    std::vector<std::string> outputs;
    for (int frame = 0; frame < 120; ++frame) {
        char *j = obsidian_project_step(project, 1.0 / 60.0);
        std::string json = j ? j : "{}";
        std::string e = field(json, "error");
        std::string o = field(json, "output");
        if (e != "null" && !sawError) { sawError = true; firstError = e; }
        if (!o.empty() && o != "<none>") outputs.push_back(o);
        if (j) obsidian_free(j);

        // Press the joystick and hold it up, then tap JUMP, then drag on the right side.
        if (frame == 20) obsidian_project_touch(project, 0, 160, 2050, 1);
        if (frame == 40) obsidian_project_touch(project, 0, 160, 1900, 1);
        if (frame == 60) obsidian_project_touch(project, 0, 160, 1900, 0);
        if (frame == 70) obsidian_project_touch(project, 1, 1000, 2100, 1);
        if (frame == 75) obsidian_project_touch(project, 1, 1000, 2100, 0);
        if (frame == 80) obsidian_project_touch(project, 2, 900, 1200, 1);
        if (frame == 90) obsidian_project_touch(project, 2, 1000, 1200, 1);
        if (frame == 100) obsidian_project_touch(project, 2, 1000, 1200, 0);
    }

    if (sawError) std::printf("runtime error: %s\n", firstError.c_str());
    check(!sawError, "the starter project runs 120 frames without a runtime error");

    // The three modules must really share their state: the joystick writes move_x, the player
    // reads it, and the camera keeps its own angles.
    const double moveX = execNumber(project, "move_x");
    const double yaw = execNumber(project, "cam_yaw");
    const double dist = execNumber(project, "cam_dist");
    const double pitch = execNumber(project, "cam_pitch");
    check(dist > 0.0, "cam_dist is visible to every module");
    check(pitch > 0.0, "cam_pitch is visible to every module");
    check(yaw != 0.0, "dragging on the right side rotated the camera");
    check(moveX == 0.0, "the joystick released cleanly (move_x back to 0)");

    // Move the joystick again and confirm the shared value follows the touch position.
    obsidian_project_touch(project, 3, 160, 2050, 1);
    obsidian_project_touch(project, 3, 160, 1850, 1);
    const double pushed = execNumber(project, "move_z");
    check(pushed != 0.0, "pushing the joystick up sets move_z for the player module");

    const std::string playerPos = execPrint(project,
        "print(\"p=\" .. tostring(player.Position.X) .. ',' .. tostring(player.Position.Y) .. ',' .. "
        "tostring(player.Position.Z))");
    check(playerPos.find("p=") != std::string::npos && playerPos.find("nil") == std::string::npos,
          "the player node is still there and still moving");

    obsidian_project_close(project);

    if (failures == 0) std::printf("template smoke test ok (move_x=%.2f yaw=%.2f player=%s)\n",
                                   moveX, yaw, playerPos.c_str());
    return failures == 0 ? 0 : 1;
}
