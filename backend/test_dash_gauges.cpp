// Dashboard gauge placement (driver/src/dash_gauges.hpp) against the per-car table and the real cockpit
// data of every car (dash_gauges_fixture.hpp: every LOD 1 vertex of the car whose texture coordinate is a
// table key, by article). Each car's cockpit is seen from the driver's seat under several head poses,
// projected to the 640x480 TL screen and unprojected as the driver does; the matched model must place
// every gauge on the car's own dial (any body-style variant), never on another dial, also with the
// candidates of all articles in one batch, with only one article per batch and with a dial missing.
// Scaled, mirrored, distant and edge-on cockpits must be rejected; the HUD layout rectangle is checked.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "driver/src/dash_gauges_table.hpp"
#include "dash_gauges_fixture.hpp"
#include "driver/src/hud_layout.hpp"
#include "stereo/stereo_targets.hpp"
#include "hud_panels_layer.hpp"

using namespace dx11z::dash_gauges;
static unsigned passed = 0, total = 0;
static void check( bool ok, const char * what ) { ++total; if (ok) ++passed; else std::printf( "FAIL %s\n", what ); }
template <class T, unsigned N> constexpr unsigned count( const T ( & )[N] ) { return N; }

constexpr double fx = 231.386, fy = 231.386, cx = 320.01, cy = 240.01; // frame pinhole (640x480 logical)

struct Pose
{
    double eye[3], r[3][3], scale = 1, mirror = 1, ahead = 0;
    // Car (x toward the driver's left, y up, z rearward) to source camera (x right, y up, z ahead),
    // then the head's yaw/pitch/roll.
    void apply( const float in[3], double out[3] ) const
    {
        const double b[3] = {-(in[0] - eye[0]) * scale * mirror, (in[1] - eye[1]) * scale, -(in[2] - eye[2]) * scale + ahead};
        for (int i = 0; i < 3; ++i) out[i] = r[i][0] * b[0] + r[i][1] * b[1] + r[i][2] * b[2];
    }
    void direction( const float in[3], double out[3] ) const
    {
        const double b[3] = {-in[0] * scale * mirror, in[1] * scale, -in[2] * scale};
        for (int i = 0; i < 3; ++i) out[i] = r[i][0] * b[0] + r[i][1] * b[1] + r[i][2] * b[2];
    }
};

static Pose MakePose( const double eye[3], double yaw, double pitch, double roll )
{
    Pose p{};
    std::memcpy( p.eye, eye, sizeof( p.eye ) );
    const double cyw = std::cos( yaw ), syw = std::sin( yaw ), cp = std::cos( pitch ), sp = std::sin( pitch ), cr = std::cos( roll ), sr = std::sin( roll );
    const double Ry[3][3] = {{cyw, 0, -syw}, {0, 1, 0}, {syw, 0, cyw}}, Rx[3][3] = {{1, 0, 0}, {0, cp, sp}, {0, -sp, cp}}, Rz[3][3] = {{cr, sr, 0}, {-sr, cr, 0}, {0, 0, 1}};
    double t[3][3];
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) { t[i][j] = 0; for (int k = 0; k < 3; ++k) t[i][j] += Rx[i][k] * Ry[k][j]; }
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) { p.r[i][j] = 0; for (int k = 0; k < 3; ++k) p.r[i][j] += Rz[i][k] * t[k][j]; }
    return p;
}

// TL vertex as the game submits it (float pixels, rhw), then unprojected as the driver does.
static bool Project( const double c[3], double out[3] )
{
    if (!(c[2] > 0.01)) return false;
    const float x = float( cx + fx * c[0] / c[2] ), y = float( cy - fy * c[1] / c[2] ), rhw = float( 1.0 / c[2] );
    if (!(rhw > 0.2f) || x < -1 || y < -1 || x > 641 || y > 481) return false;
    const double z = 1.0 / rhw;
    out[0] = (x - cx) / fx * z; out[1] = (cy - y) / fy * z; out[2] = z;
    return true;
}

