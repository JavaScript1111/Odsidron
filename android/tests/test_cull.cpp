// SPDX-License-Identifier: MIT - Obsidian Core Studio, see LICENSE
// Host test for the 3D culling maths (studio_cull.hpp).
//
// Regression for "я ещё их вижу, а парты уже куллятся": a part that is on screen - or close enough
// to the edge that the cone margin still covers it - must never be reported as hidden.
#include <cmath>
#include <cstdio>
#include <string>

#include "studio_cull.hpp"

static int failures = 0;

static void check(bool ok, const std::string &what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++failures;
    }
}

int main() {
    const float kPi = 3.14159265f;
    const float fovY = 53.0f * kPi / 180.0f;
    const float aspect = 1.7f;
    StudioCull::Camera cam{};
    cam.eye[0] = 0; cam.eye[1] = 0; cam.eye[2] = 10;
    cam.fwd[0] = 0; cam.fwd[1] = 0; cam.fwd[2] = -1;
    cam.right[0] = 1; cam.right[1] = 0; cam.right[2] = 0;
    cam.up[0] = 0; cam.up[1] = 1; cam.up[2] = 0;
    cam.tanY = std::tan(fovY * 0.5f);
    cam.tanX = cam.tanY * aspect;
    cam.farZ = 2000.0f;
    cam.margin = 1.30f;

    const float edgeX = 10.0f * cam.tanX;   // exactly the right screen edge 10 units away
    const float edgeY = 10.0f * cam.tanY;

    check(StudioCull::sphereInView(cam, 0, 0, 0, 0.5f), "part in the middle of the view is hidden");
    check(StudioCull::sphereInView(cam, edgeX, 0, 0, 0.2f), "part on the right screen edge is hidden");
    check(StudioCull::sphereInView(cam, -edgeX, 0, 0, 0.2f), "part on the left screen edge is hidden");
    check(StudioCull::sphereInView(cam, 0, edgeY, 0, 0.2f), "part on the top screen edge is hidden");
    check(StudioCull::sphereInView(cam, 0, -edgeY, 0, 0.2f), "part on the bottom screen edge is hidden");

    // 15% outside the edge: still visible because the cone is 30% wider than the screen.
    check(StudioCull::sphereInView(cam, edgeX * 1.15f, 0, 0, 0.2f),
          "part just outside the edge was culled (cone margin lost)");
    check(StudioCull::sphereInView(cam, 0, edgeY * 1.15f, 0, 0.2f),
          "part just above the edge was culled (cone margin lost)");

    // 40% outside: the margin must not turn culling off completely.
    check(!StudioCull::sphereInView(cam, edgeX * 1.40f, 0, 0, 0.2f),
          "part far off screen is still drawn (culling disabled)");
    check(!StudioCull::sphereInView(cam, 0, edgeY * 1.40f, 0, 0.2f),
          "part far above the screen is still drawn (culling disabled)");

    // Behind the camera, and far behind it.
    check(!StudioCull::sphereInView(cam, 0, 0, 12, 0.5f), "part behind the camera is drawn");
    check(StudioCull::sphereInView(cam, 0, 0, 13, 5.0f), "big part reaching into view was culled");

    // A large part whose centre is off screen but which still covers the corner.
    check(StudioCull::sphereInView(cam, edgeX * 2.0f, 0, 0, edgeX * 1.5f),
          "large part overlapping the edge was culled");

    // Far plane.
    check(!StudioCull::sphereInView(cam, 0, 0, -3000, 1.0f), "part past the far plane is drawn");

    // Light box: inside, just outside, and clear outside.
    const float lc[3] = {0, 45, 0};
    const float lf[3] = {0, -1, 0};
    const float lr[3] = {1, 0, 0};
    const float lu[3] = {0, 0, 1};
    const float inView[3] = {0, 20, 0};
    check(StudioCull::sphereInLightBox(inView, 1.0f, lc, 38.0f, 1.0f, 110.0f, lf, lr, lu),
          "caster under the sun was dropped");
    const float outside[3] = {120, 20, 0};
    check(!StudioCull::sphereInLightBox(outside, 1.0f, lc, 38.0f, 1.0f, 110.0f, lf, lr, lu),
          "caster far outside the light box is still kept");

    if (failures) {
        std::printf("%d cull test(s) failed\n", failures);
        return 1;
    }
    std::printf("cull tests ok\n");
    return 0;
}
