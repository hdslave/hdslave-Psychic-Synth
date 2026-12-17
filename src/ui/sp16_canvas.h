// Drawing for the SP-16 page (org.sixteen.screen): physical pixels, 0xAARRGGBB, everything clipped to a rectangle
// inside the host's canvas, so a part of the page painted on its own never touches a pixel outside it.
#pragma once

#include "sp16_font.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace psychic::sp16
{
using Ink = uint32_t;
enum Type { Label, Control, Value };

// `weight` of 256 is `b` alone.
constexpr Ink mix (Ink a, Ink b, unsigned weight)
{
    auto channel = [&] (int shift) { return ((((a >> shift) & 255u) * (256u - weight) + ((b >> shift) & 255u) * weight) >> 8) << shift; };
    return 0xff000000u | channel (16) | channel (8) | channel (0);
}

struct Clip
{
    int x0, y0, x1, y1; // [x0, x1) x [y0, y1)
};

struct Canvas
{
    Ink* px;
    int stride;
    Clip clip;

    bool inside (int x, int y) const { return x >= clip.x0 && x < clip.x1 && y >= clip.y0 && y < clip.y1; }

    void dot (int x, int y, Ink colour) const
    {
        if (inside (x, y)) px[y * stride + x] = colour;
    }

    void blend (int x, int y, Ink colour, unsigned weight) const
    {
        if (inside (x, y))
        {
            auto& dest = px[y * stride + x];
            dest = weight >= 256 ? colour : mix (dest, colour, weight);
        }
    }

    void box (int x, int y, int wide, int high, Ink colour) const
    {
        const int left = std::max (clip.x0, x), right = std::min (clip.x1, x + wide);
        if (right <= left) return;
        for (int row = std::max (clip.y0, y); row < std::min (clip.y1, y + high); ++row)
            std::fill (px + row * stride + left, px + row * stride + right, colour);
    }

    void frame (int x, int y, int wide, int high, Ink colour, int thick = 1) const
    {
        box (x, y, wide, thick, colour);
        box (x, y + high - thick, wide, thick, colour);
        box (x, y + thick, thick, high - 2 * thick, colour);
        box (x + wide - thick, y + thick, thick, high - 2 * thick, colour);
    }

    // A ticket with its corners clipped on the diagonal (the MPC page's shape, at this scale).
    void ticket (int x, int y, int wide, int high, Ink colour, int corner = 5) const
    {
        for (int j = 0; j < corner; ++j)
        {
            box (x + corner - j, y + j, wide - corner + j, 1, colour);
            box (x, y + high - 1 - j, wide - corner + j, 1, colour);
        }
        box (x, y + corner, wide, high - 2 * corner, colour);
    }

    void rounded (int x, int y, int wide, int high, int radius, Ink colour) const
    {
        const int r = std::min ({radius, wide / 2, high / 2});
        box (x, y + r, wide, high - r * 2, colour);
        for (int j = 0; j < r; ++j)
        {
            const float dy = r - j - 0.5f;
            const float edge = r - std::sqrt (r * r - dy * dy);
            const int inset = int (std::ceil (edge));
            const auto coverage = (unsigned) ((inset - edge) * 256);
            for (const int row : {y + j, y + high - 1 - j})
            {
                box (x + inset, row, wide - 2 * inset, 1, colour);
                blend (x + inset - 1, row, colour, coverage);
                blend (x + wide - inset, row, colour, coverage);
            }
        }
    }

    static const font::Glyph& glyph (char ch, Type size)
    {
        const unsigned code = (unsigned char) ch;
        return font::glyphs[size][(code >= 32 && code < 127 ? code : '?') - 32];
    }

    static int measure (const char* s, Type size)
    {
        int width = 0;
        while (*s) width += glyph (*s++, size).advance;
        return width;
    }

    // y is the top of the capitals.
    void text (int x, int y, const char* s, Ink colour, Type size = Label) const
    {
        for (; *s; ++s)
        {
            const auto& g = glyph (*s, size);
            const auto* mask = font::masks + g.offset;
            for (int j = 0; j < g.h; ++j)
                for (int i = 0; i < g.w; ++i)
                {
                    const int index = j * g.w + i;
                    const unsigned a = (index & 1) ? mask[index / 2] & 15u : mask[index / 2] >> 4;
                    if (a) blend (x + g.x + i, y + g.y + j, colour, a == 15 ? 256 : a * 17);
                }
            x += g.advance;
        }
    }

    void right (int end, int y, const char* s, Ink colour, Type size = Label) const { text (end - measure (s, size), y, s, colour, size); }

    void center (int x, int y, int width, const char* s, Ink colour, Type size = Label) const
    {
        text (x + (width - measure (s, size)) / 2, y, s, colour, size);
    }
};
} // namespace psychic::sp16