// Candidates per table key from the car's vertices (article filter: -1 all, else one article; skipGauge:
// leave out the vertices of that gauge's own dial).
static void Gather( const dash_fixture::Car & car, const Pose & pose, int article, std::vector<Candidates> & cand, unsigned skipKeysOf = ~0u )
{
    cand.assign( count( kKeys ), Candidates{} );
    for (unsigned i = car.firstVertex; i < car.firstVertex + car.vertices; ++i)
    {
        const auto & v = dash_fixture::kVertices[i];
        if (article >= 0 && v.article != unsigned( article )) continue;
        const float pos[3] = {v.x, v.y, v.z};
        double c[3], p[3];
        pose.apply( pos, c );
        if (!Project( c, p )) continue;
        for (unsigned k = 0; k < count( kKeys ); ++k)
        {
            if (std::abs( kKeys[k].u - v.u ) >= 0.0008f || std::abs( kKeys[k].v - v.v ) >= 0.0008f) continue;
            if (skipKeysOf != ~0u)
            {
                // Is this vertex on the car's own dial of the skipped gauge? (its squares contain it)
                bool own = false;
                for (unsigned q = car.firstSquare; q < car.firstSquare + car.squares; ++q)
                {
                    const auto & s = dash_fixture::kSquares[q];
                    if (s.gauge != skipKeysOf) continue;
                    const double d[3] = {v.x - s.centre[0], v.y - s.centre[1], v.z - s.centre[2]};
                    const double la2 = double( s.a[0] ) * s.a[0] + double( s.a[1] ) * s.a[1] + double( s.a[2] ) * s.a[2];
                    const double lb2 = double( s.b[0] ) * s.b[0] + double( s.b[1] ) * s.b[1] + double( s.b[2] ) * s.b[2];
                    const double ss = (d[0] * s.a[0] + d[1] * s.a[1] + d[2] * s.a[2]) / la2, tt = (d[0] * s.b[0] + d[1] * s.b[1] + d[2] * s.b[2]) / lb2;
                    own |= std::abs( ss ) < 0.6 && std::abs( tt ) < 0.6;
                }
                if (own) continue;
            }
            auto & c2 = cand[k];
            bool same = false;
            for (unsigned j = 0; j < c2.n; ++j) same |= std::abs( c2.p[j][0] - p[0] ) < 1e-9 && std::abs( c2.p[j][1] - p[1] ) < 1e-9 && std::abs( c2.p[j][2] - p[2] ) < 1e-9;
            if (!same && c2.n < MaxCand) { std::memcpy( c2.p[c2.n], p, sizeof( p ) ); ++c2.n; }
        }
    }
}

// Vertices of an article lying on one of the car's own dials of a gauge.
static unsigned OwnVertices( const dash_fixture::Car & car, unsigned article, unsigned gauge )
{
    unsigned n = 0;
    for (unsigned i = car.firstVertex; i < car.firstVertex + car.vertices; ++i)
    {
        const auto & v = dash_fixture::kVertices[i];
        if (v.article != article) continue;
        for (unsigned q = car.firstSquare; q < car.firstSquare + car.squares; ++q)
        {
            const auto & s = dash_fixture::kSquares[q];
            if (s.gauge != gauge) continue;
            const double d[3] = {v.x - s.centre[0], v.y - s.centre[1], v.z - s.centre[2]};
            const double la2 = double( s.a[0] ) * s.a[0] + double( s.a[1] ) * s.a[1] + double( s.a[2] ) * s.a[2];
            const double lb2 = double( s.b[0] ) * s.b[0] + double( s.b[1] ) * s.b[1] + double( s.b[2] ) * s.b[2];
            const double ss = (d[0] * s.a[0] + d[1] * s.a[1] + d[2] * s.a[2]) / la2, tt = (d[0] * s.b[0] + d[1] * s.b[1] + d[2] * s.b[2]) / lb2;
            const double off = std::abs( (d[0] * (double( s.a[1] ) * s.b[2] - double( s.a[2] ) * s.b[1]) + d[1] * (double( s.a[2] ) * s.b[0] - double( s.a[0] ) * s.b[2]) +
                                          d[2] * (double( s.a[0] ) * s.b[1] - double( s.a[1] ) * s.b[0])) / std::sqrt( la2 * lb2 ) );
            if (std::abs( ss ) < 0.6 && std::abs( tt ) < 0.6 && off < 0.01) { ++n; break; }
        }
    }
    return n;
}

