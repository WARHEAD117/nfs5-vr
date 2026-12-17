#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Generated from native_vertex.hlsl by build_validate.py; no runtime file access.
inline constexpr char NATIVE_VERTEX_SOURCE[] = R"nativehlsl(
// SPDX-License-Identifier: GPL-3.0-or-later
// Native XYZ route: no source projection, screen XY, RHW or reconstruction.
cbuffer NativeTransforms : register(b1) {
    row_major float4x4 g_WorldFromLocal;
    row_major float4x4 g_EyeFromWorld;
    row_major float4x4 g_ClipFromEye;
    float4 g_SourceClipStage;
    float4 g_LegacyDepthUnusedVS;
    float4 g_VertexTreatment;
};
struct VertexIn {
    float3 position:POSITION;
    float4 diffuse:COLOR0;
    float4 specular:COLOR1;
    float2 uv0:TEXCOORD0;
    float2 uv1:TEXCOORD1;
};
// Exact linkage/interpolation of the existing frozen SCENE MainPS.
struct PixelIn {
    float4 position:SV_Position;
    noperspective float4 diffuse:COLOR0;
    noperspective float4 specular:COLOR1;
    float4 uv:TEXCOORD0;
    noperspective float depth:TEXCOORD1;
    float rhw:TEXCOORD2;
    float4 fog:FOGPOINT;
    float2 sourceNearFar:SV_ClipDistance0;
};
PixelIn NativeVS(VertexIn input) {
    PixelIn o;
    float4 source=mul(g_WorldFromLocal,float4(input.position,1));
    float4 eye=mul(g_EyeFromWorld,source);
    o.position=mul(g_ClipFromEye,eye);
    o.position.z+=g_SourceClipStage.z*o.position.w;
    float envelopeZ=g_SourceClipStage.w==1?eye.z:source.z;
    o.sourceNearFar=float2(envelopeZ-g_SourceClipStage.x,g_SourceClipStage.y-envelopeZ);
    // CPU admission proves conservative float bounds for all three stages for
    // every referenced vertex; an unsafe corner rejects the WHOLE draw before
    // upload. Never replace one bad corner and reconnect an altered triangle.
    o.diffuse=g_VertexTreatment.x==1?float4(1,1,1,1):input.diffuse.zyxw;
    o.specular=input.specular.zyxw;
    o.uv=float4(input.uv0,input.uv1);
    // NativePS uses the original legacy depth coefficients and measured pixelW.
    // The independent hardware fixture proves E0/pixelW for this shader path.
    // No pre-clip z/w division: an outside corner can legally have tiny/zero w.
    o.depth=0;
    o.rhw=1; // Existing PS quotient is identity; hardware interpolates UV/w.
    o.fog=float4(eye.xyz,0); // exponential fog: over the distance to the eye (see Shade)
    return o;
}
)nativehlsl";
