#pragma once
#include "ui_common.hpp"
#include <array>
namespace sl {
inline Gdiplus::Color rgb(BYTE r, BYTE g, BYTE b, BYTE a = 255) {
    return Gdiplus::Color(a, r, g, b);
}

// All brushes are created on the UI thread. Sample a cover once, when it changes.
namespace pal {
inline Gdiplus::Color Deep()          { return rgb(15, 17, 21); }   // #0F1115
inline Gdiplus::Color Canvas()        { return rgb(20, 22, 26); }   // #14161A
inline Gdiplus::Color Footer()        { return rgb(24, 27, 32); }   // #181B20
inline Gdiplus::Color Surface()       { return rgb(27, 30, 36); }   // #1B1E24
inline Gdiplus::Color Hover()         { return rgb(36, 40, 48); }   // #242830
inline Gdiplus::Color Border()        { return rgb(46, 51, 61); }   // #2E333D
inline Gdiplus::Color BorderStrong()  { return rgb(64, 71, 84); }   // #404754
inline Gdiplus::Color Text()          { return rgb(239, 242, 246); }// #EFF2F6
inline Gdiplus::Color Sub()           { return rgb(168, 176, 190); }// #A8B0BE
inline Gdiplus::Color Muted()         { return rgb(148, 156, 169); }// #949CA9
inline Gdiplus::Color mix(Gdiplus::Color a, Gdiplus::Color b, int percent) {
    auto channel = [percent](int x, int y) { return static_cast<BYTE>((x * (100 - percent) + y * percent + 50) / 100); };
    return rgb(channel(a.GetR(), b.GetR()), channel(a.GetG(), b.GetG()), channel(a.GetB(), b.GetB()));
}

inline Gdiplus::Color cover_accent(Gdiplus::Bitmap* cover) {
    const auto fallback = rgb(30, 215, 96);
    if (!cover) return fallback;
    const int w = static_cast<int>(cover->GetWidth()), h = static_cast<int>(cover->GetHeight());
    if (w <= 0 || h <= 0) return fallback;

    // Group similar hues so complementary colours do not average to grey.
    struct Swatch { int weight = 0, r = 0, g = 0, b = 0; };
    std::array<Swatch, 12> hues{};
    for (int y = 1; y < 24; y += 2) {
        for (int x = 1; x < 24; x += 2) {
            Gdiplus::Color pixel;
            if (cover->GetPixel(x * w / 24, y * h / 24, &pixel) != Gdiplus::Ok || pixel.GetA() < 128) continue;
            const int r = pixel.GetR(), g = pixel.GetG(), b = pixel.GetB();
            const int hi = std::max({r,g,b}), range = hi - std::min({r,g,b});
            if (range < 28 || hi < 55) continue;
            const float hue = (hi == r) ? (g - b) / float(range)
                            : (hi == g) ? 2.f + (b - r) / float(range) : 4.f + (r - g) / float(range);
            auto& s = hues[static_cast<int>(hue * 2.f + 12.5f) % 12];
            s.weight += range;
            s.r += range * r;
            s.g += range * g;
            s.b += range * b;
        }
    }
    const auto& s = *std::max_element(hues.begin(), hues.end(), [](auto& a, auto& b) { return a.weight < b.weight; });
    if (!s.weight) return fallback;
    const int peak = std::max({s.r, s.g, s.b});
    auto accent = rgb(s.r * 238LL / peak, s.g * 238LL / peak, s.b * 238LL / peak);
    // Lift deep blues and reds for readable controls against graphite.
    int luma = (2126 * accent.GetR() + 7152 * accent.GetG() + 722 * accent.GetB()) / 10000;
    if (luma < 158) accent = mix(accent, rgb(255, 255, 255), (158 - luma) * 100 / (255 - luma));
    return accent;
}

inline Gdiplus::Color accent_color = rgb(30, 215, 96);
inline void set_theme(int theme, Gdiplus::Bitmap* cover) {
    switch (theme) {
        case 1: accent_color = rgb(85, 180, 255); break;
        case 2: accent_color = rgb(186, 146, 255); break;
        case 3: accent_color = cover_accent(cover); break;
        default: accent_color = rgb(30, 215, 96); break;
    }
}
inline Gdiplus::Color Accent()        { return accent_color; }
inline Gdiplus::Color AccentHover()   { return mix(Accent(), rgb(255,255,255), 21); }
inline Gdiplus::Color AccentTint()    { return mix(Canvas(), Accent(), 12); }
inline Gdiplus::Color AccentText()    { return mix(Accent(), rgb(255,255,255), 15); }
inline Gdiplus::Color AccentBorder()  { return mix(Accent(), Border(), 58); }
inline Gdiplus::Color TrackBg()       { return rgb(44, 49, 59); }   // #2C313B
inline Gdiplus::Color ScrollTrack()   { return rgb(26, 29, 35); }   // #1A1D23
inline Gdiplus::Color ScrollThumb()   { return rgb(110, 119, 135); }// #6E7787
inline Gdiplus::Color ScrollThumbHi() { return rgb(146, 156, 174); }// #929CAE
inline Gdiplus::Color Danger()        { return rgb(220, 38, 38); }  // #DC2626
inline Gdiplus::Color OkBg()          { return rgb(23, 42, 30); }   // #172A1E
inline Gdiplus::Color OkFg()          { return rgb(52, 226, 114); } // #34E272
inline Gdiplus::Color ErrBg()         { return rgb(42, 23, 25); }   // #2A1719
inline Gdiplus::Color ErrFg()         { return rgb(248, 113, 113); }// #F87171
inline Gdiplus::Color WarnBg()        { return rgb(38, 31, 16); }   // #261F10
inline Gdiplus::Color WarnFg()        { return rgb(251, 191, 36); } // #FBBF24
} // namespace pal


} // namespace sl
