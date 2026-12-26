// SPDX-License-Identifier: MIT - Obsidian Core Studio, see LICENSE
#pragma once
#include <algorithm>
#include <cmath>

// Camera-frustum test used to skip 3D parts before they are tessellated.
//
// It is deliberately generous: a wrong "visible" only costs a little CPU, a wrong "hidden" makes
// a part vanish while the user is still looking at it ("я ещё их вижу, а парты уже куллятся").
// Hence the margin on the cone, the minimum radius, and the fact that culling only ever runs while
// a game is playing - the editor draws the whole scene.
namespace StudioCull {

struct Camera {
    float eye[3] = {0, 0, 0};
    float fwd[3] = {0, 0, -1};
    float right[3] = {1, 0, 0};
    float up[3] = {0, 1, 0};
    float tanX = 1.0f;       // tangent of the horizontal half-angle
    float tanY = 1.0f;       // tangent of the vertical half-angle
    float farZ = 2000.0f;
    float margin = 1.30f;    // cone is this much wider than the screen
};

inline float dot3(const float *a, const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

inline bool sphereInView(const Camera &c, float cx, float cy, float cz, float r) {
    const float d[3] = {cx - c.eye[0], cy - c.eye[1], cz - c.eye[2]};
    const float fz = dot3(c.fwd, d);
    if (fz + r < 0.0f) return false;                      // fully behind the eye
    if (fz - r > c.farZ) return false;                    // beyond the far plane
    const float z = std::max(fz, 0.0f);
    const float ax = std::fabs(dot3(c.right, d));
    const float ay = std::fabs(dot3(c.up, d));
    if (ax > z * c.tanX * c.margin + r) return false;
    if (ay > z * c.tanY * c.margin + r) return false;
    return true;
}

// The light's ortho box: only casters inside it can reach the shadow map at all.
inline bool sphereInLightBox(const float c[3], float r, const float center[3], float halfSize,
                             float zNear, float zFar, const float fwd[3], const float right[3],
                             const float up[3]) {
    const float d[3] = {c[0] - center[0], c[1] - center[1], c[2] - center[2]};
    const float fz = dot3(fwd, d);
    if (fz < zNear - r || fz > zFar + r) return false;
    if (std::fabs(dot3(right, d)) > halfSize + r) return false;
    if (std::fabs(dot3(up, d)) > halfSize + r) return false;
    return true;
}

}  // namespace StudioCull
