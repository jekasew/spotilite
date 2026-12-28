#include "draw.hpp"
#include <cwchar>

namespace sl {

void MainWindow::paint_cover_box(Gdiplus::Graphics& g, float x, float y, float size) {
    Gdiplus::Pen pen_border(hover_btn_id_ == HIT_COVER_ART ? pal::BorderStrong() : pal::Border(), 1.0f);
    Gdiplus::GraphicsPath clip;
    add_rounded_rect(clip, x, y, size, size, static_cast<float>(S(8)));
    g.SetClip(&clip);
    if (cover_bmp_) {
        g.DrawImage(cover_bmp_.get(), x, y, size, size);
    } else {
        Gdiplus::SolidBrush br_cov(pal::Surface());
        g.FillRectangle(&br_cov, x, y, size, size);
        draw_vec_icon(g, VecIcon::MusicNote, x + size * 0.5f, y + size * 0.5f, size * 0.44f, pal::Accent(), static_cast<float>(S(1.8f)));
    }
    g.ResetClip();
    g.DrawPath(&pen_border, &clip);

    HitBox hb;
    hb.id = HIT_COVER_ART;
    hb.rc = {static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + size), static_cast<LONG>(y + size)};
    hitboxes_.push_back(std::move(hb));
}

void MainWindow::paint_seek_bar(Gdiplus::Graphics& g, float x, float y, float w, float time_w,
                                const PlayerSnapshot& snap, uint64_t now_tick, bool record_hits) {
    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_small(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush br_muted(pal::Muted());
    Gdiplus::SolidBrush br_hover_txt(pal::Text());
    Gdiplus::SolidBrush br_text(pal::Text());
    Gdiplus::SolidBrush br_accent(pal::Accent());
    Gdiplus::SolidBrush br_track(pal::TrackBg());

    Gdiplus::StringFormat sf_left;
    sf_left.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_left.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::StringFormat sf_right;
    sf_right.SetAlignment(Gdiplus::StringAlignmentFar);
    sf_right.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    int64_t dur = snap.duration_ms;
    int64_t pos = dragging_seek_ ? drag_seek_ms_ : snap.interpolated_position_ms(now_tick);
    std::wstring pos_w = utf8_to_wide(format_ms(pos));
    std::wstring dur_w = (core_->cfg.show_remaining_time && dur > 0)
                             ? utf8_to_wide("-" + format_ms(std::max<int64_t>(0, dur - pos)))
                             : utf8_to_wide(format_ms(dur));

    g.DrawString(pos_w.c_str(), -1, &f_small, Gdiplus::RectF(x, y - S(6), time_w, static_cast<float>(S(16))), &sf_left, &br_muted);
    float right_x = x + w - time_w;
    g.DrawString(dur_w.c_str(), -1, &f_small,
                 Gdiplus::RectF(right_x, y - S(6), time_w, static_cast<float>(S(16))),
                 &sf_right, hover_btn_id_ == HIT_TIME_MODE ? &br_hover_txt : &br_muted);

    HitBox hb_time;
    hb_time.id = HIT_TIME_MODE;
    hb_time.rc = {static_cast<LONG>(right_x - S(4)), static_cast<LONG>(y - S(8)), static_cast<LONG>(right_x + time_w + S(4)), static_cast<LONG>(y + S(12))};
    if (record_hits) hitboxes_.push_back(std::move(hb_time));

    float sb_x = x + time_w + S(4);
    float sb_w = w - (time_w + S(4)) * 2.0f;
    float sb_h = static_cast<float>(S(4));
    fill_rounded_rect(g, br_track, sb_x, y, sb_w, sb_h, sb_h * 0.5f);

    float frac = (dur > 0) ? static_cast<float>(pos) / static_cast<float>(dur) : 0.0f;
    frac = std::clamp(frac, 0.0f, 1.0f);
    if (frac > 0.0f) {
        fill_rounded_rect(g, br_accent, sb_x, y, sb_w * frac, sb_h, sb_h * 0.5f);
    }
    if (hover_btn_id_ == HIT_SEEK_BAR || dragging_seek_) {
        float kx = sb_x + sb_w * frac;
        float kr = static_cast<float>(S(5));
        g.FillEllipse(&br_text, kx - kr, y + sb_h * 0.5f - kr, kr * 2.0f, kr * 2.0f);
    }
    HitBox hb;
    hb.id = HIT_SEEK_BAR;
    hb.rc = {static_cast<LONG>(sb_x - S(2)), static_cast<LONG>(y - S(7)), static_cast<LONG>(sb_x + sb_w + S(2)), static_cast<LONG>(y + S(11))};
    if (record_hits) hitboxes_.push_back(std::move(hb));
}

void MainWindow::paint_transport_buttons(Gdiplus::Graphics& g, float cx, float cy, const PlayerSnapshot& snap) {
    Gdiplus::SolidBrush br_hover(pal::Hover());
    Gdiplus::SolidBrush br_accent_txt(pal::AccentText());
    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_tiny(&ff, static_cast<float>(S(10)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::StringFormat sf_center;
    sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    auto add_btn = [&](int id, float bx, float by, float sz) {
        float fx = bx - sz * 0.5f;
        float fy = by - sz * 0.5f;
        if (hover_btn_id_ == id) fill_rounded_rect(g, br_hover, fx, fy, sz, sz, static_cast<float>(S(6)));
        HitBox hb;
        hb.id = id;
        hb.rc = {static_cast<LONG>(fx), static_cast<LONG>(fy), static_cast<LONG>(fx + sz), static_cast<LONG>(fy + sz)};
        hitboxes_.push_back(std::move(hb));
    };

    float s_x = cx - S(80);
    float p_x = cx - S(40);
    float n_x = cx + S(40);
    float r_x = cx + S(80);

    add_btn(HIT_SHUFFLE, s_x, cy, static_cast<float>(S(28)));
    draw_vec_icon(g, VecIcon::Shuffle, s_x, cy, static_cast<float>(S(16)),
                  snap.shuffle ? pal::Accent() : (hover_btn_id_ == HIT_SHUFFLE ? pal::Text() : pal::Muted()),
                  static_cast<float>(S(1.6f)));

    add_btn(HIT_PREV, p_x, cy, static_cast<float>(S(28)));
    {
        Gdiplus::SolidBrush br(hover_btn_id_ == HIT_PREV ? pal::Text() : pal::Sub());
        g.FillRectangle(&br, p_x - S(7), cy - S(6), static_cast<float>(S(2.5f)), static_cast<float>(S(12)));
        Gdiplus::PointF tri[3] = {
            {p_x + S(6), cy - S(6)},
            {p_x - S(4), cy},
            {p_x + S(6), cy + S(6)}
        };
        g.FillPolygon(&br, tri, 3);
    }

    {
        float ps = static_cast<float>(S(34));
        float px = cx - ps * 0.5f;
        float py = cy - ps * 0.5f;
        Gdiplus::SolidBrush br_pp(hover_btn_id_ == HIT_PLAY_PAUSE ? pal::AccentHover() : pal::Accent());
        g.FillEllipse(&br_pp, px, py, ps, ps);
        Gdiplus::SolidBrush br_dark(pal::Deep());
        if (snap.playing) {
            g.FillRectangle(&br_dark, cx - S(5), cy - S(7), static_cast<float>(S(3.5f)), static_cast<float>(S(14)));
            g.FillRectangle(&br_dark, cx + S(1.5f), cy - S(7), static_cast<float>(S(3.5f)), static_cast<float>(S(14)));
        } else {
            Gdiplus::PointF tri[3] = {
                {cx - S(4), cy - S(7)},
                {cx + S(8), cy},
                {cx - S(4), cy + S(7)}
            };
            g.FillPolygon(&br_dark, tri, 3);
        }
        HitBox hb;
        hb.id = HIT_PLAY_PAUSE;
        hb.rc = {static_cast<LONG>(px), static_cast<LONG>(py), static_cast<LONG>(px + ps), static_cast<LONG>(py + ps)};
        hitboxes_.push_back(std::move(hb));
    }

    add_btn(HIT_NEXT, n_x, cy, static_cast<float>(S(28)));
    {
        Gdiplus::SolidBrush br(hover_btn_id_ == HIT_NEXT ? pal::Text() : pal::Sub());
        Gdiplus::PointF tri[3] = {
            {n_x - S(6), cy - S(6)},
            {n_x + S(4), cy},
            {n_x - S(6), cy + S(6)}
        };
        g.FillPolygon(&br, tri, 3);
        g.FillRectangle(&br, n_x + S(5), cy - S(6), static_cast<float>(S(2.5f)), static_cast<float>(S(12)));
    }

    add_btn(HIT_REPEAT, r_x, cy, static_cast<float>(S(28)));
    {
        bool rep_on = (snap.repeat_mode != "off");
        draw_vec_icon(g, VecIcon::Repeat, r_x, cy, static_cast<float>(S(16)),
                      rep_on ? pal::Accent() : (hover_btn_id_ == HIT_REPEAT ? pal::Text() : pal::Muted()),
                      static_cast<float>(S(1.6f)));
        if (snap.repeat_mode == "track") {
            g.DrawString(L"1", -1, &f_tiny,
                         Gdiplus::RectF(r_x - S(6), cy - S(7), static_cast<float>(S(12)), static_cast<float>(S(14))),
                         &sf_center, &br_accent_txt);
        }
    }
}

void MainWindow::paint_volume_control(Gdiplus::Graphics& g, float mute_x, float bar_x, float bar_w, float cy, const PlayerSnapshot& snap) {
    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_small(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush br_hover(pal::Hover());
    Gdiplus::SolidBrush br_muted(pal::Muted());
    Gdiplus::SolidBrush br_text(pal::Text());
    Gdiplus::SolidBrush br_accent(pal::Accent());
    Gdiplus::SolidBrush br_track(pal::TrackBg());
    Gdiplus::StringFormat sf_right;
    sf_right.SetAlignment(Gdiplus::StringAlignmentFar);
    sf_right.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    int vol = dragging_vol_ ? drag_vol_ : snap.volume;
    float ms = static_cast<float>(S(24));
    if (hover_btn_id_ == HIT_VOL_MUTE) fill_rounded_rect(g, br_hover, mute_x, cy - ms * 0.5f, ms, ms, static_cast<float>(S(6)));
    draw_vec_icon(g, vol == 0 ? VecIcon::SpeakerMuted : VecIcon::SpeakerOn,
                  mute_x + ms * 0.5f, cy, static_cast<float>(S(16)),
                  hover_btn_id_ == HIT_VOL_MUTE ? pal::Text() : (vol == 0 ? pal::Muted() : pal::Sub()),
                  static_cast<float>(S(1.5f)));
    HitBox hb_m;
    hb_m.id = HIT_VOL_MUTE;
    hb_m.rc = {static_cast<LONG>(mute_x), static_cast<LONG>(cy - ms * 0.5f), static_cast<LONG>(mute_x + ms), static_cast<LONG>(cy + ms * 0.5f)};
    hitboxes_.push_back(std::move(hb_m));

    float vh = static_cast<float>(S(4));
    float vy = cy - vh * 0.5f;
    fill_rounded_rect(g, br_track, bar_x, vy, bar_w, vh, vh * 0.5f);
    float vfrac = std::clamp(vol / 100.0f, 0.0f, 1.0f);
    if (vfrac > 0.0f) {
        fill_rounded_rect(g, br_accent, bar_x, vy, bar_w * vfrac, vh, vh * 0.5f);
    }
    if (hover_btn_id_ == HIT_VOL_BAR || dragging_vol_) {
        float kx = bar_x + bar_w * vfrac;
        float kr = static_cast<float>(S(4.5f));
        g.FillEllipse(&br_text, kx - kr, cy - kr, kr * 2.0f, kr * 2.0f);
    }
    HitBox hb_v;
    hb_v.id = HIT_VOL_BAR;
    hb_v.rc = {static_cast<LONG>(bar_x - S(2)), static_cast<LONG>(cy - S(10)), static_cast<LONG>(bar_x + bar_w + S(2)), static_cast<LONG>(cy + S(10))};
    hitboxes_.push_back(std::move(hb_v));

    std::wstring vol_w = std::to_wstring(vol) + L"%";
    g.DrawString(vol_w.c_str(), -1, &f_small,
                 Gdiplus::RectF(bar_x + bar_w + S(4), cy - S(9), static_cast<float>(S(34)), static_cast<float>(S(18))),
                 &sf_right, &br_muted);
}

void MainWindow::paint_scrollbar(Gdiplus::Graphics& g, int hit_id, float x, float y, float h,
                                 int content_h, int view_h, int scroll, RECT& track_rc_out) {
    track_rc_out = {};
    if (content_h <= view_h || view_h <= 0) return;

    float sw = static_cast<float>(S(6));
    Gdiplus::SolidBrush br_tr(pal::ScrollTrack());
    fill_rounded_rect(g, br_tr, x, y, sw, h, sw * 0.5f);

    float ratio = static_cast<float>(view_h) / static_cast<float>(content_h);
    float thumb_h = std::max(static_cast<float>(S(24)), h * ratio);
    float max_sc = static_cast<float>(content_h - view_h);
    float scroll_frac = (max_sc > 0.0f) ? std::clamp(static_cast<float>(scroll) / max_sc, 0.0f, 1.0f) : 0.0f;
    float thumb_y = y + (h - thumb_h) * scroll_frac;

    bool active = (hover_btn_id_ == hit_id) ||
                  (hit_id == HIT_SCROLL_MAIN && dragging_main_scroll_) ||
                  (hit_id == HIT_SCROLL_SIDEBAR && dragging_sb_scroll_);
    Gdiplus::SolidBrush br_th(active ? pal::ScrollThumbHi() : pal::ScrollThumb());
    fill_rounded_rect(g, br_th, x, thumb_y, sw, thumb_h, sw * 0.5f);

    track_rc_out = {static_cast<LONG>(x - S(3)), static_cast<LONG>(y), static_cast<LONG>(x + sw + S(3)), static_cast<LONG>(y + h)};
    HitBox hb;
    hb.id = hit_id;
    hb.rc = track_rc_out;
    hitboxes_.push_back(std::move(hb));
}

void MainWindow::paint_toast(Gdiplus::Graphics& g, int w, int bottom_y, uint64_t now_tick) {
    if (toast_.text.empty() || now_tick >= toast_.until_tick) return;

    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_toast(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::StringFormat sf_center;
    sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sf_center.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    Gdiplus::Color bg = pal::Surface();
    Gdiplus::Color fg = pal::Text();
    Gdiplus::Color bd = pal::BorderStrong();
    if (toast_.kind == 1) { bg = pal::OkBg(); fg = pal::OkFg(); bd = rgb(39, 81, 56); }
    else if (toast_.kind == 2) { bg = pal::ErrBg(); fg = pal::ErrFg(); bd = rgb(95, 42, 46); }
    else if (toast_.kind == 3) { bg = pal::WarnBg(); fg = pal::WarnFg(); bd = rgb(92, 74, 34); }

    std::wstring txt = utf8_to_wide(toast_.text);
    Gdiplus::RectF bound;
    g.MeasureString(txt.c_str(), -1, &f_toast, Gdiplus::PointF(0, 0), &bound);
    float tw = std::min(static_cast<float>(w - S(32)), std::max(static_cast<float>(S(148)), bound.Width + S(28)));
    float th = static_cast<float>(S(28));
    float tx = (static_cast<float>(w) - tw) * 0.5f;
    float ty = static_cast<float>(bottom_y) - th - S(8);

    Gdiplus::SolidBrush br_bg(bg);
    Gdiplus::SolidBrush br_fg(fg);
    Gdiplus::Pen pen_bd(bd, 1.0f);
    fill_rounded_rect(g, br_bg, tx, ty, tw, th, static_cast<float>(S(6)));
    draw_rounded_rect(g, pen_bd, tx, ty, tw, th, static_cast<float>(S(6)));
    g.DrawString(txt.c_str(), -1, &f_toast, Gdiplus::RectF(tx + S(10), ty, tw - S(20), th), &sf_center, &br_fg);
}

void MainWindow::paint_visualizer_strip(Gdiplus::Graphics& g, float x, float y, float w, float h) {
    Gdiplus::SolidBrush br_bg(pal::Surface());
    Gdiplus::Pen pen_bd(pal::Border(), 1.0f);
    fill_rounded_rect(g, br_bg, x, y, w, h, static_cast<float>(S(6)));
    draw_rounded_rect(g, pen_bd, x, y, w, h, static_cast<float>(S(6)));

    std::array<float, kVizBands> bands{};
    bool active = viz_.read_bands(bands);

    float pad_x = static_cast<float>(S(8));
    float pad_y = static_cast<float>(S(3));
    float inner_w = std::max(1.0f, w - pad_x * 2.0f);
    float half_h = std::max(2.0f, (h - pad_y * 2.0f) * 0.5f);
    float cy = y + h * 0.5f;
    float left_x = x + pad_x;
    float right_x = x + w - pad_x;

    // Center-outward symmetric bars (bass in middle, vocals flanking, treble on edges), extending UP & DOWN
    constexpr int max_half = 32;
    int half_bars = (w > static_cast<float>(S(600))) ? max_half : 18;
    int total_bars = half_bars * 2 + 1;
    float slot = inner_w / static_cast<float>(total_bars);
    float gap = std::max(1.5f, slot * 0.34f);
    float bw = std::max(2.0f, slot - gap);
    float min_half = std::max(1.0f, static_cast<float>(S(1.2f)));

    Gdiplus::SolidBrush br_idle(pal::TrackBg());
    Gdiplus::SolidBrush br_bar(pal::Accent());
    Gdiplus::SolidBrush br_hi(pal::AccentHover());
    // Batch shapes by colour so the visualizer needs at most three fills per frame.
    Gdiplus::GraphicsPath idle, normal, peak;
    const int style = core_->cfg.viz_style;
    std::array<Gdiplus::PointF, max_half * 2 + 1> points{};
    if (style == 0) {
        Gdiplus::Pen pen_mid(pal::BorderStrong(), static_cast<float>(S(1)));
        g.DrawLine(&pen_mid, left_x, cy, right_x, cy);
    }

    for (int i = 0; i < total_bars; ++i) {
        int dist = std::abs(i - half_bars);
        float t = static_cast<float>(dist) / static_cast<float>(half_bars);
        float fidx = t * static_cast<float>(kVizBands - 1);
        size_t i0 = static_cast<size_t>(fidx);
        size_t i1 = std::min(kVizBands - 1, i0 + 1);
        float frac = fidx - static_cast<float>(i0);
        float val = active ? (bands[i0] * (1.0f - frac) + bands[i1] * frac) : 0.0f;

        float bx = left_x + static_cast<float>(i) * slot + gap * 0.5f;
        val = std::clamp(val, 0.f, 1.f);
        if (style == 1) {
            points[i] = {bx + bw * 0.5f, cy + (0.5f - val) * half_h * 1.8f};
        } else if (style == 2) {
            const float d = std::min(bw, half_h * 0.58f);
            const float dx = bx + (bw - d) * 0.5f;
            const int steps = std::clamp(static_cast<int>(val * 3.7f), 0, 3);
            for (int j = 0; j <= steps; ++j) {
                auto& path = val < 0.02f ? idle : (j == 3 ? peak : normal);
                path.AddEllipse(dx, cy + half_h - d - j * (2 * half_h - d) / 3.f, d, d);
            }
        } else if (val > 0.02f) {
            float bar_half = std::max(min_half, val * half_h);
            add_rounded_rect(val > 0.65f ? peak : normal,
                              bx, cy - bar_half, bw, bar_half * 2.0f,
                              std::min(bw * 0.45f, bar_half));
        } else {
            add_rounded_rect(idle, bx, cy - min_half, bw, min_half * 2.0f, min_half);
        }
    }
    if (idle.GetPointCount()) g.FillPath(&br_idle, &idle);
    if (normal.GetPointCount()) g.FillPath(&br_bar, &normal);
    if (peak.GetPointCount()) g.FillPath(&br_hi, &peak);
    if (style == 1) {
        Gdiplus::Pen line(active ? pal::Accent() : pal::BorderStrong(), std::max(1.5f, h * 0.1f));
        line.SetLineJoin(Gdiplus::LineJoinRound);
        line.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapFlat);
        g.DrawLines(&line, points.data(), total_bars);
    }
}

void MainWindow::paint_focus_ring(Gdiplus::Graphics& g) {
    if (!keyboard_focus_visible_ || focused_btn_id_ == 0) return;
    for (const auto& hb : hitboxes_) {
        if (hb.id == focused_btn_id_) {
            Gdiplus::Pen pf(pal::Text(), 1.5f);
            draw_rounded_rect(g, pf,
                              static_cast<float>(hb.rc.left) - 1.5f,
                              static_cast<float>(hb.rc.top) - 1.5f,
                              static_cast<float>(hb.rc.right - hb.rc.left) + 3.0f,
                              static_cast<float>(hb.rc.bottom - hb.rc.top) + 3.0f,
                              static_cast<float>(S(6)));
            break;
        }
    }
}

RECT MainWindow::memory_rect() const {
    if (view_mode_ == ViewMode::Compact) return {};
    const bool full = view_mode_ == ViewMode::Full;
    const int x = S(full ? 32 : 26), y = S(full ? 12 : 6);
    return {x, y, x + S(200), y + S(20)};
}

void MainWindow::paint_memory(Gdiplus::Graphics& g) const {
    const RECT area = memory_rect();
    wchar_t label[64] = L"SpotiLite";
    if (ui_ram_tenths_ >= 0)
        std::swprintf(label, std::size(label), L"SpotiLite  ·  UI %d,%d МБ", ui_ram_tenths_ / 10, ui_ram_tenths_ % 10);
    Gdiplus::Font font(L"Segoe UI", float(S(12)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush ink(view_mode_ == ViewMode::Full ? pal::Text() : pal::Muted());
    Gdiplus::StringFormat format;
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.DrawString(label, -1, &font, Gdiplus::RectF(float(area.left), float(area.top),
                 float(area.right - area.left), float(area.bottom - area.top)), &format, &ink);
}

RECT MainWindow::visualizer_rect() const {
    if (!core_->cfg.show_visualizer || view_mode_ == ViewMode::Compact) return {};
    const bool full = view_mode_ == ViewMode::Full;
    const int x = S(12), y = full ? window_height() - S(84) - S(23) : S(178);
    // Include the antialiased outline. Both layouts leave a gap around the strip.
    return {x - 1, y - 1, x + S(full ? 896 : 412) + 2, y + S(full ? 19 : 20) + 2};
}

RECT MainWindow::progress_rect() const {
    // A synced lyric changes the main view as the song advances. Other sections
    // need only the time labels and the seek bar on the 1 Hz progress tick.
    if (view_mode_ == ViewMode::Compact || keyboard_focus_visible_ ||
        (view_mode_ == ViewMode::Full && full_section_ == FullSection::Lyrics)) return {};
    if (view_mode_ == ViewMode::Full) {
        const int y = window_height() - S(84) + S(60);
        return {S(300), y - S(9), S(644), y + S(12)};
    }
    return {S(8), S(115), S(428), S(136)};
}

void MainWindow::on_paint(HDC hdc, const RECT* dirty) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    HDC mem = render_cache_.surface(hdc, w, h);
    const RECT strip = visualizer_rect();
    const auto progress = progress_rect();
    const auto header = memory_rect();
    const bool memory_only = dirty && !IsRectEmpty(&header) && EqualRect(dirty, &header);
    const bool progress_only = dirty && !IsRectEmpty(&progress) && EqualRect(dirty, &progress);
    const bool strip_only = dirty && !IsRectEmpty(&strip) && EqualRect(dirty, &strip);

    {
        Gdiplus::Graphics g(mem ? mem : hdc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        if (memory_only) {
            Gdiplus::SolidBrush bg(pal::Canvas());
            g.FillRectangle(&bg, int(header.left), int(header.top), int(header.right-header.left), int(header.bottom-header.top));
            paint_memory(g);
        } else if (progress_only) {
            bool full = view_mode_ == ViewMode::Full;
            Gdiplus::SolidBrush bg(full ? pal::Footer() : pal::Canvas());
            g.FillRectangle(&bg, int(progress.left), int(progress.top), int(progress.right-progress.left), int(progress.bottom-progress.top));
            paint_seek_bar(g, S(full ? 304 : 12), full ? h - S(84) + S(60) : S(124), S(full ? 336 : 412),
                           S(40), core_->soloist.snapshot(), GetTickCount64(), false);
        } else if (strip_only) {
            // Keep the existing hit targets and avoid taking the player/list locks at audio frame rate.
            Gdiplus::SolidBrush canvas(pal::Canvas());
            g.FillRectangle(&canvas, int(strip.left), int(strip.top), int(strip.right - strip.left), int(strip.bottom - strip.top));
            paint_visualizer_strip(g, float(strip.left + 1), float(strip.top + 1),
                                   float(strip.right - strip.left - 3), float(strip.bottom - strip.top - 3));
        } else {
            hitboxes_.clear();
            const auto snap = core_->soloist.snapshot();
            const auto now = GetTickCount64();
            if (view_mode_ == ViewMode::Full) paint_full_mode(g, w, h, snap, now);
            else if (view_mode_ == ViewMode::Compact) paint_compact_mode(g, w, h, snap, now);
            else paint_mini_mode(g, w, h, snap, now);
            paint_toast(g, w, view_mode_ == ViewMode::Full ? h - S(84) - viz_offset() : h, now);
            paint_focus_ring(g);
        }
    }

    if (mem) {
        const RECT& dst = (strip_only || progress_only || memory_only) ? *dirty : rc;
        BitBlt(hdc, dst.left, dst.top, dst.right - dst.left, dst.bottom - dst.top, mem, dst.left, dst.top, SRCCOPY);
    }
}


} // namespace sl
