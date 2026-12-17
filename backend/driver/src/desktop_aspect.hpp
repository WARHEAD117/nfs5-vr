#pragma once
// One rectangle for final presentation and absolute mouse coordinates.
// Pure math: no HWND, game addresses, resource lifetime, or hooks here.
#include <algorithm>
#include <cmath>

namespace desktop_aspect
{
    struct Rect
    {
        float x = 0, y = 0, width = 0, height = 0;
        bool Valid() const { return width > 0 && height > 0; }
    };

    // Matches the existing driver's rounded extent and floored centering.
    // Present uses actual render-image dimensions; pointer conversion below
    // receives this same Rect plus game logical dimensions, which may differ.
    inline Rect Fit(int image_width, int image_height, int client_width, int client_height)
    {
        if (image_width <= 0 || image_height <= 0 || client_width <= 0 || client_height <= 0)
            return {};
        const float scale = std::min(static_cast<float>(client_width) / image_width,
                                     static_cast<float>(client_height) / image_height);
        const float width = std::round(image_width * scale);
        const float height = std::round(image_height * scale);
        return {std::floor((client_width - width) * .5f),
                std::floor((client_height - height) * .5f), width, height};
    }

    // Returns false for bars/outside; outputs are still clamped to a valid game
    // pixel so a caller can deliver button-up without ever leaving a key stuck.
    // Caller may swallow button-down in bars. Relative DirectInput axes must
    // not pass through this absolute-position mapping.
    inline bool ClientToLogical(const Rect& r, int logical_width, int logical_height,
                                int client_x, int client_y, int& game_x, int& game_y)
    {
        if (!r.Valid() || logical_width <= 0 || logical_height <= 0)
            return false;
        const float x = (client_x - r.x) * logical_width / r.width;
        const float y = (client_y - r.y) * logical_height / r.height;
        game_x = std::clamp(static_cast<int>(std::floor(x)), 0, logical_width - 1);
        game_y = std::clamp(static_cast<int>(std::floor(y)), 0, logical_height - 1);
        return client_x >= r.x && client_x < r.x + r.width &&
               client_y >= r.y && client_y < r.y + r.height;
    }

    // Game cursor warp -> physical client pixel. Use pixel centers so a warp
    // back through ClientToLogical lands on the same logical pixel when upscaled.
    inline bool LogicalToClient(const Rect& r, int logical_width, int logical_height,
                                int game_x, int game_y, int& client_x, int& client_y)
    {
        if (!r.Valid() || logical_width <= 0 || logical_height <= 0)
            return false;
        game_x = std::clamp(game_x, 0, logical_width - 1);
        game_y = std::clamp(game_y, 0, logical_height - 1);
        client_x = static_cast<int>(std::floor(r.x + (game_x + .5f) * r.width / logical_width));
        client_y = static_cast<int>(std::floor(r.y + (game_y + .5f) * r.height / logical_height));
        return true;
    }
}
