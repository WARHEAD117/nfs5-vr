#pragma once

// HLSL sources, compiled at start up.
// The scene shader emulates the D3D7 fixed function pipeline for pre transformed
// vertices. Two texture stages, specular add, alpha test and fog.

namespace dx11z::shaders
{
    inline constexpr char SCENE[] = R"hlsl(
cbuffer DrawConstants : register( b0 )
{
    float4 g_Target; // width, height, 1 / width, 1 / height
    int4 g_ColorOp[2]; // op, arg1, arg2, unused
    int4 g_AlphaOp[2];
    float4 g_Factor;
    float4 g_FogColor;
    float4 g_FogParams; // start, end, density, table mode
    int4 g_Flags; // fog enable, specular enable, alpha func, texture mask
    float4 g_AlphaRef; // reference 0 to 1
};

cbuffer EyeConstants : register( b1 )
{
    float4 g_SourcePinhole;
    float4 g_EyeFromSource[3];
    float4 g_EyeProjection;
    float4 g_EyeDepth;
    int4 g_EyeMode;
    float4 g_SourceDepth; // dc, e0, bias: TL z = dc + e0*rhw + bias for the main camera
};

// Dynamic car reflections ([Dx11] VrDynamicReflections): the scene around the player's car of the previous
// frame in a world-aligned cube (CubeGS). The game's env pass (sphere map SPC2/SPC3 of view-space normals)
// gets the normal back from its UVs and looks the cube up along the real reflection of each eye's ray
// (ReflectPS). Other users of this source (native pipeline, HUD) keep PixelIn and MainPS unchanged and own b2.
// Convex car mirror (g_EyeMode.x == 2): homogeneous W of the source point (DrawMirrorEyes); depth scales by it.
cbuffer MirrorConstants : register( b4 )
{
    float4 g_MirrorW;
    float4 g_MirrorF; // x: f of the convex map (W = f + z, z the depth behind the glass)
};

// Depth of an eye vertex whose distance is scaled by 1/k (decal pulls, k = shifted rhw / rhw). Flat: the reciprocal
// depth times k. Convex (mode 2): the pull is meant in the scene's distance, before the map squeezes everything into
// f behind the glass (there 1% of the squeezed depth is tens of metres: a far tree pulled in front of the road), so
// the depth behind the glass is pulled first and mapped again, z' = f z / (f + z).
float PulledDepth( float3 eye, float w, float k )
{
    if ( g_EyeMode.x != 2 )
        return eye.z * g_EyeDepth.x + g_EyeDepth.y * w * k;
    float f = g_MirrorF.x, d = g_EyeDepth.y; // d: the eye's distance from the glass plane (mirror depth = d / depth)
    float z = max( ( d + w - f ) / k - d, -0.5 * f );
    return eye.z * g_EyeDepth.x + g_EyeDepth.y * eye.z / ( d + f * z / ( f + z ) );
}

cbuffer ReflectConstants : register( b3 )
{
    float4 g_EnvK[3];     // live view normal = K * the env pass's view normal (the head rotation the observer took out)
    float4 g_EnvWorld[3]; // world direction = W * view direction
    float4 g_Reflect;     // enable, mix, cube near, cube far
    float4 g_EnvSky;      // the frame's clear colour, a = known: the sky where the game drew no dome
    float4 g_EnvCar[3];   // the player car's box in capture space: axis rows, w = half extent (< 0: none)
    float4 g_EnvParams;   // x: mip bias (blur), y: show sources, z: side cube depth readable, w: side shift (0 none, 1 road, 2 depth)
    float4 g_EnvSideShift; // xyz: the car now from the side cube's anchor, w: the car's centre above the ground (0: unknown)
    float4 g_EnvFaceShift[6]; // the car now from where each face of the side cube was taken (one anchor: all the same)
    float4 g_EnvEye;      // xyz: the game camera from the car (a view point p is W p + this), w: 1 = rays from the surface (VrReflectionOrigin)
    float4 g_EnvCarInfo;  // x: opponents in g_EnvCars, y: 1 = the cars-free side cube readable
    float4 g_EnvCars[64]; // per opponent: its 3 axis rows (w: half extent with margin), then its centre now from the car
    float4 g_EnvFaceCars[96]; // per side cube face, per opponent (16 each): its centre when that face was taken, from the face's place
};

// CubeGS: 1 + the only face a draw goes into (a face pass of VrReflectionFaces), 0: every face it touches.
cbuffer CubeFaceConstants : register( b6 )
{
    uint4 g_CubeFace;
};

// The D3D cube face a direction falls in (+X, -X, +Y, -Y, +Z, -Z).
uint CubeFaceOf( float3 d )
{
    float3 a = abs( d );
    if ( a.x >= a.y && a.x >= a.z ) return d.x >= 0 ? 0 : 1;
    if ( a.y >= a.z ) return d.y >= 0 ? 2 : 3;
    return d.z >= 0 ? 4 : 5;
}

Texture2D g_Texture0 : register( t0 );
Texture2D g_Texture1 : register( t1 );
TextureCube g_EnvCube : register( t2 );  // live: this view's scene, last flip
TextureCube g_EnvSide : register( t3 );  // the mirror-type passes, built over 3 flips (none: reads 0)
TextureCube g_EnvSkyCube : register( t4 ); // the game's sky as all passes drew it (none: reads 0)
SamplerState g_Sampler0 : register( s0 );
SamplerState g_Sampler1 : register( s1 );
SamplerState g_EnvSampler : register( s2 );
TextureCube<float> g_EnvSideDepth : register( t5 ); // the side cube's depth (none: g_EnvParams.z 0)
SamplerState g_EnvPoint : register( s3 );
TextureCube<float> g_EnvLiveDepth : register( t6 ); // the live cube's depth
TextureCube g_EnvSideFree : register( t7 );            // the side cube without the opponents (g_EnvCarInfo.y)
TextureCube<float> g_EnvSideFreeDepth : register( t8 );

// How far the side cube saw along v from where v's face was taken: its depth back to the face axis's distance
// (z = n / (1 - d (f - n) / f), CubeGS without the decal pulls), over the cosine to that axis. Nothing there (1): far.
float CubeDistance( TextureCube<float> depth, float3 v )
{
    float d = depth.SampleLevel( g_EnvPoint, v, 0 );
    float n = g_Reflect.z, f = g_Reflect.w;
    float z = n / max( 1.0 - d * ( f - n ) / f, n / f );
    float3 a = abs( v ) / max( length( v ), 1e-6 );
    return z / max( max( a.x, a.y ), a.z );
}

float LiveDistance( float3 v ) { return CubeDistance( g_EnvLiveDepth, v ); }

// d (from opponent i's centre) inside its box.
bool InCar( int i, float3 d )
{
    float3 l = abs( float3( dot( g_EnvCars[i * 4].xyz, d ), dot( g_EnvCars[i * 4 + 1].xyz, d ), dot( g_EnvCars[i * 4 + 2].xyz, d ) ) );
    return l.x <= g_EnvCars[i * 4].w && l.y <= g_EnvCars[i * 4 + 1].w && l.z <= g_EnvCars[i * 4 + 2].w;
}

// A point p from the car now: the same point from the place its side cube face was taken.
float3 SideFrom( float3 p )
{
    return p + g_EnvFaceShift[CubeFaceOf( p + g_EnvFaceShift[CubeFaceOf( p )].xyz )].xyz;
}

// The ray from o along r, where it meets what a side cube (by its depth) saw: a point t along it whose distance from the
// face's place matches the distance seen that way, a few steps from the distance seen along the ray itself; returned as
// seen from that place.
float3 SideMarch( TextureCube<float> depth, float3 o, float3 r )
{
    float t = CubeDistance( depth, r ) - dot( g_EnvFaceShift[CubeFaceOf( r )].xyz + o, r );
    [unroll] for ( int i = 0; i < 3; ++i )
    {
        t = clamp( t, 0.05, 5000.0 );
        float3 v = SideFrom( o + r * t );
        t += CubeDistance( depth, v ) - length( v );
    }
    return SideFrom( o + r * clamp( t, 0.05, 5000.0 ) );
}

struct VertexIn
{
    float4 m_Position : POSITION;
    float4 m_Diffuse : COLOR0;
    float4 m_Specular : COLOR1;
    float2 m_Uv0 : TEXCOORD0;
    float2 m_Uv1 : TEXCOORD1;
};

struct PixelIn
{
    float4 m_Position : SV_Position;
    noperspective float4 m_Diffuse : COLOR0;
    noperspective float4 m_Specular : COLOR1;
    float4 m_Uv : TEXCOORD0;
    noperspective float m_Depth : TEXCOORD1;
    float m_Rhw : TEXCOORD2;
    // What the fog is measured from (see Shade): w > 0: 1 / (distance along the view axis), screen-linear, as the game's
    // own drivers fog the flat picture; w == 0: xyz = the point seen from the game's camera (the eyes: its distance).
    float4 m_Fog : FOGPOINT;
};

// MainVS output: PixelIn plus, for the env pass (g_Reflect.x), the view ray and the normal as the sphere map gives it
// (|z| only); MainPS reads the prefix.
struct VertexOut
{
    PixelIn m_Pixel;
    float3 m_View : TEXCOORD3;   // eye -> vertex, game view space (source with z negated)
    float3 m_Normal : TEXCOORD4; // the env pass normal: x, y and |z|, before K
    float4 m_Point : TEXCOORD5;  // the vertex in game view space as xyz / w (flat: the view ray over rhw, both screen-linear)
};

PixelIn SceneVS( VertexIn input, out float3 viewRay, out float3 envNormal, out float4 viewPoint )
{
    PixelIn output;
    viewRay = float3( 0, 0, 0 );
    viewPoint = float4( 0, 0, 0, 1 );
    envNormal = float3( 0, 0, 1 );
    float sourceRhw = input.m_Position.w;
    float rhw = ( sourceRhw > 0.0 && sourceRhw < 1e30 ) ? sourceRhw : 1.0;

    // D3D7 pixel centers sit on integers, D3D11 ones on halves.
    float2 ndc;
    ndc.x = ( input.m_Position.x + 0.5 ) * g_Target.z * 2.0 - 1.0;
    ndc.y = 1.0 - ( input.m_Position.y + 0.5 ) * g_Target.w * 2.0;

    // THRASH supplies screen positions and projected z. Keep clip.w constant:
    // colors, alpha, specular and vertex/table fog are screen-linear, and a
    // coplanar overlay must not acquire a different z from an RHW round trip.
    // Only texture coordinates require perspective correction. This matches
    // the original OpenGL driver's (u*rhw,v*rhw,rhw) interpolation contract.
    output.m_Position = float4( ndc, saturate( input.m_Position.z ), 1.0 );
    output.m_Diffuse = input.m_Diffuse.zyxw;
    output.m_Specular = input.m_Specular.zyxw;
    output.m_Uv = float4( input.m_Uv0, input.m_Uv1 ) * rhw;
    output.m_Depth = input.m_Position.z;
    output.m_Rhw = rhw;
    output.m_Fog = float4( 0, 0, 0, rhw );

    if ( g_EyeMode.x != 0 && g_EyeMode.z != 0 )
    {
        // Background (sky dome, sun, clouds: depth always, no depth write, drawn before the world):
        // the game puts it at arbitrary depths (the sun sprite at rhw 1, one unit away; dome
        // vertices behind the camera at negative rhw), so only its direction is used and it is
        // drawn at infinity: eye rotation without translation. Negative rhw keeps the ray pointing
        // backwards, so the hardware clips such triangles properly instead of dropping them.
        if ( !all( isfinite( input.m_Position.xy ) ) || !( abs( sourceRhw ) >= 1e-20 && abs( sourceRhw ) <= 1e20 ) )
        {
            output.m_Position = float4( 0, 0, -1, 1 );
            return output;
        }
        // The vertex keeps its real source point (x, y, 1) / rhw: only the eye translation is dropped.
        // Its real depth matters for perspective-correct texturing: flattening a backdrop whose corners
        // lie 100..400 units away onto one plane warped its texture whenever the eye turned away from
        // the game camera.
        float3 source = float3( ( input.m_Position.x - g_SourcePinhole.z ) / g_SourcePinhole.x,
                                ( g_SourcePinhole.w - input.m_Position.y ) / g_SourcePinhole.y, 1.0 ) / sourceRhw;
        float3 eye = float3( dot( g_EyeFromSource[0].xyz, source ), dot( g_EyeFromSource[1].xyz, source ), dot( g_EyeFromSource[2].xyz, source ) );
        output.m_Fog = float4( source, 0 );
        // Depth as if at half the far plane: inside the clip range for either depth convention
        // (true infinity can land just outside it); depth test is off for these batches anyway.
        float far = ( g_EyeDepth.w > g_EyeDepth.z && g_EyeDepth.w < 1e6 ) ? g_EyeDepth.w : 1e4;
        output.m_Position = float4(
            eye.x * g_EyeProjection.x + eye.z * g_EyeProjection.z,
            eye.y * g_EyeProjection.y + eye.z * g_EyeProjection.w,
            eye.z * ( g_EyeDepth.x + g_EyeDepth.y / ( 0.5 * far ) ), eye.z );
        if ( !all( isfinite( output.m_Position ) ) )
            output.m_Position = float4( 0, 0, -1, 1 );
        output.m_Uv = float4( input.m_Uv0, input.m_Uv1 );
        output.m_Rhw = 1.0;
    }
    else if ( g_EyeMode.x != 0 )
    {
        // VR has a strict source contract; the desktop's historical RHW=1
        // fallback must not manufacture a one-unit-deep 3D vertex. Clip invalid
        // inputs out before any division, including flush-to-zero subnormals.
        if ( !all( isfinite( input.m_Position.xy ) ) ||
             !( sourceRhw >= 1e-20 && sourceRhw <= 1e20 ) )
        {
            output.m_Position = float4( 0, 0, -1, 1 );
            return output;
        }
        // Recover the real source camera ray, including its principal point;
        // never infer it from the desktop window, eye image or mirror viewport.
        // The headlight beam (453CA0) multiplies RHW in place by q >= 10 for projective
        // texturing; deferred submission hands those vertices to every pass. Their depth
        // comes from TL z instead, and q is restored for the (u*q, v*q, q) quotient.
        float q = 1.0;
        if ( g_EyeMode.y != 0 )
        {
            float rhwZ = ( input.m_Position.z - g_SourceDepth.x - g_SourceDepth.z ) / g_SourceDepth.y;
            if ( rhwZ > 1e-20 && sourceRhw > 5.0 * rhwZ ) { q = sourceRhw / rhwZ; rhw = rhwZ; }
        }
        float z = 1.0 / rhw;
        float4 source = float4(
            ( input.m_Position.x - g_SourcePinhole.z ) / g_SourcePinhole.x * z,
            ( g_SourcePinhole.w - input.m_Position.y ) / g_SourcePinhole.y * z,
            z, 1.0 );
        float3 eye = float3( dot( g_EyeFromSource[0], source ),
                            dot( g_EyeFromSource[1], source ),
                            dot( g_EyeFromSource[2], source ) );
        output.m_Fog = float4( source.xyz, 0 );
        float w = g_EyeMode.x == 2 ? dot( g_MirrorW, source ) : 1.0;
        output.m_Position = float4(
            eye.x * g_EyeProjection.x + eye.z * g_EyeProjection.z,
            eye.y * g_EyeProjection.y + eye.z * g_EyeProjection.w,
            eye.z * g_EyeDepth.x + g_EyeDepth.y * w, eye.z );
        // Decal nudge (car shadows -0.0112, skid marks and lights a few 1/32768): the game writes
        // a whole batch's TL z a constant dz below what its RHW gives; the driver measures it per
        // batch (g_SourceDepth.w). Depth from RHW alone loses it and the decal z-fights the
        // coplanar road, so give the vertex the eye depth of the point with the equivalent RHW
        // (k = rhw/(rhw + dz/e0) of its distance). Only the depth moves; the position stays exact.
        // The offsets are steps of the game's z, so they are taken as the game meant them: with its own near plane
        // 0.15 (z = dc + e0*rhw, near = -e0/dc; e0 = -0.15*dc), not the cockpit's 0.03, which made them 5 times the
        // pull (far shadows 5..8% instead of 1..2%; a shadow drawn after its car covered the car's lower rear as a
        // dark line). Near, the offsets are tiny either way: dash dials are offset depth-writing batches.
        float gameE0 = g_EyeMode.y != 0 ? -max( -g_SourceDepth.y / g_SourceDepth.x, 0.15 ) * g_SourceDepth.x : -0.15;
        // Car shadows (g_EyeMode.w > 1: the bits of a float): depth-tested as if they lay some centimetres above the road,
        // see Driver::ShadowLift, which gives the share of the distance that is.
        if ( g_EyeMode.w > 1 && q == 1.0 )
            output.m_Position.z = PulledDepth( eye, w, asfloat( g_EyeMode.w ) );
        else if ( g_EyeMode.y != 0 && q == 1.0 && g_SourceDepth.w != 0.0 )
        {
            float shifted = max( rhw + g_SourceDepth.w / gameE0, 0.5 * rhw ); // pushed away: at most twice the distance
            output.m_Position.z = PulledDepth( eye, w, shifted / rhw );
        }
        // Blended decals the game lays on a surface with no offset of their own (distant car shadows): on the
        // flat screen both got bit-identical depths and LESSEQUAL passed; recomputed per eye from different
        // triangles they z-fight. Pulled toward the eye by the game's smallest decal offset, one 1/32768 step of
        // its z (g_EyeMode.w). The headlight beam (q > 1) is the same: the lit road drawn again over the road, its
        // depth from TL z here and the road's from RHW, a float apart, so it flickered on the road.
        else if ( g_EyeMode.w != 0 || q != 1.0 )
            output.m_Position.z = PulledDepth( eye, w, ( rhw - ( 1.0 / 32768.0 ) / gameE0 ) / rhw );
        if ( !all( isfinite( output.m_Position ) ) )
            output.m_Position = float4( 0, 0, -1, 1 );
        // The hardware now clips each eye against its own near plane and
        // interpolates raw UV by this eye's homogeneous w. The pixel shader's
        // legacy quotient remains identity here, while the desktop path above
        // retains its exact screen-linear color/projected-depth contract.
        output.m_Uv = float4( input.m_Uv0, input.m_Uv1 ) * q;
        output.m_Rhw = q;
        if ( g_Reflect.x != 0 )
        {
            // u, v = 0.5 + 0.5 * n.xy / sqrt( 1 + |n.z| ) (the sphere map of 0x445520): |n.z| = 1 - |2uv - 1|^2. The
            // driver rewrites them with normals from the triangles and the sign of n.z in u's lowest bit (g_Reflect.x 2,
            // 1 = away from the camera; EnvGeometryNormals). View space is source space with z negated.
            float2 ab = input.m_Uv0 * 2.0 - 1.0;
            float nz = saturate( 1.0 - dot( ab, ab ) );
            envNormal = float3( ab * sqrt( 1.0 + nz ), g_Reflect.x > 1.5 && ( asuint( input.m_Uv0.x ) & 1 ) ? -nz : nz );
            // This eye in source space: -R^T t of the rigid eyeFromSource.
            float3 e = -( g_EyeFromSource[0].xyz * g_EyeFromSource[0].w + g_EyeFromSource[1].xyz * g_EyeFromSource[1].w + g_EyeFromSource[2].xyz * g_EyeFromSource[2].w );
            viewRay = float3( source.xy - e.xy, e.z - source.z );
            viewPoint = float4( source.xy, -source.z, 1.0 );
        }
    }
    else if ( g_Reflect.x != 0 )
    {
        // The flat game's env pass (DrawFlatReflect): position and depth as the game drew them, the view ray through
        // the game's pinhole from the eye at the origin (a direction, so screen-linear interpolation keeps it right)
        // and the normal from the sphere map as above.
        float2 ab = input.m_Uv0 * 2.0 - 1.0;
        float nz = saturate( 1.0 - dot( ab, ab ) );
        envNormal = float3( ab * sqrt( 1.0 + nz ), g_Reflect.x > 1.5 && ( asuint( input.m_Uv0.x ) & 1 ) ? -nz : nz );
        viewRay = float3( ( input.m_Position.x - g_SourcePinhole.z ) / g_SourcePinhole.x, ( g_SourcePinhole.w - input.m_Position.y ) / g_SourcePinhole.y, -1.0 );
        viewPoint = float4( viewRay, rhw );
    }
    return output;
}

VertexOut MainVS( VertexIn input )
{
    VertexOut output;
    output.m_Pixel = SceneVS( input, output.m_View, output.m_Normal, output.m_Point );
    return output;
}

// Cube capture: the eye path's output with eyeFromSource = world-aligned capture frame, projection identity and
// depth (1, 0) is the capture-space point (x, y, z, z); each triangle goes to the faces whose frustum it touches.
// Face bases follow the D3D cube layout (+X, -X, +Y, -Y, +Z, -Z: right, up, forward).
struct CubeOut
{
    PixelIn m_Pixel;
    uint m_Face : SV_RenderTargetArrayIndex;
};

static const float3 CubeRight[6] = { float3( 0, 0, -1 ), float3( 0, 0, 1 ), float3( 1, 0, 0 ), float3( 1, 0, 0 ), float3( 1, 0, 0 ), float3( -1, 0, 0 ) };
static const float3 CubeUp[6] = { float3( 0, 1, 0 ), float3( 0, 1, 0 ), float3( 0, 0, -1 ), float3( 0, 0, 1 ), float3( 0, 1, 0 ), float3( 0, 1, 0 ) };
static const float3 CubeForward[6] = { float3( 1, 0, 0 ), float3( -1, 0, 0 ), float3( 0, 1, 0 ), float3( 0, -1, 0 ), float3( 0, 0, 1 ), float3( 0, 0, -1 ) };

[maxvertexcount( 18 )]
void CubeGS( triangle VertexOut input[3], inout TriangleStream<CubeOut> stream )
{
    // Clipped-out vertices come as (0, 0, -1, 1); valid ones have w == z.
    [unroll] for ( int i = 0; i < 3; ++i )
        if ( input[i].m_Pixel.m_Position.w != input[i].m_Pixel.m_Position.z ) return;
    bool background = g_EyeMode.z != 0;
    float nearZ = background ? 1e-4 : g_Reflect.z, farZ = g_Reflect.w;
    // The car itself (all three corners inside its box) stays out: it would cover everything around the centre. Not in
    // the face passes: the game draws no player car in its mirror views, and the box (with its margin, below the road)
    // held the road under the car, all of the downward face.
    if ( !background && g_CubeFace.x == 0 )
    {
        bool inside = true;
        [unroll] for ( int b = 0; b < 3; ++b )
        {
            float3 q = input[b].m_Pixel.m_Position.xyz;
            float3 l = abs( float3( dot( g_EnvCar[0].xyz, q ), dot( g_EnvCar[1].xyz, q ), dot( g_EnvCar[2].xyz, q ) ) );
            inside = inside && l.x <= g_EnvCar[0].w && l.y <= g_EnvCar[1].w && l.z <= g_EnvCar[2].w;
        }
        if ( inside ) return;
    }
#ifdef CUBE_FREE
    // The cars-free side cube (CubeFreeGS): no opponent either (all three corners inside one's box), so an opponent's
    // panels can look past themselves (ReflectPS).
    [loop] for ( int car = 0; car < int( g_EnvCarInfo.x ); ++car )
    {
        bool inside = true;
        [unroll] for ( int b = 0; b < 3; ++b ) inside = inside && InCar( car, input[b].m_Pixel.m_Position.xyz - g_EnvCars[car * 4 + 3].xyz );
        if ( inside ) return;
    }
#endif
    // The pulls of SceneVS (nudged decals, blended overlays with no offset of their own, the headlight beam with q > 1)
    // vanish with the capture depth (1, 0): the lit road and the road z-fought in the cube, flickering below the
    // horizon on a car standing still. The same k here from the source point (eye = M source + t), the depth as if at
    // the capture distance / k.
    float pull[3] = { 1.0, 1.0, 1.0 };
    if ( !background )
    {
        float gameE0 = g_EyeMode.y != 0 ? -max( -g_SourceDepth.y / g_SourceDepth.x, 0.15 ) * g_SourceDepth.x : -0.15;
        [unroll] for ( int p = 0; p < 3; ++p )
        {
            float3 d = input[p].m_Pixel.m_Position.xyz - float3( g_EyeFromSource[0].w, g_EyeFromSource[1].w, g_EyeFromSource[2].w );
            float rhw = 1.0 / dot( float3( g_EyeFromSource[0].z, g_EyeFromSource[1].z, g_EyeFromSource[2].z ), d );
            bool beam = input[p].m_Pixel.m_Rhw != 1.0;
            if ( !( rhw > 0.0 ) ) continue;
            if ( g_EyeMode.y != 0 && !beam && g_SourceDepth.w != 0.0 ) pull[p] = max( rhw + g_SourceDepth.w / gameE0, 0.5 * rhw ) / rhw;
            else if ( g_EyeMode.w != 0 || beam ) pull[p] = ( rhw - ( 1.0 / 32768.0 ) / gameE0 ) / rhw;
        }
    }
    [unroll] for ( int f = 0; f < 6; ++f )
    {
        if ( g_CubeFace.x != 0 && f != int( g_CubeFace.x ) - 1 ) continue;
        float3 c[3];
        [unroll] for ( int k = 0; k < 3; ++k )
        {
            float3 q = input[k].m_Pixel.m_Position.xyz;
            c[k] = float3( dot( q, CubeRight[f] ), dot( q, CubeUp[f] ), dot( q, CubeForward[f] ) );
        }
        if ( ( c[0].x > c[0].z && c[1].x > c[1].z && c[2].x > c[2].z ) || ( c[0].x < -c[0].z && c[1].x < -c[1].z && c[2].x < -c[2].z ) ||
             ( c[0].y > c[0].z && c[1].y > c[1].z && c[2].y > c[2].z ) || ( c[0].y < -c[0].z && c[1].y < -c[1].z && c[2].y < -c[2].z ) ||
             ( c[0].z < nearZ && c[1].z < nearZ && c[2].z < nearZ ) )
            continue;
        [unroll] for ( int v = 0; v < 3; ++v )
        {
            CubeOut o;
            o.m_Pixel = input[v].m_Pixel;
            float z = background ? 0.999 * c[v].z : ( c[v].z - nearZ * pull[v] ) * farZ / ( farZ - nearZ );
            o.m_Pixel.m_Position = float4( c[v].x, c[v].y, z, c[v].z );
            o.m_Face = f;
            stream.Append( o );
        }
        stream.RestartStrip();
    }
}

float4 Argument( int arg, float4 current, float4 diffuse, float4 specular, float4 tex )
{
    float4 value;

    int source = arg & 0x0F;
    if ( source == 0 )
        value = diffuse;
    else if ( source == 1 )
        value = current;
    else if ( source == 2 )
        value = tex;
    else if ( source == 3 )
        value = g_Factor;
    else
        value = specular;

    if ( ( arg & 0x10 ) != 0 )
        value = 1.0 - value;
    if ( ( arg & 0x20 ) != 0 )
        value = value.aaaa;

    return value;
}

float4 Combine( int op, float4 a1, float4 a2, float4 current, float4 diffuse, float4 tex )
{
    switch ( op )
    {
    case 2:
        return a1;
    case 3:
        return a2;
    case 4:
        return a1 * a2;
    case 5:
        return a1 * a2 * 2.0;
    case 6:
        return a1 * a2 * 4.0;
    case 7:
        return a1 + a2;
    case 8:
        return a1 + a2 - 0.5;
    case 9:
        return ( a1 + a2 - 0.5 ) * 2.0;
    case 10:
        return a1 - a2;
    case 11:
        return a1 + a2 - a1 * a2;
    case 12:
        return lerp( a2, a1, diffuse.a );
    case 13:
        return lerp( a2, a1, tex.a );
    case 14:
        return lerp( a2, a1, g_Factor.a );
    case 15:
        return a1 + a2 * ( 1.0 - tex.a );
    case 16:
        return lerp( a2, a1, current.a );
    default:
        return current;
    }
}

float4 RunStage( int stage, float4 current, float4 diffuse, float4 specular, float4 tex )
{
    int4 color = g_ColorOp[stage];
    int4 alpha = g_AlphaOp[stage];

    float4 c1 = Argument( color.y, current, diffuse, specular, tex );
    float4 c2 = Argument( color.z, current, diffuse, specular, tex );
    float3 rgb = Combine( color.x, c1, c2, current, diffuse, tex ).rgb;

    float a = current.a;

    if ( alpha.x > 1 )
    {
        float4 a1 = Argument( alpha.y, current, diffuse, specular, tex );
        float4 a2 = Argument( alpha.z, current, diffuse, specular, tex );
        a = Combine( alpha.x, a1, a2, current, diffuse, tex ).a;
    }

    return saturate( float4( rgb, a ) );
}

bool AlphaPasses( float a )
{
    int func = g_Flags.z;
    float ref = g_AlphaRef.x;

    switch ( func )
    {
    case 1:
        return false;
    case 2:
        return a < ref;
    case 3:
        return a == ref;
    case 4:
        return a <= ref;
    case 5:
        return a > ref;
    case 6:
        return a != ref;
    case 7:
        return a >= ref;
    default:
        return true;
    }
}

float4 Shade( PixelIn input, bool reflect, float3 reflectDir, float3 origin )
{
    float4 diffuse = input.m_Diffuse;
    float4 specular = input.m_Specular;

    // A covered MSAA sample can use a pixel-center interpolant outside a thin
    // triangle; its extrapolated RHW may be negative. Preserve that sign and
    // all nonzero magnitudes. A positive epsilon would also distort tiny valid
    // RHW and the implicit UV derivatives. Only exact zero has no defined ratio.
    float q = input.m_Rhw != 0.0 ? input.m_Rhw : 1.0;
    float4 uv = input.m_Uv / q;
    float4 tex0 = ( g_Flags.w & 1 ) ? g_Texture0.Sample( g_Sampler0, uv.xy ) : float4( 1, 1, 1, 1 );
    float4 tex1 = ( g_Flags.w & 2 ) ? g_Texture1.Sample( g_Sampler1, uv.zw ) : float4( 1, 1, 1, 1 );
    if ( reflect )
    {
        // The cube's alpha is its coverage (cleared to 0, so colour is premultiplied). What it did not see is, above
        // the horizon (world +y), the clear colour the game shows as sky; below it, the average of what was seen
        // nearby (coarse mips: rgb / alpha), e.g. the road under the bonnet, which no view sees. The game's own map
        // (a blue sky photo) is no longer mixed in: it showed as odd patches next to the real scene.
        // The live cube over the side cube (both premultiplied over nothing), a little blurred: the car's low-poly
        // panels each reflect their own direction, and a sharp picture showed them as facets.
        // The side cube was built a few flips ago about its anchor: a ray going down meets the road (the car's up axis,
        // its centre g_EnvSideShift.w above the ground), looked up from the anchor (SideShift in the driver). Built face by
        // face, each face has its own: the one of the face the point falls in from there.
        // With its depth, any ray: where it meets what the faces saw (a point t along it whose distance from the face's
        // place matches the distance seen that way, a few steps from the distance seen along the ray itself), looked up
        // from that place. Near walls and the road move with the car alike; far things hardly; nothing seen stays put.
        // The ray starts where the surface is (origin, from the car; g_EnvEye.w), not at the cubes' centre: a bumper two
        // metres ahead of it sees a wall beside it two metres further on. The live cube likewise, by its own depth.
        // An opponent's panel (origin inside its box) whose ray meets that opponent itself (in the live cube: its box now; in
        // the side cube: its box when that face was taken) reads the cars-free side cube there instead, and no live cube.
        float3 r = normalize( reflectDir );
        float3 o = g_EnvEye.w > 0.5 ? origin : float3( 0, 0, 0 );
        float3 sideDir = reflectDir, liveDir = reflectDir;
        int me = -1;
        if ( g_EnvEye.w > 0.5 )
        {
            [loop] for ( int car = 0; car < int( g_EnvCarInfo.x ); ++car )
                if ( InCar( car, o - g_EnvCars[car * 4 + 3].xyz ) ) me = car;
        }
        bool freeSide = false, selfLive = false;
        if ( g_EnvEye.w > 0.5 )
        {
            float t = LiveDistance( r ) - dot( o, r );
            [unroll] for ( int i = 0; i < 3; ++i )
            {
                t = clamp( t, 0.05, 5000.0 );
                float3 v = o + r * t;
                t += LiveDistance( v ) - length( v );
            }
            liveDir = o + r * clamp( t, 0.05, 5000.0 );
        }
        if ( g_EnvParams.w > 1.5 && g_EnvParams.z > 0.5 )
        {
            sideDir = SideMarch( g_EnvSideDepth, o, r );
            if ( me >= 0 && g_EnvCarInfo.y > 0.5 && InCar( me, sideDir - g_EnvFaceCars[CubeFaceOf( sideDir ) * 16 + me].xyz ) )
            {
                freeSide = true;
                sideDir = SideMarch( g_EnvSideFreeDepth, o, r );
            }
        }
        if ( me >= 0 && g_EnvEye.w > 0.5 ) selfLive = InCar( me, liveDir - g_EnvCars[me * 4 + 3].xyz );
        else if ( g_EnvParams.w > 0.5 && g_EnvSideShift.w > 0 )
        {
            float down = -dot( r, g_EnvCar[1].xyz );
            if ( down > 1e-3 ) sideDir = SideFrom( r * min( g_EnvSideShift.w / down, 500.0 ) );
        }
        float keepLive = selfLive ? 0.0 : 1.0;
        float4 live = keepLive * g_EnvCube.SampleBias( g_EnvSampler, liveDir, g_EnvParams.x );
        float4 sideFull = g_EnvSide.SampleBias( g_EnvSampler, sideDir, g_EnvParams.x ), sideFree = g_EnvSideFree.SampleBias( g_EnvSampler, sideDir, g_EnvParams.x );
        float4 env = live + ( 1.0 - live.a ) * ( freeSide ? sideFree : sideFull );
        uint size, height, levels;
        g_EnvCube.GetDimensions( 0, size, height, levels );
        float nearLevel = max( float( levels ) - 4.0, 0.0 ), faceLevel = float( levels ) - 1.0;
        float4 nearLive = keepLive * g_EnvCube.SampleLevel( g_EnvSampler, liveDir, nearLevel );
        float4 near = nearLive + ( 1.0 - nearLive.a ) * ( freeSide ? g_EnvSideFree.SampleLevel( g_EnvSampler, sideDir, nearLevel ) : g_EnvSide.SampleLevel( g_EnvSampler, sideDir, nearLevel ) );
        float4 faceLive = keepLive * g_EnvCube.SampleLevel( g_EnvSampler, liveDir, faceLevel );
        float4 face = faceLive + ( 1.0 - faceLive.a ) * ( freeSide ? g_EnvSideFree.SampleLevel( g_EnvSampler, sideDir, faceLevel ) : g_EnvSide.SampleLevel( g_EnvSampler, sideDir, faceLevel ) );
        float3 ground = near.a > 0.02 ? near.rgb / near.a : ( face.a > 0.002 ? face.rgb / face.a : g_EnvSky.rgb * 0.5 );
        // Behind all of it, the game's own sky (the sky cube: what the passes drew of it, premultiplied). Only where
        // no pass drew sky either: below the horizon the ground fill, above it the clear colour.
        float4 sky = g_EnvSkyCube.SampleBias( g_EnvSampler, reflectDir, g_EnvParams.x );
        float up = smoothstep( -0.04, 0.04, reflectDir.y / max( length( reflectDir ), 1e-6 ) ) * g_EnvSky.a;
        float3 fill = sky.rgb + ( 1.0 - saturate( sky.a ) ) * lerp( ground, g_EnvSky.rgb, up );
        float cover = saturate( env.a );
        float3 straight = cover > 1e-4 ? env.rgb / cover : float3( 0, 0, 0 );
        tex0.rgb = lerp( tex0.rgb, lerp( fill, straight, cover ), g_Reflect.y );
        // [Dx11] VrReflectionSources (g_EnvParams.y): where each reflection comes from instead of what it shows: red the
        // live cube (Main, this frame), green the side cube (cyan: the cars-free one, an opponent past itself), blue the sky
        // cube, magenta filled in (no pass saw it).
        // 2: where the rays start, from the car's centre along its box axes (rows of g_EnvCar): 0.5 + metres / 4.
        if ( g_EnvParams.y > 1.5 )
            return float4( saturate( 0.5 + float3( dot( g_EnvCar[0].xyz, origin ), dot( g_EnvCar[1].xyz, origin ), dot( g_EnvCar[2].xyz, origin ) ) / 4.0 ), 1 );
        if ( g_EnvParams.y > 0.5 )
        {
            float liveShare = saturate( live.a ), sideShare = max( cover - liveShare, 0.0 ), rest = 1.0 - cover;
            float3 source = liveShare * float3( 1, 0, 0 ) + sideShare * ( freeSide ? float3( 0, 1, 1 ) : float3( 0, 1, 0 ) ) + rest * saturate( sky.a ) * float3( 0, 0, 1 ) + rest * ( 1.0 - saturate( sky.a ) ) * float3( 1, 0, 1 );
            return float4( source, 1 );
        }
    }

    float4 current = diffuse;

    if ( g_ColorOp[0].x > 1 )
    {
        current = RunStage( 0, current, diffuse, specular, tex0 );
        if ( g_ColorOp[1].x > 1 )
            current = RunStage( 1, current, diffuse, specular, tex1 );
    }

    if ( g_Flags.y != 0 )
        current.rgb = saturate( current.rgb + specular.rgb );

    if ( !AlphaPasses( current.a ) )
        discard;

    if ( g_Flags.x != 0 )
    {
        float fog;
        int mode = (int)g_FogParams.w;
        float depth = saturate( input.m_Depth );
        // The game's exponential fog is fog over the distance to the eye, its density per metre (0.00043 at dusk on
        // the Cote d'Azur: 16 % at 400 m). Both of the game's own drivers fog that way: the D3D7 one sets a projection
        // matrix for w fog and takes the mode only where the card has it (D3DPRASTERCAPS_WFOG), the 3dfx one builds
        // Glide's table over w. Fogged over the depth buffer's 0..1 the same density is no fog at all. The flat
        // picture takes the distance along the view axis, as those drivers do; the eyes the distance itself, so that
        // turning the head does not change how far a hill looks. (Mode + 8: over the depth value, the test switch.)
        float eyeDepth = input.m_Fog.w > 0.0 ? 1.0 / input.m_Fog.w : length( input.m_Fog.xyz );
        if ( mode >= 8 ) { mode -= 8; eyeDepth = depth; }

        if ( mode == 1 )
            fog = exp( -g_FogParams.z * eyeDepth );
        else if ( mode == 2 )
            fog = exp( -( g_FogParams.z * eyeDepth ) * ( g_FogParams.z * eyeDepth ) );
        else if ( mode == 3 )
            fog = ( g_FogParams.y - depth ) / max( g_FogParams.y - g_FogParams.x, 1e-6 );
        else
            fog = specular.a;
        current.rgb = lerp( g_FogColor.rgb, current.rgb, saturate( fog ) );
    }
    return current;
}

float4 MainPS( PixelIn input ) : SV_Target
{
    return Shade( input, false, float3( 0, 0, 0 ), float3( 0, 0, 0 ) );
}

float4 ReflectPS( VertexOut input ) : SV_Target
{
    // The normal (n1) and its mirror across the game camera's axis plane (n2), both turned by K (the head rotation the
    // observer took out). With the sign from the triangles (g_Reflect.x 2) n1 is the real one; only where it would face
    // away from this eye (smoothed normals at a silhouette, the head moved round the surface) n2 takes over, blended
    // per pixel. Without it (g_Reflect.x 1) n1 is +|z|, towards the camera.
    float3 v = input.m_View, nf = input.m_Normal, nb = float3( nf.xy, -nf.z );
    float3 n1 = float3( dot( g_EnvK[0].xyz, nf ), dot( g_EnvK[1].xyz, nf ), dot( g_EnvK[2].xyz, nf ) );
    float3 n2 = float3( dot( g_EnvK[0].xyz, nb ), dot( g_EnvK[1].xyz, nb ), dot( g_EnvK[2].xyz, nb ) );
    float3 n = lerp( n2, n1, smoothstep( -0.1, 0.05, -dot( normalize( n1 ), normalize( v ) ) ) );
    float3 r = reflect( normalize( v ), normalize( n ) );
    float3 dir = float3( dot( g_EnvWorld[0].xyz, r ), dot( g_EnvWorld[1].xyz, r ), dot( g_EnvWorld[2].xyz, r ) );
    // The surface point from the car (capture axes): its view point turned by W, plus the camera from the car.
    float3 p = input.m_Point.xyz / ( input.m_Point.w != 0.0 ? input.m_Point.w : 1.0 );
    float3 origin = float3( dot( g_EnvWorld[0].xyz, p ), dot( g_EnvWorld[1].xyz, p ), dot( g_EnvWorld[2].xyz, p ) ) + g_EnvEye.xyz;
    return Shade( input.m_Pixel, true, dir, origin );
}
)hlsl";

    // Appended to SCENE for the driver's arms in the eyes ([Dx11] VrHideHands=2): only the part at least VrArmNear from the
    // eyes (this eye's depth, from the pixel's depth: z = depth.x + depth.y / eye z, as the eye vertex shader writes it)
    // is drawn, so the shoulders and sleeves right under the eyes go and the forearm by the hand stays; the tube's inside
    // (back faces, seen through the open cut) is shaded dark like the sleeve's cut face instead of showing the arm hollow.
    inline constexpr char ARM[] = R"hlsl(
