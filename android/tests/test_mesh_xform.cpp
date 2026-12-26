// Host test for the fast node transform and the vertex generation that feeds the mesh cache.
//
// transformVert() rebuilds the rotation with sin/cos for every vertex; makeXform() bakes it once
// per node (see studio_scene.hpp). If the two ever disagree, every part in the scene is drawn at
// a slightly wrong place, so this test compares them on a spread of angles and points.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "studio_scene.hpp"

static int failures = 0;

static void check(bool ok, const std::string &what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++failures;
    }
}

int main() {
    const float angles[] = {0.0f, 17.0f, 45.0f, -90.0f, 123.4f, 180.0f, 271.5f, -359.0f};
    const float pts[][3] = {{0, 0, 0}, {1, 0, 0}, {0, 2, 0}, {0, 0, 3}, {-1.5f, 0.25f, 4.0f},
                            {7, -3, 2}};
    float worst = 0.0f;
    int compared = 0;
    for (float rx : angles) {
        for (float ry : angles) {
            for (float rz : angles) {
                SceneNode n;
                n.posX = 3.25f; n.posY = -1.5f; n.posZ = 8.0f;
                n.rotX = rx; n.rotY = ry; n.rotZ = rz;
                StudioScene::Xform xf = StudioScene::makeXform(n);
                for (const auto &p : pts) {
                    Vec3f fast = StudioScene::xformPoint(xf, p[0], p[1], p[2]);
                    Vec3f slow = StudioScene::transformVert(n, p[0], p[1], p[2]);
                    float d = std::fabs(fast.x - slow.x) + std::fabs(fast.y - slow.y) + std::fabs(fast.z - slow.z);
                    if (d > worst) worst = d;
                    ++compared;
                }
            }
        }
    }
    check(worst < 1e-3f, "makeXform/xformPoint disagree with transformVert by " + std::to_string(worst));
    std::printf("transform parity: %d points, worst delta %.6f\n", compared, worst);

    // Bounding radius has to contain the part, otherwise frustum culling removes visible geometry.
    SceneNode box;
    box.sizeX = 4; box.sizeY = 2; box.sizeZ = 6;
    box.rotX = 33; box.rotY = -51; box.rotZ = 91;
    float r = StudioScene::boundRadius(box);
    float worstCorner = 0.0f;
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2)
            for (int sz = -1; sz <= 1; sz += 2) {
                Vec3f c = StudioScene::transformVert(box, sx * 2.0f, sy * 1.0f, sz * 3.0f);
                float d = std::sqrt(c.x * c.x + c.y * c.y + c.z * c.z);
                if (d > worstCorner) worstCorner = d;
            }
    check(r >= worstCorner, "boundRadius is smaller than the real corner distance");
    std::printf("bound radius: %.4f (farthest corner %.4f)\n", r, worstCorner);

    // Generated meshes must be finite and their normals unit length: the cache stores them verbatim
    // for many frames, so a NaN would stay on screen.
    const char *classes[] = {"Part", "Sphere", "Cylinder", "Wedge", "Plane"};
    int totalVerts = 0;
    for (const char *cls : classes) {
        SceneNode n;
        n.className = cls;
        n.sizeX = 2; n.sizeY = 1.5f; n.sizeZ = 1;
        n.cornerRadius = 0.15f;
        n.segments = 24;
        n.argbColor = 0xFF00FF00u;
        std::vector<MeshVertex> verts;
        StudioScene::appendPartMesh(n, verts);
        check(!verts.empty(), std::string("no vertices for ") + cls);
        check(verts.size() % 3 == 0, std::string("vertex count is not triangles for ") + cls);
        for (const auto &v : verts) {
            check(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z),
                  std::string("non-finite position in ") + cls);
            float len = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
            check(std::fabs(len - 1.0f) < 1e-3f, std::string("non-unit normal in ") + cls);
        }
        totalVerts += (int)verts.size();
    }
    std::printf("primitives: %d vertices across 5 classes\n", totalVerts);

    // Detail scaling must actually change the tessellation, otherwise the Performance preset does
    // nothing for the GPU.
    SceneNode sph;
    sph.className = "Sphere";
    sph.sizeX = 2; sph.sizeY = 2; sph.sizeZ = 2;
    sph.segments = 24;
    StudioScene::meshDetailScale = 0.5f;
    std::vector<MeshVertex> low;
    StudioScene::appendPartMesh(sph, low);
    StudioScene::meshDetailScale = 1.5f;
    std::vector<MeshVertex> high;
    StudioScene::appendPartMesh(sph, high);
    StudioScene::meshDetailScale = 1.0f;
    check(low.size() < high.size(), "meshDetailScale does not change the sphere tessellation");
    std::printf("sphere low/high: %zu / %zu vertices\n", low.size(), high.size());

    if (failures) {
        std::printf("%d mesh test(s) failed\n", failures);
        return 1;
    }
    std::printf("mesh tests ok\n");
    return 0;
}
