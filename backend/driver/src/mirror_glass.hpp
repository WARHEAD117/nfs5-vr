#pragma once

// Cockpit rear-view mirror glass: fits the glass plane through the matched glass vertices of a car
// (table in mirror_glass_table.hpp, VrMirrorGlassUV override) and returns the quad the consumer draws
// the desktop mirror on. Header only so the backend test can check it without the driver.

#include <algorithm>
#include <cmath>

namespace dx11z::mirror_glass
{
    struct Key { float u, v, s, t; };                                   // texture coordinate, place in the glass rectangle
    struct Model { const char * cars; float width, height; unsigned first, count; }; // width/height 0: unknown (override)
    struct Point { double p[3]; float s, t; };                          // matched vertex in source-camera space (x right, y up, z ahead)
    struct Plane { double o[3], a[3], b[3]; };                          // glass point (s, t) = o + s*a + t*b

    enum Reject { Accepted = 0, RejectFit, RejectSize, RejectShape, RejectPlace, RejectCount };

    inline void At( const Plane & g, double s, double t, double out[3] ) { for (int k = 0; k < 3; ++k) out[k] = g.o[k] + s * g.a[k] + t * g.b[k]; }

    // Least squares through n >= 3 points not on one line of the glass rectangle.
    inline bool Solve( const Point * p, unsigned n, Plane & g )
    {
        double m[3][3] = {}, r[3][3] = {};
        for (unsigned i = 0; i < n; ++i)
        {
            const double w[3] = {1.0, p[i].s, p[i].t};
            for (int j = 0; j < 3; ++j) { for (int k = 0; k < 3; ++k) m[j][k] += w[j] * w[k], r[j][k] += w[j] * p[i].p[k]; }
        }
        const double c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
        const double det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
        if (!(std::abs( det ) > 1e-6)) return false;
        const double inv[3][3] = {{c00 / det, (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / det, (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / det},
                                  {c01 / det, (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / det, (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / det},
                                  {c02 / det, (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / det, (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / det}};
        for (int k = 0; k < 3; ++k)
        {
            double x[3];
            for (int j = 0; j < 3; ++j) x[j] = inv[j][0] * r[0][k] + inv[j][1] * r[1][k] + inv[j][2] * r[2][k];
            g.o[k] = x[0]; g.a[k] = x[1]; g.b[k] = x[2];
        }
        return true;
    }

    // A glass whose vertices all share one texture coordinate (356 B Roadster at LOD 2): its plane is fitted
    // as z over x, y (the glass faces the camera), and its rectangle is the bounding box of the points along
    // the camera x axis in that plane; each point's (s, t) is set to its place in the box. The frame strips around
    // the glass share its coordinate, so a box larger than the table's glass (width, height > 0) is shrunk to it
    // about its centre.
    inline bool Box( Point * p, unsigned n, Plane & g, double width = 0, double height = 0 )
    {
        if (n < 3) return false;
        Point fit[32];
        for (unsigned i = 0; i < n && i < 32; ++i) fit[i] = {{p[i].p[0], p[i].p[1], p[i].p[2]}, float( p[i].p[0] ), float( p[i].p[1] )};
        Plane z;
        if (!Solve( fit, std::min( n, 32u ), z )) return false;
        double nrm[3] = {-z.a[2], -z.b[2], 1};
        const double ln = std::sqrt( nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2] );
        for (double & v : nrm) v /= ln;
        double es[3] = {1 - nrm[0] * nrm[0], -nrm[0] * nrm[1], -nrm[0] * nrm[2]};
        const double le = std::sqrt( es[0] * es[0] + es[1] * es[1] + es[2] * es[2] );
        for (double & v : es) v /= le;
        double et[3] = {nrm[1] * es[2] - nrm[2] * es[1], nrm[2] * es[0] - nrm[0] * es[2], nrm[0] * es[1] - nrm[1] * es[0]};
        if (et[1] > 0) for (double & v : et) v = -v; // t down
        double c[3] = {};
        for (unsigned i = 0; i < n; ++i) for (int k = 0; k < 3; ++k) c[k] += p[i].p[k] / n;
        double s0 = 1e30, s1 = -1e30, t0 = 1e30, t1 = -1e30;
        for (unsigned i = 0; i < n; ++i)
        {
            const double d[3] = {p[i].p[0] - c[0], p[i].p[1] - c[1], p[i].p[2] - c[2]};
            const double s = d[0] * es[0] + d[1] * es[1] + d[2] * es[2], t = d[0] * et[0] + d[1] * et[1] + d[2] * et[2];
            s0 = std::min( s0, s ); s1 = std::max( s1, s ); t0 = std::min( t0, t ); t1 = std::max( t1, t );
            p[i].s = float( s ); p[i].t = float( t );
        }
        if (!(s1 - s0 > 1e-3) || !(t1 - t0 > 1e-3)) return false;
        if (width > 0 && s1 - s0 > width) { const double m = 0.5 * (s0 + s1); s0 = m - 0.5 * width; s1 = m + 0.5 * width; }
        if (height > 0 && t1 - t0 > height) { const double m = 0.5 * (t0 + t1); t0 = m - 0.5 * height; t1 = m + 0.5 * height; }
        for (unsigned i = 0; i < n; ++i) p[i].s = float( (p[i].s - s0) / (s1 - s0) ), p[i].t = float( (p[i].t - t0) / (t1 - t0) );
        for (int k = 0; k < 3; ++k)
        {
            const double o = c[k] + s0 * es[k] + t0 * et[k];
            g.o[k] = o; g.a[k] = (s1 - s0) * es[k]; g.b[k] = (t1 - t0) * et[k];
        }
        return true;
    }

    // Plausibility of a solved glass (false matches: same coordinates on another face or car) and its
    // corners TL, TR, BL, BR by screen position (the texture is mirrored on some cars, so the table's
    // s/t say nothing about left/right). The quad is moved in front of every matched vertex (faceted
    // 993 glass) and pulled 0.5% toward the camera so the image wins the depth test on the glass.
    inline Reject Corners( const Model & model, const Point * p, unsigned n, const Plane & g, float corners[12] )
    {
        const auto dot = []( const double * x, const double * y ) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
        const double la = std::sqrt( dot( g.a, g.a ) ), lb = std::sqrt( dot( g.b, g.b ) );
        if (!(la > 1e-4) || !(lb > 1e-4) || !std::isfinite( la + lb )) return RejectFit;
        double nrm[3] = {g.a[1] * g.b[2] - g.a[2] * g.b[1], g.a[2] * g.b[0] - g.a[0] * g.b[2], g.a[0] * g.b[1] - g.a[1] * g.b[0]};
        const double ln = std::sqrt( dot( nrm, nrm ) );
        for (double & v : nrm) v /= ln;
        double c[3], q[3], worst = 0, front = 0;
        At( g, 0.5, 0.5, c );
        const double dc = std::sqrt( dot( c, c ) );
        if (dot( nrm, c ) > 0) for (double & v : nrm) v = -v; // toward the camera
        for (unsigned i = 0; i < n; ++i)
        {
            At( g, p[i].s, p[i].t, q );
            const double e[3] = {p[i].p[0] - q[0], p[i].p[1] - q[1], p[i].p[2] - q[2]};
            worst = std::max( worst, std::sqrt( dot( e, e ) ) ); front = std::max( front, dot( e, nrm ) );
        }
        if (worst > 0.1 * std::max( la, lb )) return RejectFit;
        if (model.width > 0 && model.height > 0)
        {
            if (la < model.width / 3 || la > model.width * 3 || lb < model.height / 3 || lb > model.height * 3) return RejectSize;
            const double aspect = (la / lb) / (double( model.width ) / model.height);
            if (aspect < 0.7 || aspect > 1.43) return RejectShape;
        }
        if (std::abs( dot( g.a, g.b ) ) > 0.25 * la * lb) return RejectShape;
        // In front, near (cockpit, not a car seen from the chase camera) and not seen edge-on.
        const double reach = model.width > 0 ? 12.0 * model.width : 2.0;
        if (!(c[2] > 0) || dc > reach || -dot( nrm, c ) < 0.15 * dc) return RejectPlace;
        double left[3], right[3], top[3], bottom[3];
        At( g, 0, 0.5, left ); At( g, 1, 0.5, right ); At( g, 0.5, 0, top ); At( g, 0.5, 1, bottom );
        const double sr = right[0] / right[2] > left[0] / left[2] ? 1 : 0, tb = -bottom[1] / bottom[2] > -top[1] / top[2] ? 1 : 0;
        const double st[4][2] = {{1 - sr, 1 - tb}, {sr, 1 - tb}, {1 - sr, tb}, {sr, tb}};
        for (int k = 0; k < 4; ++k)
        {
            At( g, st[k][0], st[k][1], q );
            if (!(q[2] > 0.01)) return RejectPlace;
            for (int j = 0; j < 3; ++j) corners[k * 3 + j] = float( (q[j] + front * nrm[j]) * 0.995 );
        }
        return Accepted;
    }
}
