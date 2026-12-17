#pragma once

// Dashboard gauges: finds the speedometer and tachometer dial faces of the car's cockpit in a TL batch by
// their texture coordinates (table in dash_gauges_table.hpp, tools/dash_gauges_table.py) and returns the
// square on each dial that the game's 2D HUD gauge (its art and animated needle) is drawn onto. Header
// only so the backend test can check it without the driver.
//
// A dial face vertex is matched by its (u, v); its place (s, t) in the dial square is known from the
// table, so a plane o + s*a + t*b through the matched vertices (unprojected to source-camera space: x
// right, y up, z ahead) gives the square. A dial is accepted when the fit is tight, the square has the
// table's size (+-6 % per side, measured sizes equal the car model's metres), has right angles, unmirrored on screen
// (unless the table allows a mirrored dial)
// (texture right/down reads right/down) and in front of the camera; a model (car) is accepted when all
// its dials are and their centres are the table's distance apart. Texture coordinates that occur on
// several places of a batch (the 996 speedometer art is also on two smaller dials) keep up to MaxCand
// candidates; every combination is tried and the one closest to the table's size wins.

#include "mirror_glass.hpp"
#include <algorithm>
#include <cmath>

namespace dx11z::dash_gauges
{
    using mirror_glass::Plane;
    using mirror_glass::Point;

    enum Gauge : unsigned { Speedometer = 0, Tachometer = 1, GaugeCount = 2 };

    struct Key { float u, v, s, t; };          // texture coordinate of a dial face vertex, its place in the dial square
    // metres; clip: s0, t0, s1, t1 of the square on the face; mirrored: some body style maps the dial art
    // mirrored (356 B / cop 356 alternate dash), then either orientation is accepted and the HUD image is
    // drawn unmirrored on screen.
    struct Dial { unsigned gauge; float width, height, lift; float clip[4]; unsigned first, count, mirrored; };
    struct Model { const char * cars; float dmin, dmax; unsigned firstDial, dials; };

    enum Reject { Accepted = 0, RejectPartial, RejectFit, RejectSize, RejectShape, RejectMirrored, RejectPlace, RejectPair, RejectCount };
    inline const char * RejectName( unsigned r )
    {
        static const char * names[] = {"accepted", "partial", "fit", "size", "shape", "mirrored", "place", "pair"};
        return r < RejectCount ? names[r] : "?";
    }

    constexpr double SizeTolerance = 0.06;
    constexpr unsigned MaxCand = 4;
    struct Candidates { unsigned n = 0; double p[MaxCand][3]; };

    // Square on a dial: corners (s, t) = (0,0), (1,0), (0,1), (1,1) of the dial image (TL, TR, BL, BR in
    // the image, not by screen position), lifted toward the camera in front of the 3D needle; centre
    // before the lift; clip: the part of the image on the face (s0, t0, s1, t1); error = size mismatch,
    // for choosing among candidates.
    struct Placement { float corners[12], clip[4]; double centre[3]; double error; };

