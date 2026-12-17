#pragma once

// The game's 2D HUD layout (nfs5.exe), read live by the driver so HUD pieces can be cut out where the
// game actually draws them. Header only so the backend test can check it without the driver.
//
// Layout records: per profile SaveData\<profile>1.hud (480-byte records named "Config 1".."Config 4")
// and <profile>2.hud (0x68-byte records, +0x28/+0x2C = the screen width/height the record is for);
// missing files fall back to SaveData\XXhud1XX.hud / XXhud2XX.hud (FEData\Data\nfs5-1/2.hud are the
// install defaults). Loader 0x41F7A0 picks the record whose screen size equals the game's resolution
// and whose name is "Config n" for the SCREENLAYOUT option (0x657DB8, Display > Screen layout); a
// resolution without a record gets one derived from the 640x480 one (0x41EBF0). The chosen index is
// *(int*)0x60C95C into the record vector *(int**)0x60C818 (0x60C904: the 0x68-byte records).
// 0x41FB40 turns the record's position fractions (+0x188.., float pairs) into pixel positions on the
// HUD screen (int 0x60C900 x 0x60C81C, the game resolution): int pairs at 0x60C828.. (11 elements,
// below); sizes are pixel int pairs in the record and do not scale with the resolution, so the same HUD
// covers a smaller part of an 800x600 screen than of a 640x480 one. The in-game HUD editor moves
// elements through setters (0x420660..) and 0x41FED0 writes them back into the record (saved with
// the profile).
//
//   element         class            position   size (record)          Config 1 at 640x480
//   Gear            HGear            0x60C828   +0x94  85x35           555,444
//   Speed (digital) HSpeed           0x60C830   +0x9C  73x35           391,406 (in the speedometer)
//   Time            HTime            0x60C838   +0xA4  73x35           427,33  (drawn 427..500 x 2..64: y +-h)
//   TextDamage      HTextDamage      0x60C840   +0xAC  124x100         0,0
//   Positions       HPosition        0x60C848   +0xB4  138 wide, +0xB8 15 per row   502,1 (5 cars: drawn to y 92)
//   GraphicDamage   HGraphicDamage   0x60C850   +0xBC  127x105         0,0
//   Tachometer      HTach            0x60C858   +0xC4  128x128         512,307
//   Speedometer     HSpeedometer     0x60C860   +0xD4  128x128         384,319
//   Map             HTrackMap        0x60C868   +0xE4  120x120         0,358
//   Leader          HLeader          0x60C870   +0xF4  59x85           125,0
//   Rearview        HRearview        0x60C878   +0xFC  240x84          185,0  (the mirror inset)
// Centre messages (countdown, wrong way, results) have no layout entry: they are centred on screen.
// Drawn extents above were read from a TL dump of a 640x480 race frame (Config 1): map 0..120 x 358..478,
// time 427..500 x 2..64, positions 502..640 x 1..92, damage 0..127 x 0..105, gear 555..640 x 444..479,
// speedometer face 384..512 x 318..446 (position 318: the fraction is truncated), tachometer 512..640 x 307..435.

#include <algorithm>
#include <cstdint>

namespace dx11z::hud_layout
{
    enum Element : unsigned { Gear, Speed, Time, TextDamage, Positions, GraphicDamage, Tachometer, Speedometer, Map, Leader, Rearview, ElementCount };

    constexpr std::uint32_t PositionTable = 0x60C828;                 // int[ElementCount][2], pixels on the HUD screen
    constexpr std::uint32_t ScreenWidth = 0x60C900, ScreenHeight = 0x60C81C, RecordTable = 0x60C818, RecordIndex = 0x60C95C;
    constexpr std::uint32_t SizeFirst = 0x94, SizeBytes = 0x100 + 8 - 0x94; // record bytes holding every element size
    constexpr std::uint32_t SizeOffset[ElementCount] = {0x94, 0x9C, 0xA4, 0xAC, 0xB4, 0xBC, 0xC4, 0xD4, 0xE4, 0xF4, 0xFC};
    constexpr unsigned PositionRows = 8;                               // HPosition: rows drawn at most (row height = its size's y)

    struct Layout { int screen[2]; int position[ElementCount][2]; int size[ElementCount][2]; };

    // Size of an element from the record bytes SizeFirst.. (as read in one copy).
    inline void SizesFrom( const std::uint8_t * bytes, Layout & out )
    {
        for (unsigned e = 0; e < ElementCount; ++e)
            for (unsigned k = 0; k < 2; ++k)
            {
                std::int32_t v = 0;
                for (unsigned b = 0; b < 4; ++b) v |= std::int32_t( std::uint32_t( bytes[SizeOffset[e] - SizeFirst + k * 4 + b] ) << (8 * b) );
                out.size[e][k] = v;
            }
    }

