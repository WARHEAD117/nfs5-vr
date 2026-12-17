#pragma once

// Cockpit driver's hands and arms: a TL triangle is one of them when the key of its three texture coordinates is in
// the table (tools/hand_table.py, from every car model). Header only so the backend test can check it.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <utility>
#include <vector>

#include "hand_table.hpp"

namespace dx11z::hand_triangles
{
    // lround( x * 4096 ) (half away from zero) without the C runtime call: this runs for thousands of cockpit triangles a frame.
    inline std::int32_t Quantise( float x )
    {
        const double t = double( x ) * 4096.0;
        if (!(std::abs( t ) < 2.0e9)) return std::int32_t( std::lround( t ) );
        const std::int32_t i = std::int32_t( t );   // truncated; t - i is exact
        const double f = t - double( i );
        return f >= 0.5 ? i + 1 : (f <= -0.5 ? i - 1 : i);
    }

    // FNV-1a of the three coordinates quantised to 1/4096, sorted (as hand_table.py's key()).
    inline std::uint64_t Key( const float uv[3][2] )
    {
        std::pair<std::int32_t, std::int32_t> q[3];
        for (int k = 0; k < 3; ++k) q[k] = {Quantise( uv[k][0] ), Quantise( uv[k][1] )};
        std::sort( q, q + 3 );
        std::uint64_t h = 0xCBF29CE484222325ull;
        for (const auto & p : q)
            for (const std::uint32_t x : {std::uint32_t( p.first ), std::uint32_t( p.second )})
                for (int b = 0; b < 4; ++b) { h ^= (x >> (8 * b)) & 0xFF; h *= 0x100000001B3ull; }
        return h;
    }

    inline bool Degenerate( const float uv[3][2] )
    {
        return (uv[0][0] == uv[1][0] && uv[0][1] == uv[1][1]) || (uv[0][0] == uv[2][0] && uv[0][1] == uv[2][1]) || (uv[1][0] == uv[2][0] && uv[1][1] == uv[2][1]);
    }

    // Whether a texture coordinate, quantised as in Key, is a corner of some table triangle. A triangle with a corner
    // that is not (and not cut at the screen edge) is neither a hand nor a piece of one: the cockpit's other
    // triangles (thousands per frame at the finest level) are turned away here without hashing them.
    // (The coordinates tile beyond 0..1, so a hashed bit table: a rare false "yes" only costs the full check.)
    inline bool Corner( float u, float v )
    {
        // 2^20 bits (128 KB, stays in cache): a few thousand corners fill ~1%, and a triangle needs all its corners in it.
        constexpr std::uint32_t Bits = 1u << 20;
        // (Its own rounding, the same for the table and the frame: equal coordinates land in the same slot.)
        const auto slot = []( float x, float y ) {
            const auto down = []( float f ) { const std::int32_t i = std::int32_t( f ); return std::uint32_t( float( i ) > f ? i - 1 : i ); };
            const std::uint32_t qu = down( x * 4096.0f + 0.5f ), qv = down( y * 4096.0f + 0.5f );
            return (qu * 73856093u ^ qv * 19349663u) & (Bits - 1);
        };
        static const std::vector<std::uint64_t> bits = [&] {
            std::vector<std::uint64_t> b( Bits / 64 );
            for (const auto & t : kTris)
                for (int k = 0; k < 3; ++k) { const std::uint32_t s = slot( t.uv[2 * k], t.uv[2 * k + 1] ); b[s >> 6] |= 1ull << (s & 63); }
            return b;
        }();
        const std::uint32_t s = slot( u, v );
        return (bits[s >> 6] >> (s & 63)) & 1;
    }

    // Find or FindClipped can only answer for this triangle (border: its vertices on the screen edge).
    inline bool Candidate( const float uv[3][2], const bool border[3] )
    {
        for (int k = 0; k < 3; ++k) if (!border[k] && !Corner( uv[k][0], uv[k][1] )) return false;
        return true;
    }

    // Index of the hand or arm triangle in kTris (kKeys order), or -1.
    inline int Find( const float uv[3][2] )
    {
        if (Degenerate( uv )) return -1;
        const std::uint64_t key = Key( uv );
        const auto it = std::lower_bound( std::begin( kKeys ), std::end( kKeys ), key );
        return it != std::end( kKeys ) && *it == key ? int( it - std::begin( kKeys ) ) : -1;
    }