// Does a placement lie on one of the car's own dials of that gauge (corners within 2 mm + 2 %)?
static bool OnOwnDial( const dash_fixture::Car & car, const Pose & pose, unsigned gauge, const Placement & place, float lift )
{
    for (unsigned q = car.firstSquare; q < car.firstSquare + car.squares; ++q)
    {
        const auto & s = dash_fixture::kSquares[q];
        if (s.gauge != gauge) continue;
        double a[3], b[3], o[3];
        pose.direction( s.a, a ); pose.direction( s.b, b ); pose.apply( s.centre, o );
        double n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        const double ln = std::sqrt( n[0] * n[0] + n[1] * n[1] + n[2] * n[2] ), size = std::sqrt( a[0] * a[0] + a[1] * a[1] + a[2] * a[2] );
        for (double & v : n) v /= ln;
        if (n[0] * o[0] + n[1] * o[1] + n[2] * o[2] > 0) for (double & v : n) v = -v;
        // A face with mirrored dial art (image right x down points forward, away from the driver) gets
        // the image unmirrored on screen: image left at the face's right.
        const bool mirrored = double( s.a[0] ) * s.b[1] - double( s.a[1] ) * s.b[0] < 0;
        double worst = 0;
        for (int k = 0; k < 4; ++k)
        {
            const double ss = (mirrored ? 1 - (k & 1) : (k & 1)) - 0.5, tt = (k >> 1) - 0.5;
            for (int j = 0; j < 3; ++j) { const double e = place.corners[k * 3 + j] - (o[j] + ss * a[j] + tt * b[j] + lift * n[j]); worst = std::max( worst, std::abs( e ) ); }
        }
        if (worst < 0.002 + 0.02 * size) return true;
    }
    return false;
}