    inline bool Plausible( const Layout & l )
    {
        if (l.screen[0] < 160 || l.screen[1] < 120 || l.screen[0] > 8192 || l.screen[1] > 8192) return false;
        for (unsigned e = 0; e < ElementCount; ++e)
        {
            const int * p = l.position[e], * s = l.size[e];
            if (s[0] < 1 || s[1] < 1 || s[0] > l.screen[0] || s[1] > l.screen[1]) return false;
            if (p[0] < -s[0] || p[1] < -s[1] || p[0] > l.screen[0] || p[1] > l.screen[1]) return false;
        }
        return true;
    }

    // Pieces of the HUD for the cockpit panels (HudPanelLayer order: Map, Info, Gauges, Gear, Center,
    // Damage), x0, y0, x1, y1 on the TL logical screen (tlWidth x tlHeight), clamped to it.
    enum Piece : unsigned { PieceMap, PieceInfo, PieceGauges, PieceGear, PieceCenter, PieceDamage, PieceCount };

    inline bool PanelRects( const Layout & l, float tlWidth, float tlHeight, float out[PieceCount][4] )
    {
        if (!Plausible( l ) || !(tlWidth > 0) || !(tlHeight > 0)) return false;
        const float kx = tlWidth / float( l.screen[0] ), ky = tlHeight / float( l.screen[1] );
        const auto box = [&]( unsigned e, float w, float h, float r[4] ) { r[0] = float( l.position[e][0] ); r[1] = float( l.position[e][1] ); r[2] = r[0] + w; r[3] = r[1] + h; };
        const auto grow = []( float r[4], const float o[4] ) { r[0] = std::min( r[0], o[0] ); r[1] = std::min( r[1], o[1] ); r[2] = std::max( r[2], o[2] ); r[3] = std::max( r[3], o[3] ); };
        float r[PieceCount][4], o[4];
        const auto size = [&]( unsigned e, unsigned k ) { return float( l.size[e][k] ); };
        box( Map, size( Map, 0 ), size( Map, 1 ), r[PieceMap] );
        box( Time, size( Time, 0 ), 2 * size( Time, 1 ), r[PieceInfo] );                       // lap and record lines above and below its
        r[PieceInfo][1] -= size( Time, 1 ); r[PieceInfo][3] -= size( Time, 1 );                  // position: pos.y - h .. pos.y + h
        box( Positions, size( Positions, 0 ), PositionRows * size( Positions, 1 ), o ); grow( r[PieceInfo], o );
        box( Speedometer, size( Speedometer, 0 ), size( Speedometer, 1 ), r[PieceGauges] );
        box( Tachometer, size( Tachometer, 0 ), size( Tachometer, 1 ), o ); grow( r[PieceGauges], o );
        box( Speed, size( Speed, 0 ), size( Speed, 1 ), o ); grow( r[PieceGauges], o );
        box( Gear, size( Gear, 0 ), size( Gear, 1 ), r[PieceGear] );
        const float W = float( l.screen[0] ), H = float( l.screen[1] );
        box( TextDamage, size( TextDamage, 0 ), size( TextDamage, 1 ), r[PieceDamage] );
        box( GraphicDamage, size( GraphicDamage, 0 ), size( GraphicDamage, 1 ), o ); grow( r[PieceDamage], o );
        // Centre messages (countdown, wrong way): the band between the top and bottom elements. A fixed band
        // clipped corners of the damage and time boxes, which floated as dark patches in open cars.
        {
            float top = H * 90 / 480, bottom = H * 338 / 480, e[4];
            for (const float * t : {r[PieceDamage], r[PieceInfo]}) if (t[1] < H / 3) top = std::max( top, t[3] + 6 );
            for (unsigned el : {Leader, Rearview}) { box( el, size( el, 0 ), size( el, 1 ), e ); if (e[1] < H / 3 && e[3] < H / 2) top = std::max( top, e[3] + 6 ); }
            for (const float * t : {r[PieceMap], r[PieceGauges], r[PieceGear]}) if (t[1] > H / 2) bottom = std::min( bottom, t[1] - 6 );
            r[PieceCenter][0] = W * 106 / 640; r[PieceCenter][2] = W * 534 / 640; r[PieceCenter][1] = top; r[PieceCenter][3] = std::max( bottom, top + 8 );
        }
        for (unsigned p = 0; p < PieceCount; ++p)
        {
            const float x0 = std::clamp( r[p][0], 0.f, W ) * kx, y0 = std::clamp( r[p][1], 0.f, H ) * ky, x1 = std::clamp( r[p][2], 0.f, W ) * kx, y1 = std::clamp( r[p][3], 0.f, H ) * ky;
            if (!(x1 - x0 >= 4) || !(y1 - y0 >= 4)) return false;
            out[p][0] = x0; out[p][1] = y0; out[p][2] = x1; out[p][3] = y1;
        }
        return true;
    }
}