cbuffer ArmConstants : register( b5 )
{
    float4 g_Arm;        // x: nearest depth drawn, y: inside shade, z: squared distance kept round the hands (0: by depth)
    float4 g_ArmTarget;  // xy: the eye target's size in pixels
    float4 g_ArmHand[2]; // the hands in eye space, w: 1 when seen
};

float4 ArmPS( PixelIn input, bool front : SV_IsFrontFace ) : SV_Target
{
    float eyeZ = g_EyeDepth.y / ( input.m_Position.z - g_EyeDepth.x );
    if ( g_Arm.z > 0 )
    {
        // The pixel back in eye space (clip x = P0 x + P2 z, y = P5 y + P6 z, w = z): only the arm round a hand stays.
        float2 ndc = float2( 2 * input.m_Position.x / g_ArmTarget.x - 1, 1 - 2 * input.m_Position.y / g_ArmTarget.y );
        float3 p = float3( ( ndc.x - g_EyeProjection.z ) / g_EyeProjection.x, ( ndc.y - g_EyeProjection.w ) / g_EyeProjection.y, 1 ) * eyeZ;
        float3 d0 = p - g_ArmHand[0].xyz, d1 = p - g_ArmHand[1].xyz;
        float nearest = min( g_ArmHand[0].w > 0 ? dot( d0, d0 ) : 1e30, g_ArmHand[1].w > 0 ? dot( d1, d1 ) : 1e30 );
        if ( !( nearest <= g_Arm.z ) )
            discard;
    }
    else if ( !( eyeZ >= g_Arm.x ) )
        discard;
    float4 color = Shade( input, false, float3( 0, 0, 0 ), float3( 0, 0, 0 ) );
    if ( front ) // the eye projection mirrors the winding: the model's outside comes as the back face
        color.rgb *= g_Arm.y;
    return color;
}
)hlsl";

    // Copies a rectangle of one texture into a rectangle of a target, used for present,
    // for scaling the frame to the game resolution on lock and back on write.
    inline constexpr char PRESENT[] = R"hlsl(
