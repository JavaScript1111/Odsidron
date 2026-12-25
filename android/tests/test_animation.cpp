#include "studio_scene.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>

// Host-side checks for the Roblox-style multi-track animation model.
// Build: g++ -std=c++17 -I android/app/src/main/cpp -I src android/tests/test_animation.cpp

int main() {
    // 1) Legacy single-track clip still loads and samples.
    AnimDoc legacy;
    bool ok = AnimDoc::parse(R"({"name":"float","loop":true,"keyframes":[{"t":0,"px":0,"py":2,"pz":0,"sx":2,"sy":2,"sz":2},{"t":1,"px":0,"py":4,"pz":0,"sx":2,"sy":2,"sz":2}]})", legacy);
    assert(ok);
    assert(legacy.tracks.size() == 1);
    assert(legacy.tracks[0].nodeId.empty());
    SceneNode n; n.className = "Box";
    legacy.tracks[0].sample(0.5f, n);
    assert(std::fabs(n.posY - 3.0f) < 1e-3f);

    // 2) Multi-track clip: capture, save, reload, sample.
    AnimDoc doc;
    doc.name = "wave";
    doc.loop = false;
    doc.length = 3.0f;
    SceneNode a; a.id = "n1"; a.name = "Torso"; a.className = "Part"; a.posY = 0.0f;
    AnimTrack &tr = doc.ensureTrack(a);
    tr.upsert(AnimTrack::capture(a, 0.0f));
    a.posY = 2.0f;
    tr.upsert(AnimTrack::capture(a, 1.0f));
    a.rotY = 90.0f;
    tr.upsert(AnimTrack::capture(a, 2.0f));
    assert(tr.keys.size() == 3);
    tr.upsert(AnimTrack::capture(a, 1.02f));   // near-duplicate overwrites
    assert(tr.keys.size() == 3);

    std::string json = doc.toJson();
    AnimDoc back;
    assert(AnimDoc::parse(json, back));
    assert(back.tracks.size() == 1);
    assert(back.tracks[0].nodeId == "n1");
    assert(back.tracks[0].nodeName == "Torso");
    assert(back.tracks[0].keys.size() == 3);
    assert(std::fabs(back.duration() - 3.0f) < 1e-4f);
    SceneNode b; b.className = "Part";
    back.tracks[0].sample(0.5f, b);
    assert(std::fabs(b.posY - 0.98039f) < 2e-3f);   // key time moved to 1.02 by the overwrite
    back.tracks[0].sample(1.5f, b);
    assert(std::fabs(b.rotY - 90.0f) < 1e-2f);   // overwritten key carries rotY 90

    // 3) Second track + removal.
    SceneNode c; c.id = "n2"; c.name = "Head"; c.className = "Box"; c.posZ = -1.0f;
    AnimTrack &tr2 = doc.ensureTrack(c);
    tr2.upsert(AnimTrack::capture(c, 0.0f));
    assert(doc.tracks.size() == 2);
    assert(doc.trackIndex("n2") == 1);
    doc.dropTrack("n2");
    assert(doc.tracks.size() == 1);

    // 4) Containers are not animatable, instances are.
    SceneNode folder; folder.className = "Folder";
    SceneNode model;  model.className  = "Model";
    SceneNode part;   part.className   = "Part";
    SceneNode light;  light.className  = "PointLight3D";
    SceneNode service; service.className = "World3D";
    assert(!folder.canAnimate());
    assert(!model.canAnimate());
    assert(!service.canAnimate());
    assert(part.canAnimate());
    assert(light.canAnimate());

    // 5) removeNear only drops keys close to the playhead.
    AnimTrack rem;
    rem.upsert(AnimTrack::capture(a, 0.0f));
    rem.upsert(AnimTrack::capture(a, 1.0f));
    assert(!rem.removeNear(0.6f, 0.2f));
    assert(rem.removeNear(1.05f, 0.2f));
    assert(rem.keys.size() == 1);

    std::printf("anim tests ok\n");
    return 0;
}
