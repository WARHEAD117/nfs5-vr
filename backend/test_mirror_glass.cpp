// Car mirror glass fit (driver/src/mirror_glass.hpp) against the per-car table: every model is placed
// as a cockpit glass in front of a source camera (mirrored or not, yawed/pitched/rolled, some vertices
// missing) and must come back as the right quad in screen order; wrong size, shape, place and
// scrambled vertices must be rejected.
#include <cmath>
#include <cstdio>
#include <cstring>
#include "driver/src/mirror_glass_table.hpp"
#include "driver/src/hand_triangles.hpp"

using namespace dx11z::mirror_glass;
static unsigned passed = 0, total = 0;
static void check( bool ok, const char * what ) { ++total; if (ok) ++passed; else std::printf( "FAIL %s\n", what ); }

struct Pose { double c[3], ex[3], ey[3]; }; // glass centre, unit directions of +s and +t (t down the glass)

static Pose MakePose( double yaw, double pitch, double roll, double cx, double cy, double cz, bool mirrored )
{
    // Glass facing the camera (normal toward -z), s along screen x (or -x when mirrored), t down (screen -y).
    const double cyw = std::cos( yaw ), syw = std::sin( yaw ), cp = std::cos( pitch ), sp = std::sin( pitch ), cr = std::cos( roll ), sr = std::sin( roll );
    double x[3] = {cr, sr, 0}, y[3] = {sr, -cr, 0}; // roll in the screen plane, y = down
    const auto rot = [&]( double v[3] ) {
        double a[3] = {v[0], v[1] * cp - v[2] * sp, v[1] * sp + v[2] * cp};          // pitch about x
        v[0] = a[0] * cyw + a[2] * syw; v[1] = a[1]; v[2] = -a[0] * syw + a[2] * cyw;  // yaw about y
    };
    rot( x ); rot( y );
    Pose p{{cx, cy, cz}, {}, {}};
    for (int k = 0; k < 3; ++k) p.ex[k] = mirrored ? -x[k] : x[k], p.ey[k] = y[k];
    return p;
}

static unsigned Place( const Model & m, const Pose & pose, double scaleW, double scaleH, unsigned skip, Point * pts, unsigned * keys = nullptr )
{
    unsigned n = 0;
    for (unsigned k = 0; k < m.count; ++k)
    {
        if (skip && k % skip == skip - 1) continue;
        const Key & key = kKeys[m.first + k];
        Point & p = pts[n];
        for (int j = 0; j < 3; ++j) p.p[j] = pose.c[j] + (key.s - 0.5) * m.width * scaleW * pose.ex[j] + (key.t - 0.5) * m.height * scaleH * pose.ey[j];
        p.s = key.s; p.t = key.t;
        if (keys) keys[n] = k;
        ++n;
    }
    return n;
}

static bool QuadMatches( const Model & m, const Pose & pose, const float * q )
{
    // Expected corners in screen order: TL is left and up on screen, i.e. smaller x/z and larger y/z.
    double c[4][3];
    for (int i = 0; i < 4; ++i)
    {
        const double s = (i & 1) ? 0.5 : -0.5, t = (i & 2) ? 0.5 : -0.5;
        for (int j = 0; j < 3; ++j) c[i][j] = pose.c[j] + s * m.width * pose.ex[j] + t * m.height * pose.ey[j];
    }
    // The fit returns the screen-ordered corners: check each lies on one expected corner and the order.
    const auto sx = [&]( const float * p ) { return p[0] / p[2]; };
    const auto sy = [&]( const float * p ) { return -p[1] / p[2]; };
    if (!(sx( q + 3 ) > sx( q )) || !(sx( q + 9 ) > sx( q + 6 )) || !(sy( q + 6 ) > sy( q )) || !(sy( q + 9 ) > sy( q + 3 ))) return false;
    for (int i = 0; i < 4; ++i)
    {
        double best = 1e30;
        for (int k = 0; k < 4; ++k)
        {
            double d = 0;
            for (int j = 0; j < 3; ++j) d += (q[i * 3 + j] / 0.995 - c[k][j]) * (q[i * 3 + j] / 0.995 - c[k][j]);
            best = std::fmin( best, d );
        }
        if (std::sqrt( best ) > 0.002) return false; // 2 mm
    }
    return true;
}