cbuffer PresentConstants : register( b0 )
{
    float4 g_Rect; // destination x, y, width, height in target pixels
    float4 g_Params; // brightness, target width, target height, unused
    float4 g_Source; // source u, v, width, height in texture coordinates
};

Texture2D g_Texture : register( t0 );
SamplerState g_Sampler : register( s0 );

struct PixelIn
{
    float4 m_Position : SV_Position;
    float2 m_Uv : TEXCOORD0;
};

PixelIn MainVS( uint id : SV_VertexID )
{
    float2 corner = float2( ( id << 1 ) & 2, id & 2 ) * 0.5;
    float2 pixel = g_Rect.xy + corner * g_Rect.zw;
    PixelIn output;
    output.m_Position = float4( pixel.x / g_Params.y * 2.0 - 1.0, 1.0 - pixel.y / g_Params.z * 2.0, 0.0, 1.0 );
    output.m_Uv = g_Source.xy + corner * g_Source.zw;
    return output;
}

float4 MainPS( PixelIn input ) : SV_Target
{
    float4 color = g_Texture.Sample( g_Sampler, input.m_Uv );
    // THRASH state 2E scales the display gamma ramp.
    color.rgb = saturate( color.rgb * g_Params.x );
    return color;
}
)hlsl";

    inline constexpr char CLEAR[] = R"hlsl(
cbuffer ClearConstants : register( b0 )
{
    float4 g_Rect; // x, y, width, height in target pixels
    float4 g_Target; // target width, height, depth value, unused
    float4 g_Color;
};

struct PixelIn
{
    float4 m_Position : SV_Position;
};

PixelIn MainVS( uint id : SV_VertexID )
{
    float2 corner = float2( ( id << 1 ) & 2, id & 2 ) * 0.5;
    float2 pixel = g_Rect.xy + corner * g_Rect.zw;
    PixelIn output;
    output.m_Position = float4( pixel.x / g_Target.x * 2.0 - 1.0, 1.0 - pixel.y / g_Target.y * 2.0, g_Target.z, 1.0 );
    return output;
}

float4 MainPS( PixelIn input ) : SV_Target
{
    return g_Color;
}
)hlsl";
}
