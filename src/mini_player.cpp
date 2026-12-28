#include "draw.hpp"

namespace sl {

void MainWindow::paint_compact_mode(Gdiplus::Graphics& g, int w, int h, const PlayerSnapshot& snap, uint64_t now_tick) {
    Gdiplus::SolidBrush bg(pal::Canvas()), text(pal::Text()), secondary(pal::Sub());
    Gdiplus::SolidBrush hover(pal::Hover()), accent(pal::Accent()), track(pal::TrackBg());
    Gdiplus::Pen border(pal::Border(), 1.f);
    g.FillRectangle(&bg, 0, 0, w, h);
    g.DrawRectangle(&border, 0.5f, 0.5f, w - 1.5f, h - 1.5f);
    paint_cover_box(g, S(8), S(6), S(44));

    Gdiplus::FontFamily family(L"Segoe UI");
    Gdiplus::Font title(&family, float(S(13)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font sub(&family, float(S(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::StringFormat format;
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    auto name = snap.track_name.empty() ? L"SpotiLite" : utf8_to_wide(snap.track_name);
    auto artist = utf8_to_wide(snap.artist_name.empty() ? snap.status_text : snap.artist_name);
    g.DrawString(name.c_str(), -1, &title, Gdiplus::RectF(S(60), S(8), S(122), S(20)), &format, &text);
    g.DrawString(artist.c_str(), -1, &sub, Gdiplus::RectF(S(60), S(28), S(122), S(18)), &format, &secondary);

    auto button = [&](int id, int cx, int size) {
        const RECT r{S(cx - size / 2), S(28 - size / 2), S(cx + size / 2), S(28 + size / 2)};
        hitboxes_.push_back({id, r, {}, {}});
        if (id != HIT_PLAY_PAUSE && hover_btn_id_ == id)
            fill_rounded_rect(g, hover, r.left, r.top, r.right - r.left, r.bottom - r.top, S(6));
    };
    auto skip = [&](int id, int cx, int direction) {
        button(id, cx, 28);
        auto& brush = hover_btn_id_ == id ? text : secondary;
        float x = float(S(cx)), y = float(S(28)), dx = float(S(5) * direction);
        Gdiplus::PointF triangle[] = {{x - dx, y - S(6)}, {x + dx * 0.6f, y}, {x - dx, y + S(6)}};
        g.FillPolygon(&brush, triangle, 3);
        g.FillRectangle(&brush, x + dx - S(1), y - S(6), float(S(2)), float(S(12)));
    };
    skip(HIT_PREV, 198, -1);
    button(HIT_PLAY_PAUSE, 232, 32);
    Gdiplus::SolidBrush play(hover_btn_id_ == HIT_PLAY_PAUSE ? pal::AccentHover() : pal::Accent());
    g.FillEllipse(&play, S(216), S(12), S(32), S(32));
    if (snap.playing) {
        g.FillRectangle(&bg, S(227), S(22), S(3), S(12));
        g.FillRectangle(&bg, S(234), S(22), S(3), S(12));
    } else {
        draw_vec_icon(g, VecIcon::Play, S(232), S(28), S(21), pal::Deep());
    }
    skip(HIT_NEXT, 266, 1);
    button(HIT_TOGGLE_MODE, 302, 24);
    draw_vec_icon(g, VecIcon::Expand, S(302), S(28), S(14), pal::Sub(), 1.5f * dpi_ / 96.f);

    const auto pos = dragging_seek_ ? drag_seek_ms_ : snap.interpolated_position_ms(now_tick);
    const float fraction = snap.duration_ms > 0 ? std::clamp(float(pos) / snap.duration_ms, 0.f, 1.f) : 0.f;
    const float length = float(w - S(24)), y = float(S(55));
    fill_rounded_rect(g, track, S(12), y, length, S(3), S(2));
    if (fraction > 0) fill_rounded_rect(g, accent, S(12), y, length * fraction, S(3), S(2));
    if (dragging_seek_ || hover_btn_id_ == HIT_SEEK_BAR)
        g.FillEllipse(&text, S(12) + length * fraction - S(3), y - S(2), float(S(7)), float(S(7)));
    hitboxes_.push_back({HIT_SEEK_BAR, {S(12), S(50), w - S(12), h - S(1)}, {}, {}});
}

void MainWindow::paint_mini_mode(Gdiplus::Graphics& g, int w, int h, const PlayerSnapshot& snap, uint64_t now_tick) {
    RECT hit_clip{0, 0, w, h};
    auto add_hit = [&](int id, float x, float y, float bw, float bh, const std::string& payload = {}) {
        HitBox hb;
        hb.id = id;
        hb.rc = {static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + bw), static_cast<LONG>(y + bh)};
        if (!IntersectRect(&hb.rc, &hit_clip, &hb.rc)) return;
        hb.payload = payload;
        hitboxes_.push_back(std::move(hb));
    };

    Gdiplus::SolidBrush br_bg(pal::Canvas());
    g.FillRectangle(&br_bg, 0, 0, w, h);
    Gdiplus::Pen pen_border(pal::Border(), 1.0f);
    g.DrawRectangle(&pen_border, 0.5f, 0.5f, static_cast<float>(w) - 1.5f, static_cast<float>(h) - 1.5f);

    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_title(&ff, static_cast<float>(S(15)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_sub(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_small(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_tab(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

    Gdiplus::SolidBrush br_text(pal::Text());
    Gdiplus::SolidBrush br_sub(pal::Sub());
    Gdiplus::SolidBrush br_muted(pal::Muted());
    Gdiplus::SolidBrush br_accent(pal::Accent());
    Gdiplus::SolidBrush br_accent_txt(pal::AccentText());
    Gdiplus::SolidBrush br_surface(pal::Surface());
    Gdiplus::SolidBrush br_hover(pal::Hover());

    Gdiplus::StringFormat sf_left;
    sf_left.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_left.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_left.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sf_left.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    Gdiplus::StringFormat sf_center;
    sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    // Header bar (0..32)
    bool online = core_->cfg.remote_only_mode ? core_->api.is_signed_in() : snap.ws_connected;
    Gdiplus::SolidBrush br_dot(online ? (snap.authenticated ? pal::Accent() : pal::WarnFg()) : pal::Muted());
    g.FillEllipse(&br_dot, static_cast<float>(S(12)), static_cast<float>(S(12)), static_cast<float>(S(8)), static_cast<float>(S(8)));

    paint_memory(g);

    auto draw_hdr_btn = [&](int id, int x, VecIcon icon, bool active, bool danger = false) {
        float fx = static_cast<float>(S(x));
        float fy = static_cast<float>(S(4));
        float fs = static_cast<float>(S(24));
        if (hover_btn_id_ == id) {
            Gdiplus::SolidBrush bh(danger ? pal::Danger() : pal::Hover());
            fill_rounded_rect(g, bh, fx, fy, fs, fs, static_cast<float>(S(4)));
        }
        Gdiplus::Color ic = active ? pal::Accent() : (hover_btn_id_ == id && danger ? pal::Text() : pal::Sub());
        draw_vec_icon(g, icon, fx + fs * 0.5f, fy + fs * 0.5f, static_cast<float>(S(14)), ic, static_cast<float>(S(1.5f)));
        add_hit(id, fx, fy, fs, fs);
    };
    draw_hdr_btn(HIT_COMPACT, 232, VecIcon::Collapse, false);
    draw_hdr_btn(HIT_VISUALIZER, 260, VecIcon::RecWave, core_->cfg.show_visualizer);
    draw_hdr_btn(HIT_TOGGLE_MODE, 288, VecIcon::Expand, false);
    draw_hdr_btn(HIT_PIN, 316, VecIcon::Pin, core_->cfg.always_on_top);
    draw_hdr_btn(HIT_SETTINGS, 344, VecIcon::Gear, false);
    draw_hdr_btn(HIT_MINIMIZE, 372, VecIcon::Minimize, false);
    draw_hdr_btn(HIT_CLOSE, 400, VecIcon::Close, false, true);

    paint_cover_box(g, static_cast<float>(S(12)), static_cast<float>(S(40)), static_cast<float>(S(72)));

    bool has_track = !snap.track_name.empty();
    bool needs_setup = !core_->cfg.remote_only_mode && trim(core_->cfg.soloist_api_key).empty();
    if (has_track) {
        g.DrawString(utf8_to_wide(snap.track_name).c_str(), -1, &f_title,
                     Gdiplus::RectF(static_cast<float>(S(96)), static_cast<float>(S(42)), static_cast<float>(S(288)), static_cast<float>(S(22))),
                     &sf_left, &br_text);

        std::string sub = snap.artist_name;
        if (!snap.album_name.empty()) {
            if (!sub.empty()) sub += " · ";
            sub += snap.album_name;
        }
        if (sub.empty()) sub = snap.status_text;
        g.DrawString(utf8_to_wide(sub).c_str(), -1, &f_sub,
                     Gdiplus::RectF(static_cast<float>(S(96)), static_cast<float>(S(64)), static_cast<float>(S(288)), static_cast<float>(S(18))),
                     &sf_left, &br_sub);

        g.DrawString(utf8_to_wide(snap.status_text).c_str(), -1, &f_small,
                     Gdiplus::RectF(static_cast<float>(S(96)), static_cast<float>(S(84)), static_cast<float>(S(288)), static_cast<float>(S(18))),
                     &sf_left, &br_muted);

        float hx = static_cast<float>(S(392));
        float hy = static_cast<float>(S(44));
        float hs = static_cast<float>(S(28));
        if (hover_btn_id_ == HIT_LIKE) fill_rounded_rect(g, br_hover, hx, hy, hs, hs, static_cast<float>(S(6)));
        draw_vec_icon(g, snap.is_liked == 1 ? VecIcon::HeartFilled : VecIcon::HeartOutline,
                      hx + hs * 0.5f, hy + hs * 0.5f, static_cast<float>(S(16)),
                      snap.is_liked == 1 ? pal::Accent() : (hover_btn_id_ == HIT_LIKE ? pal::Text() : pal::Muted()),
                      static_cast<float>(S(1.6f)));
        add_hit(HIT_LIKE, hx, hy, hs, hs);
    } else if (snap.soloist_expired) {
        g.DrawString(L"Требуется обновление Soloist", -1, &f_title,
                     Gdiplus::RectF(static_cast<float>(S(96)), static_cast<float>(S(40)), static_cast<float>(S(328)), static_cast<float>(S(22))),
                     &sf_left, &br_text);
        g.DrawString(L"Проверьте ключ и версию Soloist", -1, &f_small,
                     Gdiplus::RectF(static_cast<float>(S(96)), static_cast<float>(S(62)), static_cast<float>(S(328)), static_cast<float>(S(18))),
                     &sf_left, &br_muted);
        float ux = static_cast<float>(S(96));
        float uy = static_cast<float>(S(84));
        float uw = static_cast<float>(S(164));
        float uh = static_cast<float>(S(24));
        Gdiplus::SolidBrush bru(updating_soloist_.load() ? pal::Hover() : (hover_btn_id_ == HIT_UPDATE_SOLOIST ? pal::AccentHover() : pal::Accent()));
        fill_rounded_rect(g, bru, ux, uy, uw, uh, static_cast<float>(S(6)));
        Gdiplus::SolidBrush bdt(updating_soloist_.load() ? pal::Text() : pal::Deep());
        g.DrawString(updating_soloist_.load() ? L"Обновление..." : L"Обновить Soloist", -1, &f_tab,
                     Gdiplus::RectF(ux, uy, uw, uh), &sf_center, &bdt);
        add_hit(HIT_UPDATE_SOLOIST, ux, uy, uw, uh);
    } else {
        std::wstring title_w = needs_setup ? L"Настройте SpotiLite" : L"Нет активного трека";
        g.DrawString(title_w.c_str(), -1, &f_title,
                     Gdiplus::RectF(static_cast<float>(S(96)), static_cast<float>(S(42)), static_cast<float>(S(324)), static_cast<float>(S(22))),
                     &sf_left, &br_text);

        std::wstring hint_w = needs_setup
            ? L"Выберите, где слушать музыку — на ПК или через Connect"
            : utf8_to_wide(snap.status_text);
        Gdiplus::StringFormat hint_format(&sf_left);
        if (needs_setup) hint_format.SetFormatFlags(0);
        g.DrawString(hint_w.c_str(), -1, &f_small,
                     Gdiplus::RectF(static_cast<float>(S(96)), static_cast<float>(S(68)), static_cast<float>(S(324)), static_cast<float>(S(34))),
                     &hint_format, needs_setup ? &br_accent_txt : &br_muted);
        if (needs_setup) {
            add_hit(HIT_OPEN_SETUP_HINT, static_cast<float>(S(96)), static_cast<float>(S(40)), static_cast<float>(S(324)), static_cast<float>(S(64)));
        }
    }

    paint_seek_bar(g, static_cast<float>(S(12)), static_cast<float>(S(124)), static_cast<float>(S(412)), static_cast<float>(S(40)), snap, now_tick);
    paint_transport_buttons(g, static_cast<float>(S(116)), static_cast<float>(S(156)), snap);
    paint_volume_control(g, static_cast<float>(S(264)), static_cast<float>(S(292)), static_cast<float>(S(92)), static_cast<float>(S(156)), snap);

    if (core_->cfg.show_visualizer) {
        paint_visualizer_strip(g, static_cast<float>(S(12)), static_cast<float>(S(178)), static_cast<float>(S(412)), static_cast<float>(S(20)));
    }
    int vo_u = core_->cfg.show_visualizer ? 26 : 0;

    // Drawer Tabs (y = 180..204 + vo_u)
    auto draw_tab = [&](int id, DrawerTab t, int x, int tw, const wchar_t* label) {
        float fx = static_cast<float>(S(x));
        float fy = static_cast<float>(S(180 + vo_u));
        float fw = static_cast<float>(S(tw));
        float fh = static_cast<float>(S(24));
        bool active = (active_tab_ == t);
        Gdiplus::SolidBrush br_t(active ? pal::AccentTint() : (hover_btn_id_ == id ? pal::Hover() : pal::Surface()));
        fill_rounded_rect(g, br_t, fx, fy, fw, fh, static_cast<float>(S(6)));
        if (active) {
            Gdiplus::Pen pg(pal::AccentBorder(), 1.0f);
            draw_rounded_rect(g, pg, fx, fy, fw, fh, static_cast<float>(S(6)));
        }
        Gdiplus::SolidBrush br_lbl(active ? pal::AccentText() : pal::Sub());
        g.DrawString(label, -1, &f_tab, Gdiplus::RectF(fx, fy, fw, fh), &sf_center, &br_lbl);
        add_hit(id, fx, fy, fw, fh);
    };

    draw_tab(HIT_TAB_SEARCH, DrawerTab::Search, 12, 96, L"Поиск");
    draw_tab(HIT_TAB_QUEUE, DrawerTab::Queue, 116, 96, L"Очередь");
    draw_tab(HIT_TAB_LIBRARY, DrawerTab::Library, 220, 100, L"Плейлисты");
    draw_tab(HIT_TAB_DEVICES, DrawerTab::Devices, 328, 96, L"Устройства");

    if (active_tab_ == DrawerTab::None) return;

    Gdiplus::Pen pen_sep(pal::Border(), 1.0f);
    g.DrawLine(&pen_sep, static_cast<float>(S(12)), static_cast<float>(S(212 + vo_u)), static_cast<float>(S(424)), static_cast<float>(S(212 + vo_u)));

    auto draw_pill = [&](int id, int x, int y, int bw, int bh, const wchar_t* lbl, bool accent = false) {
        float fx = static_cast<float>(S(x));
        float fy = static_cast<float>(S(y));
        float fw = static_cast<float>(S(bw));
        float fh = static_cast<float>(S(bh));
        Gdiplus::SolidBrush br(accent ? (hover_btn_id_ == id ? pal::AccentHover() : pal::Accent())
                                      : (hover_btn_id_ == id ? pal::Hover() : pal::Surface()));
        fill_rounded_rect(g, br, fx, fy, fw, fh, static_cast<float>(S(6)));
        if (!accent) {
            draw_rounded_rect(g, pen_sep, fx, fy, fw, fh, static_cast<float>(S(6)));
        }
        Gdiplus::SolidBrush txt(accent ? pal::Deep() : pal::Text());
        g.DrawString(lbl, -1, &f_tab, Gdiplus::RectF(fx, fy, fw, fh), &sf_center, &txt);
        add_hit(id, fx, fy, fw, fh);
    };

    if (active_tab_ == DrawerTab::Search) {
        fill_rounded_rect(g, br_surface, S(12), S(220 + vo_u), S(308), S(28), S(6));
        draw_rounded_rect(g, pen_border, S(12), S(220 + vo_u), S(308), S(28), S(6));
        draw_history_button(g, S(328), S(220 + vo_u), S(28), hover_btn_id_ == HIT_HISTORY);
        add_hit(HIT_HISTORY, S(328), S(220 + vo_u), S(28), S(28));
        draw_pill(HIT_SEARCH_GO, 364, 220 + vo_u, 60, 28, L"Найти", true);
    } else if (active_tab_ == DrawerTab::Queue) {
        std::wstring hdr = L"Очередь (" + std::to_wstring(snap.queue.size()) + L")";
        g.DrawString(hdr.c_str(), -1, &f_tab,
                     Gdiplus::RectF(static_cast<float>(S(12)), static_cast<float>(S(220 + vo_u)), static_cast<float>(S(310)), static_cast<float>(S(28))),
                     &sf_left, &br_text);
        if (snap.queue.size() >= 2) draw_pill(HIT_EDIT_QUEUE, 232, 220 + vo_u, 100, 28, L"Порядок", false);
        draw_pill(HIT_REFRESH_LIST, 340, 220 + vo_u, 84, 28, L"Обновить", false);
    } else if (active_tab_ == DrawerTab::Library) {
        draw_pill(HIT_LIB_SAVED, 12, 220 + vo_u, 88, 28, L"Любимые", lib_sub_ == LibrarySub::SavedTracks);
        if (lib_sub_ == LibrarySub::SavedTracks) {
            draw_pill(HIT_PLAY_ALL_LIKED, 106, 220 + vo_u, 110, 28, L"Играть до 100", true);
        }
        draw_pill(HIT_LIB_PLAYLISTS, lib_sub_ == LibrarySub::SavedTracks ? 222 : 106, 220 + vo_u, 104, 28, L"Плейлисты", lib_sub_ == LibrarySub::Playlists);
        draw_pill(HIT_REFRESH_LIST, 340, 220 + vo_u, 84, 28, L"Обновить", false);
    } else if (active_tab_ == DrawerTab::Devices) {
        draw_pill(HIT_ACTIVATE_PC, 12, 220 + vo_u, 176, 28, L"Активировать этот ПК", true);
        draw_pill(HIT_RESTART_SOLOIST, 196, 220 + vo_u, 136, 28, L"Перезапуск Soloist", false);
        draw_pill(HIT_REFRESH_LIST, 340, 220 + vo_u, 84, 28, L"Обновить", false);
    }

    float list_x = static_cast<float>(S(12));
    float list_y = static_cast<float>(S(256 + vo_u));
    float list_w = static_cast<float>(S(412));
    float list_h = static_cast<float>(S(224));
    int row_h = S(44);

    std::vector<TrackItem> rows;
    std::vector<DeviceItem> devs;
    std::string status_msg;
    bool loading = false;
    int first_row = 0, content_h = 0;
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        loading = core_->drawer_loading;
        status_msg = core_->drawer_status;
        auto visible = [&](const auto& source, auto& dest) {
            content_h = int(source.size()) * row_h;
            list_max_scroll_ = std::max(0, content_h - int(list_h));
            list_scroll_ = std::clamp(list_scroll_, 0, list_max_scroll_);
            first_row = list_scroll_ / row_h;
            const int end = std::min(int(source.size()), (list_scroll_ + int(list_h) + row_h - 1) / row_h);
            dest.assign(source.begin() + first_row, source.begin() + end);
        };
        if (active_tab_ == DrawerTab::Search) visible(core_->search_items, rows);
        else if (active_tab_ == DrawerTab::Library) visible(core_->lib_items, rows);
        else if (active_tab_ == DrawerTab::Queue) visible(snap.queue, rows);
        else if (active_tab_ == DrawerTab::Devices) visible(core_->device_items, devs);
    }

    bool has_sb = (content_h > static_cast<int>(list_h));
    float eff_w = has_sb ? (list_w - S(12)) : list_w;

    Gdiplus::RectF clip_rc(list_x, list_y, eff_w, list_h);
    hit_clip = {LONG(list_x), LONG(list_y), LONG(list_x + eff_w), LONG(list_y + list_h)};
    g.SetClip(clip_rc);

    if (active_tab_ == DrawerTab::Devices) {
        if (devs.empty()) {
            std::wstring msg_w = loading ? L"Загрузка устройств..." : utf8_to_wide(status_msg.empty() ? "Нет устройств. Войдите в Spotify в Настройках" : status_msg);
            g.DrawString(msg_w.c_str(), -1, &f_sub, clip_rc, &sf_center, &br_muted);
        } else {
            for (int j = 0; j < int(devs.size()); ++j) {
                const int i = first_row + j;
                const auto& dev = devs[j];
                float ry = list_y + static_cast<float>(i * row_h - list_scroll_);
                if (hover_row_ == i || dev.is_active) {
                    Gdiplus::SolidBrush br_r(dev.is_active ? pal::AccentTint() : pal::Hover());
                    fill_rounded_rect(g, br_r, list_x, ry + 2, eff_w, static_cast<float>(row_h - 4), static_cast<float>(S(6)));
                }
                std::wstring dname = utf8_to_wide(dev.name + (dev.is_active ? " · Активно" : ""));
                std::wstring dtype = utf8_to_wide(dev.type + " · громкость " + std::to_string(dev.volume_percent) + "%");
                g.DrawString(dname.c_str(), -1, &f_tab, Gdiplus::RectF(list_x + S(8), ry + S(4), eff_w - S(16), static_cast<float>(S(18))), &sf_left, dev.is_active ? &br_accent_txt : &br_text);
                g.DrawString(dtype.c_str(), -1, &f_small, Gdiplus::RectF(list_x + S(8), ry + S(24), eff_w - S(16), static_cast<float>(S(16))), &sf_left, &br_muted);
                add_hit(HIT_ROW_DEVICE_BASE + i, list_x, ry, eff_w, static_cast<float>(row_h), dev.id);
            }
        }
    } else {
        if (rows.empty()) {
            std::wstring msg_w = loading ? L"Загрузка списка..." : utf8_to_wide(status_msg.empty()
                ? (active_tab_ == DrawerTab::Queue ? "Очередь пуста. Запустите любой трек" : "Ничего не найдено")
                : status_msg);
            g.DrawString(msg_w.c_str(), -1, &f_sub, clip_rc, &sf_center, &br_muted);
        } else {
            for (int j = 0; j < int(rows.size()); ++j) {
                const int i = first_row + j;
                float ry = list_y + static_cast<float>(i * row_h - list_scroll_);
                const auto& item = rows[j];
                bool is_cur = !item.uri.empty() && item.uri == snap.track_uri;
                if (hover_row_ == i || is_cur) {
                    Gdiplus::SolidBrush br_r(is_cur ? pal::AccentTint() : pal::Hover());
                    fill_rounded_rect(g, br_r, list_x, ry + 2, eff_w, static_cast<float>(row_h - 4), static_cast<float>(S(6)));
                }
                bool is_track = !item.is_playlist && item.uri.find(":track:") != std::string::npos;
                bool can_queue = !item.is_playlist && !item.uri.empty() && (active_tab_ != DrawerTab::Queue);

                float right_reserved = S(48);
                if (is_track) right_reserved += S(28);
                if (can_queue) right_reserved += S(28);
                float text_w = eff_w - S(16) - right_reserved;

                g.DrawString(utf8_to_wide(item.title.empty() ? item.uri : item.title).c_str(), -1, &f_tab,
                             Gdiplus::RectF(list_x + S(8), ry + S(4), text_w, static_cast<float>(S(18))),
                             &sf_left, is_cur ? &br_accent_txt : &br_text);
                g.DrawString(utf8_to_wide(item.subtitle).c_str(), -1, &f_small,
                             Gdiplus::RectF(list_x + S(8), ry + S(24), text_w, static_cast<float>(S(16))),
                             &sf_left, &br_muted);

                float rx = list_x + eff_w - S(6);
                if (can_queue) {
                    float qs = static_cast<float>(S(24));
                    rx -= qs;
                    float qy = ry + S(10);
                    fill_rounded_rect(g, br_surface, rx, qy, qs, qs, static_cast<float>(S(5)));
                    draw_vec_icon(g, VecIcon::Plus, rx + qs * 0.5f, qy + qs * 0.5f, static_cast<float>(S(12)),
                                  hover_btn_id_ == HIT_ROW_QUEUE_BASE + i ? pal::AccentHover() : pal::Accent(), static_cast<float>(S(1.6f)));
                    add_hit(HIT_ROW_QUEUE_BASE + i, rx, qy, qs, qs, item.uri);
                    rx -= S(4);
                }
                if (is_track) {
                    float ls = static_cast<float>(S(24));
                    rx -= ls;
                    float ly = ry + S(10);
                    bool liked = (item.is_liked == 1);
                    if (hover_btn_id_ == HIT_ROW_LIKE_BASE + i) {
                        fill_rounded_rect(g, br_surface, rx, ly, ls, ls, static_cast<float>(S(5)));
                    }
                    draw_vec_icon(g, liked ? VecIcon::HeartFilled : VecIcon::HeartOutline,
                                  rx + ls * 0.5f, ly + ls * 0.5f, static_cast<float>(S(13)),
                                  liked ? pal::Accent() : (hover_btn_id_ == HIT_ROW_LIKE_BASE + i ? pal::Text() : pal::Muted()),
                                  static_cast<float>(S(1.5f)));
                    add_hit(HIT_ROW_LIKE_BASE + i, rx, ly, ls, ls, item.uri);
                    rx -= S(4);
                }
                if (item.duration_ms > 0) {
                    std::wstring d_w = utf8_to_wide(format_ms(item.duration_ms));
                    g.DrawString(d_w.c_str(), -1, &f_small,
                                 Gdiplus::RectF(rx - S(38), ry + S(12), static_cast<float>(S(38)), static_cast<float>(S(18))),
                                 &sf_center, &br_muted);
                }
                add_hit(HIT_ROW_PLAY_BASE + i, list_x, ry, rx - list_x - S(2), static_cast<float>(row_h), item.uri);
            }
        }
    }
    g.ResetClip();
    paint_scrollbar(g, HIT_SCROLL_MAIN, list_x + list_w - S(6), list_y, list_h, content_h, static_cast<int>(list_h), list_scroll_, rc_main_scroll_);
}


} // namespace sl
