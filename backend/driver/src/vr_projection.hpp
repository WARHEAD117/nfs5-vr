#pragma once

#include <cmath>
#include <cstdint>

// TL vertices encode the game's already projected positive-forward camera
// coordinates. This restores that space before a GPU per-eye view transform.
// It cannot recover geometry discarded by the game's earlier CPU visibility.
namespace vr_dx11
{
    struct alignas(16) EyeConstants
    {
        float source[4]{};          // focal x/y, principal point x/y in game pixels
        float eyeFromSource[3][4]{};// row-major affine transform, positive forward
        float projection[4]{};      // x/y scale, x/y z coefficient
        float depth[4]{};           // A/B for z=A+B/positiveZ, near/far
        std::int32_t mode[4]{};     // zero preserves the desktop shader exactly; mode[1]: sourceDepth valid
        float sourceDepth[4]{};     // main TL z = dc + e0*rhw (+ bias): dc, e0, bias, unused
    };
    static_assert(sizeof(EyeConstants) == 128);

    // xrFovTans order: left, right, up, down; translation uses the same units
    // as source positive-depth. OpenXR metres must be converted by the caller.
    inline bool makeEyeConstants(EyeConstants &out, const float source[4],
                                 const float affine[3][4], const float xrFovTans[4],
                                 float nearZ, float farZ)
    {
        out = {};
        for (unsigned i = 0; i < 4; ++i)
            if (!std::isfinite(source[i]) || !std::isfinite(xrFovTans[i])) return false;
        for (unsigned i = 0; i < 3; ++i)
            for (unsigned j = 0; j < 4; ++j)
                if (!std::isfinite(affine[i][j]) || std::abs(affine[i][j]) > 1e8f) return false;
        // Explicit normal-float support avoids CPU subnormal acceptance while
        // the shader runs with flush-to-zero. These are admission bounds, not
        // clamps that could silently change a valid camera or tracking pose.
        if (source[0] < 1e-4f || source[1] < 1e-4f || source[0] > 1e8f || source[1] > 1e8f ||
            std::abs(source[2]) > 1e8f || std::abs(source[3]) > 1e8f ||
            !std::isfinite(nearZ) || !std::isfinite(farZ) || nearZ < 1e-5f || farZ > 1e8f ||
            farZ <= nearZ || farZ - nearZ < nearZ * 1e-4f ||
            xrFovTans[1] - xrFovTans[0] < 1e-4f || xrFovTans[2] - xrFovTans[3] < 1e-4f) return false;
        for (unsigned i = 0; i < 4; ++i) if (std::abs(xrFovTans[i]) > 1e4f) return false;
        const double w = double(xrFovTans[1]) - xrFovTans[0];
        const double h = double(xrFovTans[2]) - xrFovTans[3];
        EyeConstants next{};
        for (unsigned i = 0; i < 4; ++i) next.source[i] = source[i];
        for (unsigned i = 0; i < 3; ++i)
            for (unsigned j = 0; j < 4; ++j) next.eyeFromSource[i][j] = affine[i][j];
        next.projection[0] = float(2.0 / w);
        next.projection[1] = float(2.0 / h);
        next.projection[2] = float(-(double(xrFovTans[1]) + xrFovTans[0]) / w);
        next.projection[3] = float(-(double(xrFovTans[2]) + xrFovTans[3]) / h);
        next.depth[0] = float(double(farZ) / (double(farZ) - nearZ));
        next.depth[1] = float(-double(nearZ) * farZ / (double(farZ) - nearZ));
        next.depth[2] = nearZ; next.depth[3] = farZ;
        for (float value : next.projection) if (!std::isfinite(value)) return false;
        for (float value : next.depth) if (!std::isfinite(value)) return false;
        next.mode[0] = 1;
        out = next;
        return true;
    }

    inline bool projectedClip(const EyeConstants &eye, const float xyRhw[3], float clip[4])
    {
        if (!eye.mode[0] || !std::isfinite(xyRhw[0]) || !std::isfinite(xyRhw[1]) ||
            !std::isfinite(xyRhw[2]) || xyRhw[2] < 1e-20f || xyRhw[2] > 1e20f) return false;
        const float z = 1.0f / xyRhw[2];
        const float source[4] = {(xyRhw[0] - eye.source[2]) / eye.source[0] * z,
                                (eye.source[3] - xyRhw[1]) / eye.source[1] * z, z, 1};
        float p[3]{};
        for (unsigned i = 0; i < 3; ++i)
            for (unsigned j = 0; j < 4; ++j) p[i] += eye.eyeFromSource[i][j] * source[j];
        clip[0] = eye.projection[0] * p[0] + eye.projection[2] * p[2];
        clip[1] = eye.projection[1] * p[1] + eye.projection[3] * p[2];
        clip[2] = eye.depth[0] * p[2] + eye.depth[1];
        clip[3] = p[2];
        for (unsigned i = 0; i < 4; ++i) if (!std::isfinite(clip[i])) return false;
        return true;
    }
}