    inline bool IsHand( const float uv[3][2] ) { return Find( uv ) >= 0; }

    // The arms without the hands (shoulder to wrist).
    inline bool IsArm( const float uv[3][2] ) { const int i = Find( uv ); return i >= 0 && kTris[i].arm; }

    // A piece the game cut from a hand or arm triangle at its screen edge (border: the vertices on that edge). The cut
    // vertices' coordinates are interpolated, so no key matches: the piece is one when one table triangle holds all
    // three coordinates and its uncut vertices are that triangle's own. Its index in kTris, or -1.
    inline int FindClipped( const float uv[3][2], const bool border[3] )
    {
        if (!border[0] && !border[1] && !border[2]) return -1;
        constexpr int Cells = 32;
        static const std::vector<std::vector<std::uint16_t>> grid = [] {
            std::vector<std::vector<std::uint16_t>> g( Cells * Cells );
            for (std::size_t i = 0; i < std::size( kTris ); ++i)
            {
                const float * t = kTris[i].uv;
                const auto cell = []( float x ) { return std::clamp( int( std::floor( x * Cells ) ), 0, Cells - 1 ); };
                const int u0 = cell( std::min( {t[0], t[2], t[4]} ) ), u1 = cell( std::max( {t[0], t[2], t[4]} ) );
                const int v0 = cell( std::min( {t[1], t[3], t[5]} ) ), v1 = cell( std::max( {t[1], t[3], t[5]} ) );
                for (int v = v0; v <= v1; ++v) for (int u = u0; u <= u1; ++u) g[v * Cells + u].push_back( std::uint16_t( i ) );
            }
            return g;
        }();
        static const std::vector<std::array<std::int32_t, 6>> corners = [] {   // the table's corners, quantised once
            std::vector<std::array<std::int32_t, 6>> c( std::size( kTris ) );
            for (std::size_t i = 0; i < c.size(); ++i) for (int k = 0; k < 6; ++k) c[i][k] = Quantise( kTris[i].uv[k] );
            return c;
        }();
        std::int32_t q[3][2];
        for (int k = 0; k < 3; ++k) { q[k][0] = Quantise( uv[k][0] ); q[k][1] = Quantise( uv[k][1] ); }
        const float cu = (uv[0][0] + uv[1][0] + uv[2][0]) / 3, cv = (uv[0][1] + uv[1][1] + uv[2][1]) / 3;
        const int cell = std::clamp( int( std::floor( cv * Cells ) ), 0, Cells - 1 ) * Cells + std::clamp( int( std::floor( cu * Cells ) ), 0, Cells - 1 );
        for (const std::uint16_t i : grid[cell])
        {
            const float * p = kTris[i].uv;
            const auto & c = corners[i];
            bool all = true;
            for (int k = 0; k < 3 && all; ++k)   // the uncut vertices first: plain integer compares
                if (!border[k]) all = (q[k][0] == c[0] && q[k][1] == c[1]) || (q[k][0] == c[2] && q[k][1] == c[3]) || (q[k][0] == c[4] && q[k][1] == c[5]);
            if (!all) continue;
            const double area = (double( p[2] ) - p[0]) * (double( p[5] ) - p[1]) - (double( p[3] ) - p[1]) * (double( p[4] ) - p[0]);
            if (std::abs( area ) < 1e-12) continue;
            for (int k = 0; k < 3 && all; ++k)
            {
                if (!border[k]) continue;
                // Inside with a margin of 2e-4 texture units from each edge.
                for (int e = 0; e < 3 && all; ++e)
                {
                    const double ax = p[2 * e], ay = p[2 * e + 1], bx = p[2 * ((e + 1) % 3)], by = p[2 * ((e + 1) % 3) + 1];
                    const double side = ((bx - ax) * (uv[k][1] - ay) - (by - ay) * (uv[k][0] - ax)) * (area > 0 ? 1 : -1);
                    all = side >= -2e-4 * std::hypot( bx - ax, by - ay );
                }
            }
            if (all) return int( i );
        }
        return -1;
    }

    inline bool IsClipped( const float uv[3][2], const bool border[3], bool armOnly )
    {
        const int i = FindClipped( uv, border );
        return i >= 0 && (!armOnly || kTris[i].arm);
    }
}