int main()
{
    std::printf( "%u models, %u dials, %u keys, %u fixture cars\n", count( kModels ), count( kDials ), count( kKeys ), count( dash_fixture::kCars ) );
    // The quick-race 356: speedometer art u 0.0021..0.2479 v 0.6935..0.9393 (gam2), tachometer u 0.5021..0.7479 (gam1).
    check( kDials[0].gauge == Speedometer && std::abs( kKeys[kDials[0].first].u - 0.00208f ) < 1e-4f && std::abs( kKeys[kDials[0].first + 3].v - 0.93933f ) < 1e-4f &&
           kDials[1].gauge == Tachometer && std::abs( kKeys[kDials[1].first].u - 0.50208f ) < 1e-4f && std::abs( kDials[0].width - 0.1066f ) < 0.002f && std::abs( kDials[0].height - 0.1066f ) < 0.002f, "356 dial table" );
    for (const Dial & d : kDials)
        check( d.clip[0] >= 0 && d.clip[1] >= 0 && d.clip[2] <= 1 && d.clip[3] <= 1 && d.clip[2] - d.clip[0] > 0.8f && d.clip[3] - d.clip[1] > 0.8f && d.lift > 0.001f && d.lift < 0.02f, "dial clip and lift" );
    for (const Model & m : kModels) check( m.dials >= 1 && m.dials <= 2 && (m.dials == 1 || (m.dmin > 0.04f && m.dmax >= m.dmin && m.dmax < 0.3f)), "model rows" );

    char what[200];
    std::vector<Candidates> cand;
    unsigned long long rejects[RejectCount] = {};
    for (const auto & car : dash_fixture::kCars)
    {
        if (car.model < 0) { std::printf( "  %s: no model\n", car.name ); continue; }
        // Driver's eye: 0.6 m behind and 0.3 m above the dials' middle.
        double mid[3] = {};
        for (unsigned q = car.firstSquare; q < car.firstSquare + car.squares; ++q) for (int j = 0; j < 3; ++j) mid[j] += dash_fixture::kSquares[q].centre[j] / car.squares;
        const double eye[3] = {mid[0], mid[1] + 0.30, mid[2] + 0.60};
        // Positive pitch looks down.
        const Pose poses[] = {MakePose( eye, 0, 0.45, 0 ), MakePose( eye, 0.35, 0.3, 0.08 ), MakePose( eye, -0.3, 0.55, -0.15 ), MakePose( eye, 0.05, 0.6, 0.3 )};
        unsigned articles[64], na = 0;
        for (unsigned i = car.firstVertex; i < car.firstVertex + car.vertices; ++i)
        {
            bool seen = false;
            for (unsigned a = 0; a < na; ++a) seen |= articles[a] == dash_fixture::kVertices[i].article;
            if (!seen && na < 64) articles[na++] = dash_fixture::kVertices[i].article;
        }
        const Model & own = kModels[car.model];
        for (unsigned pi = 0; pi < count( poses ); ++pi)
        {
            const Pose & pose = poses[pi];
            Placement place[GaugeCount];
            bool found[GaugeCount];
            // Everything in one batch: the car's own model, both gauges on its own dials.
            Gather( car, pose, -1, cand );
            int m = FindBest( kModels, count( kModels ), kDials, kKeys, cand.data(), place, found, rejects );
            bool ok = m >= 0 && kModels[m].dials == own.dials;
            for (unsigned g = 0; g < GaugeCount && ok; ++g)
            {
                bool want = false;
                for (unsigned d = 0; d < own.dials; ++d) want |= kDials[own.firstDial + d].gauge == g;
                float lift = 0;
                for (unsigned d = 0; d < kModels[m].dials; ++d) if (kDials[kModels[m].firstDial + d].gauge == g) lift = kDials[kModels[m].firstDial + d].lift;
                ok = found[g] == want && (!want || OnOwnDial( car, pose, g, place[g], lift ));
            }
            std::snprintf( what, sizeof( what ), "%s pose %u: one batch -> %s on its own dials", car.name, pi, m >= 0 ? kModels[m].cars : "none" );
            check( ok, what );
            // The previous frame's model is kept while it is accepted (no alternation between twins).
            if (m >= 0)
                for (unsigned other = 0; other < count( kModels ); ++other)
                {
                    const int again = FindBest( kModels, count( kModels ), kDials, kKeys, cand.data(), place, found, nullptr, int( other ) );
                    bool fine = again == m || again == int( other );
                    for (unsigned g = 0; g < GaugeCount && fine && again >= 0; ++g)
                        if (found[g])
                        {
                            float lift = 0;
                            for (unsigned d = 0; d < kModels[again].dials; ++d) if (kDials[kModels[again].firstDial + d].gauge == g) lift = kDials[kModels[again].firstDial + d].lift;
                            fine &= OnOwnDial( car, pose, g, place[g], lift );
                        }
                    if (again == int( other ) && again != m) std::printf( "  %s pose %u: %s kept over %s\n", car.name, pi, kModels[other].cars, kModels[m].cars );
                    std::snprintf( what, sizeof( what ), "%s pose %u: preferring %s keeps an own-dial model", car.name, pi, kModels[other].cars );
                    check( fine, what );
                }
            // One article per batch: whatever is accepted lies on the car's own dials.
            for (unsigned a = 0; a < na; ++a)
            {
                Gather( car, pose, int( articles[a] ), cand );
                m = FindBest( kModels, count( kModels ), kDials, kKeys, cand.data(), place, found );
                ok = true;
                for (unsigned g = 0; g < GaugeCount && m >= 0; ++g)
                    if (found[g])
                    {
                        float lift = 0;
                        for (unsigned d = 0; d < kModels[m].dials; ++d) if (kDials[kModels[m].firstDial + d].gauge == g) lift = kDials[kModels[m].firstDial + d].lift;
                        ok &= OnOwnDial( car, pose, g, place[g], lift );
                    }
                std::snprintf( what, sizeof( what ), "%s pose %u article %u: %s, nothing on a foreign dial", car.name, pi, articles[a], m >= 0 ? kModels[m].cars : "none" );
                check( ok, what );
                // An article that holds every dial of the car (one body style's dash) is found on its own.
                bool complete = true;
                for (unsigned d = 0; d < own.dials; ++d) complete &= OwnVertices( car, articles[a], kDials[own.firstDial + d].gauge ) >= 3;
                if (complete)
                {
                    bool all = m >= 0;
                    for (unsigned d = 0; d < own.dials && all; ++d) all = found[kDials[own.firstDial + d].gauge];
                    std::snprintf( what, sizeof( what ), "%s pose %u article %u (a complete dash): found as %s", car.name, pi, articles[a], m >= 0 ? kModels[m].cars : "none" );
                    check( all, what );
                }
            }
            // A dial out of view (its vertices clipped away): no other car's dial may be taken for it.
            for (unsigned skip = 0; skip < GaugeCount; ++skip)
            {
                Gather( car, pose, -1, cand, skip );
                m = FindBest( kModels, count( kModels ), kDials, kKeys, cand.data(), place, found );
                ok = true;
                for (unsigned g = 0; g < GaugeCount && m >= 0; ++g)
                    if (found[g])
                    {
                        float lift = 0;
                        for (unsigned d = 0; d < kModels[m].dials; ++d) if (kDials[kModels[m].firstDial + d].gauge == g) lift = kDials[kModels[m].firstDial + d].lift;
                        ok &= OnOwnDial( car, pose, g, place[g], lift );
                    }
                std::snprintf( what, sizeof( what ), "%s pose %u without its %s: %s", car.name, pi, skip ? "tachometer" : "speedometer", m >= 0 ? kModels[m].cars : "none" );
                check( ok, what );
            }
        }
        // Wrong scale (the car 15 % larger), mirrored, a car ahead seen from the chase camera, edge-on.
        Placement place[GaugeCount];
        bool found[GaugeCount];
        Pose big = poses[0]; big.scale = 1.15;
        Pose mirrored = poses[0]; mirrored.mirror = -1;
        Pose distant = poses[0]; distant.ahead = 4.0;
        const double side[3] = {mid[0] - 1.0, mid[1], mid[2] + 0.05}; // level with the dials, 1 m to the right, looking left
        const Pose edge = MakePose( side, -1.52, 0, 0 );
        const Pose * bad[] = {&big, &mirrored, &distant, &edge};
        const char * names[] = {"15% larger", "mirrored", "4 m ahead", "edge-on"};
        for (unsigned b = 0; b < 4; ++b)
        {
            Gather( car, *bad[b], -1, cand );
            const int m = FindBest( kModels, count( kModels ), kDials, kKeys, cand.data(), place, found );
            std::snprintf( what, sizeof( what ), "%s %s: rejected (got %s)", car.name, names[b], m >= 0 ? kModels[m].cars : "none" );
            check( b == 0 ? m != car.model : m < 0, what ); // scaled: at least not as itself
        }
    }
    // The car's own needles: with the dials found, exactly the Needle1/Needle2 triangle of each found dial is left
    // out of the eye draws (at any needle angle, with the dial placement one frame old), every other needle
    // triangle (static needles of the small gauges, the other body style's needle) stays.
    {
        unsigned hidden = 0, kept = 0;
        for (const auto & car : dash_fixture::kCars)
        {
            if (car.model < 0 || !car.needles) continue;
            const Model & own = kModels[car.model];
            double mid[3] = {};
            for (unsigned q = car.firstSquare; q < car.firstSquare + car.squares; ++q) for (int j = 0; j < 3; ++j) mid[j] += dash_fixture::kSquares[q].centre[j] / car.squares;
            const double eye[3] = {mid[0], mid[1] + 0.30, mid[2] + 0.60};
            for (unsigned article = 0; article < 256; ++article)
            {
                bool complete = true, any = false;
                for (unsigned d = 0; d < own.dials; ++d) { const unsigned n = OwnVertices( car, article, kDials[own.firstDial + d].gauge ); complete &= n >= 3; any |= n > 0; }
                if (!any || !complete) continue;
                for (const double angle : {0.0, 1.2, 2.5, 4.0})
                    for (const double motion : {0.0, 0.009})
                    {
                        const Pose pose = MakePose( eye, 0.1, 0.45, 0.05 );
                        Gather( car, pose, int( article ), cand );
                        Placement place[GaugeCount];
                        bool found[GaugeCount];
                        const int m = FindBest( kModels, count( kModels ), kDials, kKeys, cand.data(), place, found );
                        if (m < 0) { check( false, "complete dash found for the needle test" ); continue; }
                        // Which of the car's squares each placement is (the body style of this article).
                        int square[GaugeCount] = {-1, -1};
                        for (unsigned g = 0; g < GaugeCount; ++g)
                            for (unsigned q = car.firstSquare; q < car.firstSquare + car.squares && found[g]; ++q)
                            {
                                const auto & sq = dash_fixture::kSquares[q];
                                double o[3];
                                pose.apply( sq.centre, o );
                                if (sq.gauge == g && std::sqrt( (o[0] - place[g].centre[0]) * (o[0] - place[g].centre[0]) + (o[1] - place[g].centre[1]) * (o[1] - place[g].centre[1]) +
                                                                (o[2] - place[g].centre[2]) * (o[2] - place[g].centre[2]) ) < 0.005) square[g] = int( q - car.firstSquare );
                            }
                        for (unsigned t = car.firstNeedle; t < car.firstNeedle + car.needles; ++t)
                        {
                            const auto & tri = dash_fixture::kNeedleTris[t];
                            // The needle turned about its dial's normal through the square centre (a static or
                            // foreign needle is turned about the first square: its shape and place still differ).
                            const auto & sq = dash_fixture::kSquares[car.firstSquare + (tri.square >= 0 ? unsigned( tri.square ) : 0)];
                            double nrm[3] = {double( sq.a[1] ) * sq.b[2] - double( sq.a[2] ) * sq.b[1], double( sq.a[2] ) * sq.b[0] - double( sq.a[0] ) * sq.b[2], double( sq.a[0] ) * sq.b[1] - double( sq.a[1] ) * sq.b[0]};
                            const double ln = std::sqrt( nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2] );
                            for (double & v : nrm) v /= ln;
                            const double turn = tri.square >= 0 ? angle : 0.0, cs = std::cos( turn ), sn = std::sin( turn );
                            float uv[3][2];
                            double p[3][3];
                            bool visible = true;
                            for (int k = 0; k < 3; ++k)
                            {
                                const double d[3] = {tri.p[k][0] - sq.centre[0], tri.p[k][1] - sq.centre[1], tri.p[k][2] - sq.centre[2]};
                                const double kd = nrm[0] * d[0] + nrm[1] * d[1] + nrm[2] * d[2];
                                const double cr[3] = {nrm[1] * d[2] - nrm[2] * d[1], nrm[2] * d[0] - nrm[0] * d[2], nrm[0] * d[1] - nrm[1] * d[0]};
                                float q[3];
                                for (int j = 0; j < 3; ++j) q[j] = float( sq.centre[j] + d[j] * cs + cr[j] * sn + nrm[j] * kd * (1 - cs) ); // Rodrigues
                                double c[3];
                                pose.apply( q, c );
                                visible &= Project( c, p[k] );
                                uv[k][0] = tri.u[k]; uv[k][1] = tri.v[k];
                            }
                            if (!visible) continue;
                            bool drop = false;
                            for (unsigned g = 0; g < GaugeCount; ++g)
                            {
                                if (!found[g]) continue;
                                double centre[3] = {place[g].centre[0] + motion, place[g].centre[1] - motion * 0.7, place[g].centre[2] + motion * 0.4};
                                for (const Needle & n : kNeedles)
                                    if (kDials[n.dial].gauge == g) // any car's needle of this gauge: twins (959/964) share dials, not needle coordinates
                                        drop |= NeedleTexture( n, uv ) && NeedlePlaced( n, p, centre );
                            }
                            const int gaugeOfTri = tri.square >= 0 ? int( dash_fixture::kSquares[car.firstSquare + unsigned( tri.square )].gauge ) : -1;
                            const bool want = tri.square >= 0 && gaugeOfTri >= 0 && square[gaugeOfTri] == tri.square;
                            hidden += drop; kept += !drop;
                            std::snprintf( what, sizeof( what ), "%s article %u needle %u (square %d) turned %.1f, placement %.0f mm old: %s", car.name, article, t - car.firstNeedle,
                                           tri.square, turn, motion * 1000, want ? "hidden" : "kept" );
                            check( drop == want, what );
                        }
                    }
            }
        }
        std::printf( "needle triangles hidden %u kept %u\n", hidden, kept );
        // A needle-textured triangle of another shape (a static needle) at the dial centre stays.
        const Needle & n0 = kNeedles[0];
        const float uv[3][2] = {{n0.u[0], n0.v[0]}, {n0.u[1], n0.v[1]}, {n0.u[2], n0.v[2]}};
        const double centre[3] = {0, 0, 0.6}, shortTri[3][3] = {{0.001, 0, 0.6}, {-0.003, 0, 0.6}, {0, 0.016, 0.6}};
        check( NeedleTexture( n0, uv ) && !NeedlePlaced( n0, shortTri, centre ), "a shorter needle with the same texture stays" );
        const float otherUv[3][2] = {{n0.u[0] + 0.01f, n0.v[0]}, {n0.u[1], n0.v[1]}, {n0.u[2], n0.v[2]}};
        check( !NeedleTexture( n0, otherUv ), "other texture coordinates are no needle" );
    }

    std::printf( "rejects over the own-pose runs:" );
    for (unsigned r = 1; r < RejectCount; ++r) std::printf( " %s %llu", RejectName( r ), rejects[r] );
    std::printf( "\n" );

    // HUD layout: Config 1 of FEData\Data\nfs5-1.hud on the 640x480 HUD screen: speedometer at
    // (0.6000, 0.6646) -> (384, 319), tachometer at (0.8000, 0.6396) -> (512, 307), both 128x128.
    HudLayout layout{{{384, 319}, {512, 307}}, {{128, 128}, {128, 128}}, {640, 480}};
    float r[4];
    check( HudRect( layout, Speedometer, 640, 480, r ) && r[0] == 384 && r[1] == 319 && r[2] == 128 && r[3] == 128, "HUD speedometer rectangle" );
    check( HudRect( layout, Tachometer, 640, 480, r ) && r[0] == 512 && r[1] == 307 && r[2] == 128 && r[3] == 128, "HUD tachometer rectangle" );
    check( HudRect( layout, Tachometer, 1280, 960, r ) && r[0] == 1024 && r[3] == 256, "HUD rectangle scaled to the TL screen" );
    HudLayout junk = layout; junk.size[0][0] = 0;
    check( !HudRect( junk, Speedometer, 640, 480, r ), "HUD rectangle without size refused" );
    junk = layout; junk.screen[0] = 0;
    check( !HudRect( junk, Tachometer, 640, 480, r ), "HUD rectangle without screen refused" );
    junk = layout; junk.position[1][0] = 100000;
    check( !HudRect( junk, Tachometer, 640, 480, r ), "HUD rectangle off screen refused" );
    const float a[4] = {384, 319, 128, 128}, b[4] = {385.5f, 318, 127, 129.5f}, c[4] = {380, 319, 128, 128};
    check( SameRect( a, b, 2.5f ) && !SameRect( a, c, 2.5f ), "HUD batch bounds against the rectangle" );

    // Whole HUD layout (hud_layout.hpp): Config 1 at 640x480 as the game holds it (positions truncated from the
    // record's fractions, sizes from the record) against the extents a TL dump of a race frame showed.
    {
        namespace hl = dx11z::hud_layout;
        hl::Layout l{{640, 480}, {{555, 444}, {391, 406}, {427, 33}, {0, 0}, {502, 1}, {0, 0}, {512, 307}, {384, 318}, {0, 358}, {125, 0}, {185, 0}},
                     {{85, 35}, {73, 35}, {73, 35}, {124, 100}, {138, 15}, {127, 105}, {128, 128}, {128, 128}, {120, 120}, {59, 85}, {240, 84}}};
        // The record bytes +0x94.. as in nfs5-1.hud "Config 1" give the same sizes.
        const int recordInts[] = {85, 35, 73, 35, 73, 35, 124, 100, 138, 15, 127, 105, 128, 128, 4, 74, 128, 128, 4, 74, 120, 120, 120, 27, 59, 85, 240, 84};
        std::uint8_t bytes[hl::SizeBytes]{};
        std::memcpy( bytes, recordInts, sizeof( recordInts ) );
        hl::Layout fromRecord = l;
        hl::SizesFrom( bytes, fromRecord );
        check( std::memcmp( fromRecord.size, l.size, sizeof( l.size ) ) == 0, "HUD element sizes from the layout record" );
        float rects[hl::PieceCount][4];
        const auto at = []( const float * r, float x0, float y0, float x1, float y1 ) { return std::abs( r[0] - x0 ) < 0.5f && std::abs( r[1] - y0 ) < 0.5f && std::abs( r[2] - x1 ) < 0.5f && std::abs( r[3] - y1 ) < 0.5f; };
        check( hl::PanelRects( l, 640, 480, rects ), "HUD pieces from the layout" );
        check( at( rects[hl::PieceMap], 0, 358, 120, 478 ), "map piece (drawn 0..120 x 358..478)" );
        check( at( rects[hl::PieceInfo], 427, 0, 640, 121 ), "time and positions piece (drawn 427..640 x 2..92, room for 8 rows)" );
        check( at( rects[hl::PieceGauges], 384, 307, 640, 446 ), "gauges piece (faces 384..512 x 318..446, 512..640 x 307..435)" );
        check( at( rects[hl::PieceGear], 555, 444, 640, 479 ), "gear piece (drawn 555..640 x 444..479)" );
        check( at( rects[hl::PieceDamage], 0, 0, 127, 105 ), "damage piece (drawn 0..127 x 0..105)" );
        check( at( rects[hl::PieceCenter], 106, 127, 534, 301 ), "centre messages piece: between the top boxes (positions to 121) and the tachometer (307)" );
        // An 800x600 game (record "Config 1" 800x600 of a .hud file the game saved): same pixel sizes on a larger screen.
        hl::Layout big = l;
        big.screen[0] = 800; big.screen[1] = 600;
        const float fx[hl::ElementCount][2] = {{0.894f, 0.942f}, {0.689f, 0.875f}, {0.734f, 0.055f}, {0, 0}, {0.827f, 0.002f}, {0, 0}, {0.840f, 0.712f}, {0.680f, 0.730f}, {0, 0.797f}, {0.156f, 0}, {0.350f, 0}};
        for (unsigned e = 0; e < hl::ElementCount; ++e) { big.position[e][0] = int( fx[e][0] * 800 ); big.position[e][1] = int( fx[e][1] * 600 ); }
        check( hl::PanelRects( big, 800, 600, rects ) && at( rects[hl::PieceMap], 0, 478, 120, 598 ) && std::abs( rects[hl::PieceInfo][0] - 587 ) < 0.5f &&
               std::abs( rects[hl::PieceGauges][2] - 800 ) < 0.5f, "800x600 layout: pieces where the game draws them" );
        check( hl::PanelRects( big, 1600, 1200, rects ) && at( rects[hl::PieceMap], 0, 956, 240, 1196 ), "HUD screen scaled to a larger TL screen" );
        hl::Layout bad = l; bad.size[hl::Map][0] = 0;
        check( !hl::PanelRects( bad, 640, 480, rects ), "layout with an empty element refused" );
        bad = l; bad.screen[0] = 0;
        check( !hl::PanelRects( bad, 640, 480, rects ), "layout without a screen refused" );
        bad = l; bad.position[hl::Time][0] = 100000;
        check( !hl::PanelRects( bad, 640, 480, rects ), "layout with an element off screen refused" );

        // Cockpit panels (hud_panels_layer.hpp): the layout replaces the fixed rectangles; a wider piece gets a wider
        // panel (same metres per HUD pixel) anchored on its screen side, the fixed ones come back when it is gone.
        nfs5_live::HudPanelLayer panels;
        const double rt[3]{1, 0, 0}, up[3]{0, 1, 0};
        double c[3], hw, hh;
        panels.place( nfs5_live::HudPanelLayer::Info, rt, up, c, hw, hh );
        const auto & info = panels.panels[nfs5_live::HudPanelLayer::Info];
        check( std::abs( hw - info.width / 2 ) < 1e-6 && std::abs( c[0] - info.center[0] ) < 1e-6, "fixed rectangles: the configured panel" );
        check( hl::PanelRects( l, 640, 480, rects ), "Config 1 pieces" );
        panels.setLayout( rects, true );
        panels.place( nfs5_live::HudPanelLayer::Info, rt, up, c, hw, hh );
        const float * ref = nfs5_live::HudPanelLayer::Rects[nfs5_live::HudPanelLayer::Info];
        const double scale = (rects[hl::PieceInfo][2] - rects[hl::PieceInfo][0]) / (ref[2] - ref[0]), refHh = info.width / 2 * (ref[3] - ref[1]) / (ref[2] - ref[0]);
        // Top-right piece: right and top edges stay where the configured panel had them.
        check( std::abs( hw - info.width / 2 * scale ) < 1e-6 && std::abs( (c[0] + hw) - (info.center[0] + info.width / 2) ) < 1e-6 && std::abs( (c[1] + hh) - (info.center[1] + refHh) ) < 1e-6,
               "wider time/positions piece: wider panel, right and top edges kept" );
        panels.place( nfs5_live::HudPanelLayer::Map, rt, up, c, hw, hh );
        const auto & map = panels.panels[nfs5_live::HudPanelLayer::Map];
        const float * mref = nfs5_live::HudPanelLayer::Rects[nfs5_live::HudPanelLayer::Map];
        const double mhh = map.width / 2 * (mref[3] - mref[1]) / (mref[2] - mref[0]);
        check( std::abs( (c[0] - hw) - (map.center[0] - map.width / 2) ) < 1e-6 && std::abs( (c[1] - hh) - (map.center[1] - mhh) ) < 1e-6, "bottom-left map piece: left and bottom edges kept" );
        panels.setLayout( nullptr, false );
        panels.place( nfs5_live::HudPanelLayer::Info, rt, up, c, hw, hh );
        check( std::abs( hw - info.width / 2 ) < 1e-6 && !panels.layoutValid, "layout gone: the fixed rectangles again" );
        float broken[hl::PieceCount][4];
        std::memcpy( broken, rects, sizeof( rects ) ); broken[2][2] = broken[2][0];
        panels.setLayout( broken, true );
        check( !panels.layoutValid, "an empty piece is refused" );
    }
    std::printf( "RESULT %u/%u\n", passed, total );
    return passed == total ? 0 : 1;
}