    inline double Dot( const double * x, const double * y ) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; }

    inline Reject Check( const Dial & dial, const Point * p, unsigned n, const Plane & g, Placement & out )
    {
        const double la = std::sqrt( Dot( g.a, g.a ) ), lb = std::sqrt( Dot( g.b, g.b ) );
        if (!(la > 1e-4) || !(lb > 1e-4) || !std::isfinite( la + lb )) return RejectFit;
        double nrm[3] = {g.a[1] * g.b[2] - g.a[2] * g.b[1], g.a[2] * g.b[0] - g.a[0] * g.b[2], g.a[0] * g.b[1] - g.a[1] * g.b[0]};
        const double ln = std::sqrt( Dot( nrm, nrm ) );
        if (!(ln > 0)) return RejectFit;
        for (double & v : nrm) v /= ln;
        double worst = 0, q[3];
        for (unsigned i = 0; i < n; ++i)
        {
            mirror_glass::At( g, p[i].s, p[i].t, q );
            const double e[3] = {p[i].p[0] - q[0], p[i].p[1] - q[1], p[i].p[2] - q[2]};
            worst = std::max( worst, std::sqrt( Dot( e, e ) ) );
        }
        if (worst > std::max( 0.002, 0.04 * double( std::max( dial.width, dial.height ) ) )) return RejectFit;
        const double ea = la / dial.width - 1, eb = lb / dial.height - 1;
        if (std::abs( ea ) > SizeTolerance || std::abs( eb ) > SizeTolerance) return RejectSize;
        if (std::abs( Dot( g.a, g.b ) ) > 0.08 * la * lb) return RejectShape;
        double c[3];
        mirror_glass::At( g, 0.5, 0.5, c );
        const double dc = std::sqrt( Dot( c, c ) );
        // Image right x image down points toward the camera on an unmirrored face (a = +x, b = -y on screen).
        const bool mirrored = Dot( nrm, c ) > 0;
        if (mirrored && !dial.mirrored) return RejectMirrored;
        if (mirrored) for (double & v : nrm) v = -v; // toward the camera
        // In front, within the cockpit (not a car seen from the chase camera), not seen edge-on.
        if (!(c[2] > 0.05) || dc > 1.5 || -Dot( nrm, c ) < 0.1 * dc) return RejectPlace;
        for (int k = 0; k < 4; ++k)
        {
            mirror_glass::At( g, mirrored ? 1 - (k & 1) : (k & 1), k >> 1, q ); // a mirrored face: image left at face right
            if (!(q[2] > 0.01)) return RejectPlace;
            for (int j = 0; j < 3; ++j) out.corners[k * 3 + j] = float( q[j] + dial.lift * nrm[j] );
        }
        for (int j = 0; j < 3; ++j) out.centre[j] = c[j];
        out.clip[0] = mirrored ? 1 - dial.clip[2] : dial.clip[0]; out.clip[1] = dial.clip[1];
        out.clip[2] = mirrored ? 1 - dial.clip[0] : dial.clip[2]; out.clip[3] = dial.clip[3];
        out.error = std::abs( ea ) + std::abs( eb );
        return Accepted;
    }

    // Best placement of a dial from the candidates of its keys (cand indexed like keys).
    inline Reject Find( const Dial & dial, const Key * keys, const Candidates * cand, Placement & out )
    {
        unsigned use[16], n = 0;
        for (unsigned k = dial.first; k < dial.first + dial.count && n < 16; ++k)
            if (cand[k].n) use[n++] = k;
        if (n < 3 || n * 4 < dial.count * 3) return RejectPartial;
        unsigned combos = 1;
        for (unsigned i = 0; i < n; ++i) combos *= cand[use[i]].n;
        Reject best = RejectPartial;
        out.error = 1e30;
        Point pts[16];
        for (unsigned combo = 0; combo < combos; ++combo)
        {
            unsigned rest = combo;
            for (unsigned i = 0; i < n; ++i)
            {
                const auto & c = cand[use[i]];
                const unsigned pick = rest % c.n;
                rest /= c.n;
                for (int j = 0; j < 3; ++j) pts[i].p[j] = c.p[pick][j];
                pts[i].s = keys[use[i]].s; pts[i].t = keys[use[i]].t;
            }
            Plane g;
            Placement trial;
            const Reject r = mirror_glass::Solve( pts, n, g ) ? Check( dial, pts, n, g, trial ) : RejectFit;
            if (r == Accepted) { if (trial.error < out.error) { out = trial; best = Accepted; } }
            else if (best != Accepted && (best == RejectPartial || r > best)) best = r; // report the furthest a combination got
        }
        return best;
    }

    // All dials of a model (placements in dial order) and their centres' distance.
    inline Reject FindModel( const Model & model, const Dial * dials, const Key * keys, const Candidates * cand, Placement * out, double & error )
    {
        error = 0;
        for (unsigned d = 0; d < model.dials; ++d)
        {
            const Reject r = Find( dials[model.firstDial + d], keys, cand, out[d] );
            if (r != Accepted) return r;
            error += out[d].error;
        }
        if (model.dials == 2)
        {
            const double e[3] = {out[0].centre[0] - out[1].centre[0], out[0].centre[1] - out[1].centre[1], out[0].centre[2] - out[1].centre[2]};
            const double dist = std::sqrt( Dot( e, e ) );
            if (dist < model.dmin * 0.94 || dist > model.dmax * 1.06) return RejectPair;
        }
        return Accepted;
    }

    // The model of this batch: the accepted model with the smallest size mismatch; its placements by
    // gauge. rejects counts, per model that had candidates for a dial, why it was not accepted. The
    // previously accepted model (prefer) wins ties, so cars with the same dial coordinates and sizes
    // (959/964, 356 A/B) do not alternate between frames.
    inline int FindBest( const Model * models, unsigned modelCount, const Dial * dials, const Key * keys, const Candidates * cand,
                         Placement out[GaugeCount], bool found[GaugeCount], unsigned long long * rejects = nullptr, int prefer = -1 )
    {
        int best = -1;
        double bestError = 1e30;
        found[0] = found[1] = false;
        for (unsigned m = 0; m < modelCount; ++m)
        {
            const Model & model = models[m];
            bool any = false;
            for (unsigned d = 0; d < model.dials && !any; ++d)
            {
                const Dial & dial = dials[model.firstDial + d];
                unsigned n = 0;
                for (unsigned k = dial.first; k < dial.first + dial.count; ++k) n += cand[k].n ? 1 : 0;
                any = n >= 3;
            }
            if (!any) continue;
            Placement place[2];
            double error = 0;
            const Reject r = FindModel( model, dials, keys, cand, place, error );
            if (r != Accepted) { if (rejects) ++rejects[r]; continue; }
            if (int( m ) == prefer) error = error * 0.5 - 1e-3;
            if (error < bestError)
            {
                bestError = error; best = int( m );
                found[0] = found[1] = false;
                for (unsigned d = 0; d < model.dials; ++d) { const unsigned g = dials[model.firstDial + d].gauge; out[g] = place[d]; found[g] = true; }
            }
        }
        return best;
    }

    // The car's own 3D needle of a dial (kNeedles, from the Needle1/Needle2 articles): one triangle with these
    // texture coordinates (any vertex order) and edge lengths (metres, sorted), turning about its short edge,
    // which sits at the needle pivot = the dial square's centre (<= 13 mm off it on every car). While the HUD
    // gauge covers the dial the triangle is left out of the eye draws. Other needle triangles with the same
    // texture coordinates (static needles of the small gauges, the other dial's needle) are told apart by
    // their edge lengths or by their pivot: the nearest other needle pivot is >= 59 mm away (the 356 body-style
    // variants: 34 mm, never drawn together), so NeedleReach (from the unlifted square centre, which is up to
    // ~21 mm from the short edge on the 993) leaves room for about a frame of head motion.
    struct Needle { unsigned dial; float u[3], v[3], len[3]; };
    constexpr double NeedleReach = 0.030;

    inline bool NeedleTexture( const Needle & n, const float uv[3][2] )
    {
        bool used[3] = {};
        for (int i = 0; i < 3; ++i)
        {
            int hit = -1;
            for (int j = 0; j < 3 && hit < 0; ++j)
                if (!used[j] && std::abs( n.u[i] - uv[j][0] ) < 0.0008f && std::abs( n.v[i] - uv[j][1] ) < 0.0008f) hit = j;
            if (hit < 0) return false;
            used[hit] = true;
        }
        return true;
    }

    // Shape and place of a triangle (source-camera positions) whose texture matched: the needle of the dial
    // whose square centre is centre.
    inline bool NeedlePlaced( const Needle & n, const double p[3][3], const double centre[3], double reach = NeedleReach )
    {
        double len[3], mid[3][3];
        for (int i = 0; i < 3; ++i)
        {
            const double * a = p[i], * b = p[(i + 1) % 3];
            len[i] = std::sqrt( (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]) );
            for (int k = 0; k < 3; ++k) mid[i][k] = 0.5 * (a[k] + b[k]);
        }
        const int shortest = len[0] <= len[1] && len[0] <= len[2] ? 0 : len[1] <= len[2] ? 1 : 2;
        double sorted[3] = {len[0], len[1], len[2]};
        std::sort( sorted, sorted + 3 );
        for (int i = 0; i < 3; ++i)
            if (std::abs( sorted[i] - n.len[i] ) > 0.0005 + 0.06 * n.len[i]) return false;
        const double e[3] = {mid[shortest][0] - centre[0], mid[shortest][1] - centre[1], mid[shortest][2] - centre[2]};
        return std::sqrt( Dot( e, e ) ) <= reach;
    }

    // The game's HUD gauges (nfs5.exe, HSpeedometer ctor 0x42E710 / HTach ctor 0x42F3A0 on the HGauge
    // base 0x4212A0): each draws a 128x128 image (DashHud speedK/speedM/tach.fsh, 'N' night sets) at its
    // position, a circle backdrop (circletach.fsh) under it, the needle quad rotated about the image centre
    // (HGauge::SetPosition 0x421770: centre = position + size/2) and a centre cap. Position and size:
    //   speedometer position int[2] at 0x60C860 (getter 0x420BE0), size = layout +0xD4/+0xD8 (0x420920)
    //   tachometer  position int[2] at 0x60C858 (getter 0x420BD0), size = layout +0xC4/+0xC8 (0x420900)
    //   layout record = (*(int**)0x60C818)[*(int*)0x60C95C] (FEData\Data\nfs5-1.hud "Config n", 480 bytes;
    //   positions are +0x1B8.. fractions of the HUD screen size int 0x60C900 x 0x60C81C, 0x41FB40).
    struct HudLayout { int position[GaugeCount][2], size[GaugeCount][2], screen[2]; };
    constexpr unsigned HudSpeedometerPosition = 0x60C860, HudTachometerPosition = 0x60C858, HudLayoutTable = 0x60C818, HudLayoutIndex = 0x60C95C,
                       HudScreenWidth = 0x60C900, HudScreenHeight = 0x60C81C, HudSpeedometerSize = 0xD4, HudTachometerSize = 0xC4;

    // Rectangle (x, y, w, h) of a HUD gauge on the TL logical screen (tlWidth x tlHeight); false when
    // the layout is not plausible (not in a race, garbage).
    inline bool HudRect( const HudLayout & layout, unsigned gauge, float tlWidth, float tlHeight, float out[4] )
    {
        const int * p = layout.position[gauge], * s = layout.size[gauge];
        if (layout.screen[0] < 160 || layout.screen[1] < 120 || layout.screen[0] > 8192 || layout.screen[1] > 8192) return false;
        if (s[0] < 16 || s[1] < 16 || s[0] > layout.screen[0] / 2 || s[1] > layout.screen[1] / 2) return false;
        if (p[0] < -s[0] / 2 || p[1] < -s[1] / 2 || p[0] + s[0] / 2 > layout.screen[0] || p[1] + s[1] / 2 > layout.screen[1]) return false;
        const float kx = tlWidth / float( layout.screen[0] ), ky = tlHeight / float( layout.screen[1] );
        out[0] = float( p[0] ) * kx; out[1] = float( p[1] ) * ky; out[2] = float( s[0] ) * kx; out[3] = float( s[1] ) * ky;
        return true;
    }

    // A HUD batch whose screen bounds are the gauge rectangle (+-tol) is the gauge's image or backdrop.
    inline bool SameRect( const float a[4], const float b[4], float tol )
    {
        return std::abs( a[0] - b[0] ) <= tol && std::abs( a[1] - b[1] ) <= tol && std::abs( a[0] + a[2] - b[0] - b[2] ) <= tol && std::abs( a[1] + a[3] - b[1] - b[3] ) <= tol;
    }
}
