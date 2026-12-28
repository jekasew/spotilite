#pragma once
#include "theme.hpp"
namespace sl {
inline void add_rounded_rect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    if (d <= 0.1f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

inline void fill_rounded_rect(Gdiplus::Graphics& g, Gdiplus::Brush& br, float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, x, y, w, h, r);
    g.FillPath(&br, &path);
}

inline void draw_rounded_rect(Gdiplus::Graphics& g, Gdiplus::Pen& pen, float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, x, y, w, h, r);
    g.DrawPath(&pen, &path);
}

inline void draw_history_button(Gdiplus::Graphics& g, float x, float y, float side, bool hovered) {
    Gdiplus::SolidBrush background(hovered ? pal::Hover() : pal::Surface());
    fill_rounded_rect(g, background, x, y, side, side, side * 0.21f);
    Gdiplus::Pen stroke(hovered ? pal::AccentText() : pal::Sub(), side / 16.f);
    stroke.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapFlat);
    const float cx = x + side / 2.f, cy = y + side / 2.f, r = side * 0.25f;
    g.DrawEllipse(&stroke, cx - r, cy - r, 2 * r, 2 * r);
    g.DrawLine(&stroke, cx, cy - 0.55f * r, cx, cy);
    g.DrawLine(&stroke, cx, cy, cx + 0.45f * r, cy + 0.28f * r);
}