int main()
{
    std::printf( "%zu models, %zu keys\n", sizeof( kModels ) / sizeof( *kModels ), sizeof( kKeys ) / sizeof( *kKeys ) );
    // The 356 quick-race glass measured in game: u 0.9933/0.8817, v 0.0020/0.0605.
    check( std::abs( kKeys[kModels[0].first].u - 0.8817f ) < 0.0008f && std::abs( kKeys[kModels[0].first + 1].u - 0.9933f ) < 0.0008f &&
           std::abs( kKeys[kModels[0].first].v - 0.0020f ) < 0.0008f && std::abs( kKeys[kModels[0].first + 3].v - 0.0605f ) < 0.0008f, "356 glass coordinates" );
    Point pts[32];
    float quad[12];
    char what[160];
    const Pose poses[] = {MakePose( 0, 0, 0, 0.05, 0.3, 0.6, false ), MakePose( 0.25, -0.2, 0.05, 0.25, 0.35, 0.55, true ), MakePose( -0.4, 0.15, -0.08, -0.2, 0.2, 0.7, false ),
                          MakePose( 0.1, 0.3, 0.0, 0.1, 0.45, 0.45, true )};
    for (const Model & m : kModels)
    {
        if (m.count == 1) continue; // one coordinate on the whole glass: boxed, below
        for (unsigned pi = 0; pi < sizeof( poses ) / sizeof( *poses ); ++pi)
        {
            for (unsigned skip : {0u, 5u})
            {
                const unsigned n = Place( m, poses[pi], 1, 1, m.count > 5 ? skip : 0, pts );
                Plane g;
                const bool solved = Solve( pts, n, g );
                const Reject r = solved ? Corners( m, pts, n, g, quad ) : RejectFit;
                std::snprintf( what, sizeof( what ), "%s pose %u skip %u: accepted as the right quad (reject %d)", m.cars, pi, skip, int( r ) );
                check( r == Accepted && QuadMatches( m, poses[pi], quad ), what );
            }
        }
        const Pose & pose = poses[1];
        Plane g;
        unsigned n = Place( m, pose, 4, 4, 0, pts );
        std::snprintf( what, sizeof( what ), "%s: 4x size rejected", m.cars );
        check( Solve( pts, n, g ) && Corners( m, pts, n, g, quad ) == RejectSize, what );
        n = Place( m, pose, 1, 2, 0, pts );
        std::snprintf( what, sizeof( what ), "%s: twice the height rejected", m.cars );
        check( Solve( pts, n, g ) && Corners( m, pts, n, g, quad ) == RejectShape, what );
        const Pose far = MakePose( 0.2, 0, 0, 0.5, 0.5, 4.0, false ), behind = MakePose( 0, 0, 0, 0, 0.3, -0.6, false ), edge = MakePose( 1.5, 0, 0, 0, 0, 0.6, false );
        for (const Pose * bad : {&far, &behind, &edge})
        {
            n = Place( m, *bad, 1, 1, 0, pts );
            std::snprintf( what, sizeof( what ), "%s: far / behind / edge-on rejected", m.cars );
            check( Solve( pts, n, g ) && Corners( m, pts, n, g, quad ) == RejectPlace, what );
        }
        // The same coordinates on a face that is not the glass: vertices in the wrong places.
        n = Place( m, pose, 1, 1, 0, pts );
        Point moved[32];
        std::memcpy( moved, pts, sizeof( moved ) );
        for (unsigned i = 0; i < n; ++i) std::memcpy( pts[i].p, moved[(i + 1) % n].p, sizeof( pts[i].p ) );
        std::snprintf( what, sizeof( what ), "%s: scrambled vertices rejected", m.cars );
        const Reject r = Solve( pts, n, g ) ? Corners( m, pts, n, g, quad ) : RejectFit;
        check( r != Accepted, what );
    }
    // VrMirrorGlassUV override: size unknown, only shape and place are checked.
    const Model over{"VrMirrorGlassUV", 0, 0, 0, 4};
    const Pose pose = MakePose( 0.2, -0.1, 0, 0.05, 0.3, 0.6, true );
    Point p4[4];
    const double W = 0.12, H = 0.043;
    for (int i = 0; i < 4; ++i)
    {
        p4[i].s = float( i & 1 ); p4[i].t = float( i >> 1 );
        for (int j = 0; j < 3; ++j) p4[i].p[j] = pose.c[j] + (p4[i].s - 0.5) * W * pose.ex[j] + (p4[i].t - 0.5) * H * pose.ey[j];
    }
    Plane g;
    check( Solve( p4, 4, g ) && Corners( over, p4, 4, g, quad ) == Accepted, "override rectangle accepted" );
    // One coordinate on every glass vertex (356 B Roadster): the box of the points, along the camera x axis.
    for (const Model & m : kModels)
    {
        if (m.count != 1) continue;
        const Pose bp = MakePose( 0.3, 0, 0, 0.2, 0.3, 0.5, false );
        Point b[6];
        for (int i = 0; i < 6; ++i)
        {
            const double s = i < 4 ? double( i & 1 ) : 0.5, t = i < 4 ? double( i >> 1 ) : double( i - 4 );
            for (int j = 0; j < 3; ++j) b[i].p[j] = bp.c[j] + (s - 0.5) * m.width * bp.ex[j] + (t - 0.5) * m.height * bp.ey[j];
        }
        std::snprintf( what, sizeof( what ), "%s: boxed glass accepted as the right quad", m.cars );
        check( Box( b, 6, g ) && Corners( m, b, 6, g, quad ) == Accepted && QuadMatches( m, bp, quad ), what );
        // With frame strips 5 mm wide on each side (same coordinate): shrunk back to the table's glass.
        Point f[6];
        for (int i = 0; i < 6; ++i)
        {
            const double s = i < 4 ? double( i & 1 ) : 0.5, t = i < 4 ? double( i >> 1 ) : double( i - 4 );
            for (int j = 0; j < 3; ++j) f[i].p[j] = bp.c[j] + (s - 0.5) * (m.width + 0.01) * bp.ex[j] + (t - 0.5) * m.height * bp.ey[j];
        }
        std::snprintf( what, sizeof( what ), "%s: boxed glass with its frame shrunk to the glass", m.cars );
        check( Box( f, 6, g, m.width, m.height ) && Corners( m, f, 6, g, quad ) == Accepted && QuadMatches( m, bp, quad ), what );
    }
    // Three collinear points (s, t on one line) cannot define the glass.
    Point line[3] = {{{0, 0, 1}, 0, 0}, {{0.1, 0, 1}, 0.5f, 0.5f}, {{0.2, 0, 1}, 1, 1}};
    check( !Solve( line, 3, g ), "collinear points refused" );
    // Driver hand triangles (VrHideHands): the key matches tools/hand_table.py (a 993 right hand triangle, in any
    // vertex order); an interior triangle and one with a repeated coordinate are not hands.
    {
        const float hand[3][2] = {{0.513266504f, 0.0117891803f}, {0.495805025f, 0.181350052f}, {0.48786059f, 0.0117891803f}};
        const float turned[3][2] = {{0.48786059f, 0.0117891803f}, {0.513266504f, 0.0117891803f}, {0.495805025f, 0.181350052f}};
        const float interior[3][2] = {{0.345779449f, 0.127013549f}, {0.345779449f, 0.247986332f}, {0.497970998f, 0.127013668f}};
        const float flat[3][2] = {{0.513266504f, 0.0117891803f}, {0.513266504f, 0.0117891803f}, {0.48786059f, 0.0117891803f}};
        check( dx11z::hand_triangles::Key( hand ) == 0xF1636C5D465F9133ull, "hand key as hand_table.py" );
        check( dx11z::hand_triangles::IsHand( hand ) && dx11z::hand_triangles::IsHand( turned ), "993 hand triangle recognised in any order" );
        check( !dx11z::hand_triangles::IsHand( interior ) && !dx11z::hand_triangles::IsHand( flat ), "interior and degenerate triangles are not hands" );
        // Level 1 triangles: the race draws the cars' level 1 (tools/carmodel_hilod.py), the table holds it.
        const float finger[3][2] = {{0.922955632f, 0.751607895f}, {0.938642144f, 0.821823001f}, {0.927853107f, 0.766442060f}};
        check( dx11z::hand_triangles::IsHand( finger ) && !dx11z::hand_triangles::IsArm( finger ) && dx11z::hand_triangles::IsArm( hand ), "993 finger is hand only, the upper arm tube is arm" );
        // Arms (VrHideHands=2), from a 993 cockpit frame: a whole forearm triangle, a sleeve piece the game cut at the lower
        // screen edge (its first two vertices on the edge), and a roof piece cut at the top edge.
        const float arm[3][2] = {{0.51592958f, 0.289711833f}, {0.501795888f, 0.289194882f}, {0.502325714f, 0.489847958f}};
        const float cut[3][2] = {{0.539842367f, 0.256829441f}, {0.533981144f, 0.213311493f}, {0.533042848f, 0.278328449f}};
        const float roof[3][2] = {{0.940427542f, 0.340788305f}, {0.940312922f, 0.341128975f}, {0.946670473f, 0.342055112f}};
        const bool cutEdge[3] = {true, true, false}, roofEdge[3] = {false, true, true}, none[3] = {false, false, false};
        check( dx11z::hand_triangles::IsArm( arm ) && dx11z::hand_triangles::IsHand( arm ), "993 forearm triangle is arm" );
        check( dx11z::hand_triangles::IsClipped( cut, cutEdge, true ) && !dx11z::hand_triangles::IsArm( cut ) && !dx11z::hand_triangles::IsHand( cut ), "sleeve piece cut at the screen edge recognised" );
        check( !dx11z::hand_triangles::IsClipped( cut, none, true ), "no cut piece without a vertex on the screen edge" );
        check( !dx11z::hand_triangles::IsClipped( roof, roofEdge, false ) && !dx11z::hand_triangles::IsClipped( interior, cutEdge, false ), "roof and interior pieces are not arm pieces" );
        // The corner prefilter keeps every table triangle and the cut piece, and turns the interior triangle away.
        bool all = true;
        for (const auto & t : dx11z::hand_triangles::kTris)
        {
            const float uv[3][2] = {{t.uv[0], t.uv[1]}, {t.uv[2], t.uv[3]}, {t.uv[4], t.uv[5]}};
            all &= dx11z::hand_triangles::Candidate( uv, none );
        }
        check( all && dx11z::hand_triangles::Candidate( hand, none ) && dx11z::hand_triangles::Candidate( cut, cutEdge ), "corner prefilter keeps every table triangle and cut piece" );
        check( !dx11z::hand_triangles::Candidate( interior, none ), "corner prefilter turns the interior triangle away" );
    }
    std::printf( "RESULT %u/%u\n", passed, total );
    return passed == total ? 0 : 1;
}