// Unified 16x16 vector strokes scaled to box (zero emoji, single stroke system)
inline void draw_vec_icon(Gdiplus::Graphics& g, VecIcon icon, float cx, float cy, float size, Gdiplus::Color col, float stroke = 1.6f) {
    float s = size / 16.0f;
    float ox = cx - size * 0.5f;
    float oy = cy - size * 0.5f;
    auto px = [&](float v) { return ox + v * s; };
    auto py = [&](float v) { return oy + v * s; };

    Gdiplus::Pen pen(col, stroke);
    pen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapFlat);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::SolidBrush br(col);

    switch (icon) {
        case VecIcon::Expand: {
            g.DrawLine(&pen, px(10), py(2.5f), px(13.5f), py(2.5f));
            g.DrawLine(&pen, px(13.5f), py(2.5f), px(13.5f), py(6));
            g.DrawLine(&pen, px(9.5f), py(6.5f), px(13.5f), py(2.5f));
            g.DrawLine(&pen, px(2.5f), py(10), px(2.5f), py(13.5f));
            g.DrawLine(&pen, px(2.5f), py(13.5f), px(6), py(13.5f));
            g.DrawLine(&pen, px(6.5f), py(9.5f), px(2.5f), py(13.5f));
            break;
        }
        case VecIcon::Collapse: {
            g.DrawLine(&pen, px(9.5f), py(6.5f), px(13.5f), py(2.5f));
            g.DrawLine(&pen, px(9.5f), py(3.0f), px(9.5f), py(6.5f));
            g.DrawLine(&pen, px(9.5f), py(6.5f), px(13.0f), py(6.5f));
            g.DrawLine(&pen, px(2.5f), py(13.5f), px(6.5f), py(9.5f));
            g.DrawLine(&pen, px(3.0f), py(9.5f), px(6.5f), py(9.5f));
            g.DrawLine(&pen, px(6.5f), py(9.5f), px(6.5f), py(13.0f));
            break;
        }
        case VecIcon::Pin: {
            g.DrawLine(&pen, px(5.5f), py(3), px(10.5f), py(3));
            g.DrawLine(&pen, px(6.5f), py(3), px(5), py(9.5f));
            g.DrawLine(&pen, px(9.5f), py(3), px(11), py(9.5f));
            g.DrawLine(&pen, px(4), py(9.5f), px(12), py(9.5f));
            g.DrawLine(&pen, px(8), py(9.5f), px(8), py(14));
            break;
        }
        case VecIcon::Gear: {
            g.DrawEllipse(&pen, px(5.4f), py(5.4f), 5.2f * s, 5.2f * s);
            for (int i = 0; i < 8; ++i) {
                float a = static_cast<float>(i) * 3.1415926f / 4.0f;
                float c = std::cos(a);
                float sn = std::sin(a);
                g.DrawLine(&pen, px(8 + c * 4.8f), py(8 + sn * 4.8f), px(8 + c * 6.8f), py(8 + sn * 6.8f));
            }
            break;
        }
        case VecIcon::Minimize: {
            g.DrawLine(&pen, px(3.5f), py(11), px(12.5f), py(11));
            break;
        }
        case VecIcon::Close: {
            g.DrawLine(&pen, px(4), py(4), px(12), py(12));
            g.DrawLine(&pen, px(12), py(4), px(4), py(12));
            break;
        }
        case VecIcon::SpeakerOn:
        case VecIcon::SpeakerMuted: {
            Gdiplus::PointF spk[6] = {
                {px(2.2f), py(6.2f)}, {px(4.8f), py(6.2f)}, {px(8.2f), py(3.4f)},
                {px(8.2f), py(12.6f)}, {px(4.8f), py(9.8f)}, {px(2.2f), py(9.8f)}
            };
            g.FillPolygon(&br, spk, 6);
            if (icon == VecIcon::SpeakerOn) {
                g.DrawArc(&pen, px(7.5f), py(5.4f), 4.2f * s, 5.2f * s, -50.0f, 100.0f);
                g.DrawArc(&pen, px(8.2f), py(3.5f), 6.2f * s, 9.0f * s, -50.0f, 100.0f);
            } else {
                g.DrawLine(&pen, px(10.5f), py(5.5f), px(14.0f), py(10.5f));
                g.DrawLine(&pen, px(14.0f), py(5.5f), px(10.5f), py(10.5f));
            }
            break;
        }
        case VecIcon::HeartOutline:
        case VecIcon::HeartFilled: {
            Gdiplus::GraphicsPath hp;
            hp.AddBezier(px(8), py(13.2f), px(2.0f), py(9.4f), px(2.2f), py(3.8f), px(5.4f), py(3.4f));
            hp.AddBezier(px(5.4f), py(3.4f), px(7.0f), py(3.2f), px(7.8f), py(4.4f), px(8.0f), py(5.2f));
            hp.AddBezier(px(8.0f), py(5.2f), px(8.2f), py(4.4f), px(9.0f), py(3.2f), px(10.6f), py(3.4f));
            hp.AddBezier(px(10.6f), py(3.4f), px(13.8f), py(3.8f), px(14.0f), py(9.4f), px(8.0f), py(13.2f));
            hp.CloseFigure();
            if (icon == VecIcon::HeartFilled) g.FillPath(&br, &hp);
            else g.DrawPath(&pen, &hp);
            break;
        }
        case VecIcon::Shuffle: {
            g.DrawLine(&pen, px(2.5f), py(4.5f), px(6.2f), py(4.5f));
            g.DrawLine(&pen, px(6.2f), py(4.5f), px(10.2f), py(11.5f));
            g.DrawLine(&pen, px(10.2f), py(11.5f), px(13.5f), py(11.5f));
            g.DrawLine(&pen, px(2.5f), py(11.5f), px(6.2f), py(11.5f));
            g.DrawLine(&pen, px(6.2f), py(11.5f), px(10.2f), py(4.5f));
            g.DrawLine(&pen, px(10.2f), py(4.5f), px(13.5f), py(4.5f));
            // Arrowheads
            g.DrawLine(&pen, px(11.8f), py(3.0f), px(13.5f), py(4.5f));
            g.DrawLine(&pen, px(11.8f), py(6.0f), px(13.5f), py(4.5f));
            g.DrawLine(&pen, px(11.8f), py(10.0f), px(13.5f), py(11.5f));
            g.DrawLine(&pen, px(11.8f), py(13.0f), px(13.5f), py(11.5f));
            break;
        }
        case VecIcon::Repeat: {
            g.DrawLine(&pen, px(3.0f), py(7.2f), px(3.0f), py(4.6f));
            g.DrawLine(&pen, px(3.0f), py(4.6f), px(12.8f), py(4.6f));
            g.DrawLine(&pen, px(11.2f), py(3.0f), px(13.0f), py(4.6f));
            g.DrawLine(&pen, px(11.2f), py(6.2f), px(13.0f), py(4.6f));

            g.DrawLine(&pen, px(13.0f), py(8.8f), px(13.0f), py(11.4f));
            g.DrawLine(&pen, px(13.0f), py(11.4f), px(3.2f), py(11.4f));
            g.DrawLine(&pen, px(4.8f), py(9.8f), px(3.0f), py(11.4f));
            g.DrawLine(&pen, px(4.8f), py(13.0f), px(3.0f), py(11.4f));
            break;
        }
        case VecIcon::Refresh: {
            g.DrawArc(&pen, px(3.0f), py(3.0f), 10 * s, 10 * s, -45.0f, 285.0f);
            g.DrawLine(&pen, px(10.2f), py(2.8f), px(13.2f), py(3.4f));
            g.DrawLine(&pen, px(12.8f), py(6.2f), px(13.2f), py(3.4f));
            break;
        }
        case VecIcon::Search: {
            g.DrawEllipse(&pen, px(2.8f), py(2.8f), 7.8f * s, 7.8f * s);
            g.DrawLine(&pen, px(9.6f), py(9.6f), px(13.5f), py(13.5f));
            break;
        }
        case VecIcon::RecWave: {
            g.DrawLine(&pen, px(3.5f), py(12.5f), px(3.5f), py(7.0f));
            g.DrawLine(&pen, px(8.0f), py(12.5f), px(8.0f), py(3.5f));
            g.DrawLine(&pen, px(12.5f), py(12.5f), px(12.5f), py(5.8f));
            break;
        }
        case VecIcon::QueueList: {
            g.DrawLine(&pen, px(3.0f), py(4.2f), px(13.0f), py(4.2f));
            g.DrawLine(&pen, px(3.0f), py(8.0f), px(13.0f), py(8.0f));
            g.DrawLine(&pen, px(3.0f), py(11.8f), px(9.5f), py(11.8f));
            break;
        }
        case VecIcon::Devices: {
            draw_rounded_rect(g, pen, px(2.5f), py(3.0f), 11.0f * s, 7.5f * s, 1.8f * s);
            g.DrawLine(&pen, px(5.5f), py(13.0f), px(10.5f), py(13.0f));
            g.DrawLine(&pen, px(8.0f), py(10.5f), px(8.0f), py(13.0f));
            break;
        }
        case VecIcon::Lyrics: {
            g.DrawLine(&pen, px(3.0f), py(4.0f), px(11.5f), py(4.0f));
            g.DrawLine(&pen, px(3.0f), py(8.0f), px(13.5f), py(8.0f));
            g.DrawLine(&pen, px(3.0f), py(12.0f), px(8.5f), py(12.0f));
            break;
        }
        case VecIcon::Plus: {
            g.DrawLine(&pen, px(8.0f), py(3.5f), px(8.0f), py(12.5f));
            g.DrawLine(&pen, px(3.5f), py(8.0f), px(12.5f), py(8.0f));
            break;
        }
        case VecIcon::Play: {
            Gdiplus::PointF tri[3] = {
                {px(5.0f), py(3.2f)},
                {px(12.6f), py(8.0f)},
                {px(5.0f), py(12.8f)}
            };
            g.FillPolygon(&br, tri, 3);
            break;
        }
        case VecIcon::ArrowLeft: {
            g.DrawLine(&pen, px(12.8f), py(8.0f), px(3.4f), py(8.0f));
            g.DrawLine(&pen, px(6.8f), py(4.4f), px(3.2f), py(8.0f));
            g.DrawLine(&pen, px(6.8f), py(11.6f), px(3.2f), py(8.0f));
            break;
        }
        case VecIcon::MusicNote: {
            g.DrawLine(&pen, px(7.0f), py(11.2f), px(7.0f), py(3.4f));
            g.DrawLine(&pen, px(12.5f), py(10.0f), px(12.5f), py(2.4f));
            g.DrawLine(&pen, px(7.0f), py(3.4f), px(12.5f), py(2.4f));
            g.FillEllipse(&br, px(3.4f), py(9.8f), 4.0f * s, 3.2f * s);
            g.FillEllipse(&br, px(8.9f), py(8.6f), 4.0f * s, 3.2f * s);
            break;
        }
    }
}


} // namespace sl
