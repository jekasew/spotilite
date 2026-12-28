#include "draw.hpp"

namespace sl {

struct IndexedTrack {
    int orig_index = 0;
    TrackItem item;
};

void MainWindow::paint_full_mode(Gdiplus::Graphics& g, int w, int h, const PlayerSnapshot& snap, uint64_t now_tick) {
    // Clip the interactive regions as well as the graphics of partially visible rows.
    RECT hit_clip{0, 0, w, h};
    auto add_hit = [&](int id, float x, float y, float bw, float bh, const std::string& payload = {}, const std::string& aux = {}) {
        HitBox hb;
        hb.id = id;
        hb.rc = {static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + bw), static_cast<LONG>(y + bh)};
        if (!IntersectRect(&hb.rc, &hit_clip, &hb.rc)) return;
        hb.payload = payload;
        hb.aux = aux;
        hitboxes_.push_back(std::move(hb));
    };

    Gdiplus::SolidBrush br_bg(pal::Canvas());
    Gdiplus::SolidBrush br_sidebar(pal::Deep());
    Gdiplus::SolidBrush br_footer(pal::Footer());
    Gdiplus::SolidBrush br_surface(pal::Surface());
    Gdiplus::SolidBrush br_hover(pal::Hover());
    Gdiplus::SolidBrush br_text(pal::Text());
    Gdiplus::SolidBrush br_sub(pal::Sub());
    Gdiplus::SolidBrush br_muted(pal::Muted());
    Gdiplus::SolidBrush br_accent(pal::Accent());
    Gdiplus::SolidBrush br_accent_txt(pal::AccentText());
    Gdiplus::Pen pen_border(pal::Border(), 1.0f);

    int vo = viz_offset();
    g.FillRectangle(&br_bg, 0, 0, w, h);
    g.FillRectangle(&br_sidebar, 0, S(44), S(236), h - S(44) - S(84) - vo);
    g.FillRectangle(&br_footer, 0, h - S(84), w, S(84));

    g.DrawLine(&pen_border, 0.0f, static_cast<float>(S(44)), static_cast<float>(w), static_cast<float>(S(44)));
    g.DrawLine(&pen_border, static_cast<float>(S(236)), static_cast<float>(S(44)), static_cast<float>(S(236)), static_cast<float>(h - S(84) - vo));
    if (core_->cfg.show_visualizer) {
        g.DrawLine(&pen_border, 0.0f, static_cast<float>(h - S(84) - vo), static_cast<float>(w), static_cast<float>(h - S(84) - vo));
        paint_visualizer_strip(g, static_cast<float>(S(12)), static_cast<float>(h - S(84) - S(23)), static_cast<float>(S(896)), static_cast<float>(S(19)));
    }
    g.DrawLine(&pen_border, 0.0f, static_cast<float>(h - S(84)), static_cast<float>(w), static_cast<float>(h - S(84)));
    g.DrawRectangle(&pen_border, 0.5f, 0.5f, static_cast<float>(w) - 1.5f, static_cast<float>(h) - 1.5f);

    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_h1(&ff, static_cast<float>(S(18)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_title(&ff, static_cast<float>(S(14)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_sub(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_small(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_tab(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_lyric(&ff, static_cast<float>(S(15)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_lyric_act(&ff, static_cast<float>(S(16)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

    Gdiplus::StringFormat sf_left;
    sf_left.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_left.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_left.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sf_left.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    Gdiplus::StringFormat sf_center;
    sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    // --- Top Header (0..44) ---
    bool online = core_->cfg.remote_only_mode ? core_->api.is_signed_in() : snap.ws_connected;
    Gdiplus::SolidBrush br_dot(online ? (snap.authenticated ? pal::Accent() : pal::WarnFg()) : pal::Muted());
    g.FillEllipse(&br_dot, static_cast<float>(S(16)), static_cast<float>(S(18)), static_cast<float>(S(8)), static_cast<float>(S(8)));

    paint_memory(g);

    // Global Search input frame + Go
    fill_rounded_rect(g, br_surface, static_cast<float>(S(248)), static_cast<float>(S(8)), static_cast<float>(S(316)), static_cast<float>(S(28)), static_cast<float>(S(6)));
    draw_rounded_rect(g, pen_border, static_cast<float>(S(248)), static_cast<float>(S(8)), static_cast<float>(S(316)), static_cast<float>(S(28)), static_cast<float>(S(6)));
    {
        float gx = static_cast<float>(S(572));
        float gy = static_cast<float>(S(8));
        float gw = static_cast<float>(S(64));
        float gh = static_cast<float>(S(28));
        Gdiplus::SolidBrush bg(hover_btn_id_ == HIT_SEARCH_GO ? pal::AccentHover() : pal::Accent());
        fill_rounded_rect(g, bg, gx, gy, gw, gh, static_cast<float>(S(6)));
        Gdiplus::SolidBrush bd(pal::Deep());
        g.DrawString(L"Найти", -1, &f_tab, Gdiplus::RectF(gx, gy, gw, gh), &sf_center, &bd);
        add_hit(HIT_SEARCH_GO, gx, gy, gw, gh);
    }

    // Mini mode switcher in header
    {
        float mx = static_cast<float>(S(692));
        float my = static_cast<float>(S(8));
        float mw = static_cast<float>(S(100));
        float mh = static_cast<float>(S(28));
        Gdiplus::SolidBrush bm(hover_btn_id_ == HIT_TOGGLE_MODE ? pal::Hover() : pal::AccentTint());
        fill_rounded_rect(g, bm, mx, my, mw, mh, static_cast<float>(S(6)));
        Gdiplus::Pen pm(pal::AccentBorder(), 1.0f);
        draw_rounded_rect(g, pm, mx, my, mw, mh, static_cast<float>(S(6)));
        draw_vec_icon(g, VecIcon::Collapse, mx + S(16), my + mh * 0.5f, static_cast<float>(S(12)), pal::AccentText(), static_cast<float>(S(1.5f)));
        g.DrawString(L"Мини", -1, &f_tab, Gdiplus::RectF(mx + S(24), my, mw - S(28), mh), &sf_center, &br_accent_txt);
        add_hit(HIT_TOGGLE_MODE, mx, my, mw, mh);
    }

    auto draw_hdr_btn = [&](int id, int x, VecIcon icon, bool active, bool danger = false) {
        float fx = static_cast<float>(S(x));
        float fy = static_cast<float>(S(10));
        float fs = static_cast<float>(S(24));
        if (hover_btn_id_ == id) {
            Gdiplus::SolidBrush bh(danger ? pal::Danger() : pal::Hover());
            fill_rounded_rect(g, bh, fx, fy, fs, fs, static_cast<float>(S(4)));
        }
        Gdiplus::Color ic = active ? pal::Accent() : (hover_btn_id_ == id && danger ? pal::Text() : pal::Sub());
        draw_vec_icon(g, icon, fx + fs * 0.5f, fy + fs * 0.5f, static_cast<float>(S(14)), ic, static_cast<float>(S(1.5f)));
        add_hit(id, fx, fy, fs, fs);
    };
    draw_history_button(g, S(638), S(10), S(24), hover_btn_id_ == HIT_HISTORY);
    add_hit(HIT_HISTORY, S(638), S(10), S(24), S(24));
    draw_hdr_btn(HIT_VISUALIZER, 664, VecIcon::RecWave, core_->cfg.show_visualizer);
    draw_hdr_btn(HIT_PIN, 800, VecIcon::Pin, core_->cfg.always_on_top);
    draw_hdr_btn(HIT_SETTINGS, 828, VecIcon::Gear, false);
    draw_hdr_btn(HIT_MINIMIZE, 856, VecIcon::Minimize, false);
    draw_hdr_btn(HIT_CLOSE, 884, VecIcon::Close, false, true);

    // --- Left Sidebar (0..236, y = 44..536) ---
    auto draw_nav = [&](int id, int y, VecIcon icon, const wchar_t* label, bool active) {
        float fx = static_cast<float>(S(12));
        float fy = static_cast<float>(S(y));
        float fw = static_cast<float>(S(212));
        float fh = static_cast<float>(S(30));
        if (active || hover_btn_id_ == id) {
            Gdiplus::SolidBrush bn(active ? pal::AccentTint() : pal::Hover());
            fill_rounded_rect(g, bn, fx, fy, fw, fh, static_cast<float>(S(6)));
        }
        if (active) {
            g.FillRectangle(&br_accent, fx, fy + S(6), static_cast<float>(S(3)), fh - S(12));
        }
        draw_vec_icon(g, icon, fx + S(18), fy + fh * 0.5f, static_cast<float>(S(14)),
                      active ? pal::AccentText() : pal::Muted(), static_cast<float>(S(1.5f)));
        Gdiplus::SolidBrush bl(active ? pal::AccentText() : pal::Sub());
        g.DrawString(label, -1, &f_tab, Gdiplus::RectF(fx + S(34), fy, fw - S(42), fh), &sf_left, &bl);
        add_hit(id, fx, fy, fw, fh);
    };

    draw_nav(HIT_FULL_NAV_SEARCH,  52,  VecIcon::Search,       L"Поиск",         full_section_ == FullSection::Search);
    draw_nav(HIT_FULL_NAV_REC,     84,  VecIcon::RecWave,      L"Рекомендации",  full_section_ == FullSection::Recommendations);
    draw_nav(HIT_FULL_NAV_LIKED,   116, VecIcon::HeartOutline, L"Любимые треки", full_section_ == FullSection::Liked);
    draw_nav(HIT_FULL_NAV_QUEUE,   148, VecIcon::QueueList,    L"Очередь",       full_section_ == FullSection::Queue);
    draw_nav(HIT_FULL_NAV_DEVICES, 180, VecIcon::Devices,      L"Устройства",    full_section_ == FullSection::Devices);
    draw_nav(HIT_FULL_NAV_LYRICS,  212, VecIcon::Lyrics,       L"Текст песни",   full_section_ == FullSection::Lyrics);

    g.DrawLine(&pen_border, static_cast<float>(S(12)), static_cast<float>(S(250)), static_cast<float>(S(224)), static_cast<float>(S(250)));
    g.DrawString(L"Мои плейлисты", -1, &f_small,
                 Gdiplus::RectF(static_cast<float>(S(14)), static_cast<float>(S(258)), static_cast<float>(S(180)), static_cast<float>(S(20))),
                 &sf_left, &br_muted);
    {
        float rx = static_cast<float>(S(202));
        float ry = static_cast<float>(S(256));
        float rs = static_cast<float>(S(22));
        if (hover_btn_id_ == HIT_FULL_REFRESH_PLAYLISTS) fill_rounded_rect(g, br_hover, rx, ry, rs, rs, static_cast<float>(S(4)));
        draw_vec_icon(g, VecIcon::Refresh, rx + rs * 0.5f, ry + rs * 0.5f, static_cast<float>(S(13)),
                      hover_btn_id_ == HIT_FULL_REFRESH_PLAYLISTS ? pal::Text() : pal::Muted(), static_cast<float>(S(1.5f)));
        add_hit(HIT_FULL_REFRESH_PLAYLISTS, rx, ry, rs, rs);
    }

    const int sb_x = S(8), sb_y = S(284), sb_w = S(220), sb_h = S(244) - vo;
    const int p_row_h = S(32), row_h = S(44), l_row_h = S(32);
    const bool lyrics = full_section_ == FullSection::Lyrics;
    const bool rec = full_section_ == FullSection::Recommendations;
    const bool wave = rec && rec_sub_ == RecSub::Wave;
    const bool queue = full_section_ == FullSection::Queue;
    const bool filter_visible = full_section_ == FullSection::Liked || full_section_ == FullSection::Playlist ||
                                full_section_ == FullSection::Album || queue || full_section_ == FullSection::Search;
    const float lx = float(S(248)), lw = float(S(660));
    const float ly = float(S(rec ? 124 : lyrics ? 112 : 92));
    const float lh = float(S(rec ? 404 : lyrics ? 416 : 436) - vo);
    const int view_h = int(lh);

    // The worker threads own their results. Copy only the visible rows while the list is locked.
    std::vector<TrackItem> playlists;
    std::vector<IndexedTrack> rows;
    std::vector<DeviceItem> devs;
    std::vector<LyricLine> lines;
    std::string header_title, context_uri, status_msg, filter_q, playlist_status;
    std::string lyrics_note, lyrics_error;
    bool instrumental = false, lyrics_loading = false, main_loading = false;
    bool pl_loading = false, pl_more = false, show_more = false;
    int playlist_count = 0, first_playlist = 0, sb_content_h = 0;
    int raw_count = 0, filtered_count = 0, first_row = 0, active_idx = -1, content_h = 0;
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        pl_loading = core_->full_playlists_loading;
        pl_more = core_->full_playlists_has_more;
        playlist_status = core_->full_playlists_status;
        playlist_count = int(core_->full_playlists.size());
        sb_content_h = (playlist_count + int(pl_more) + int(!playlist_status.empty())) * p_row_h;
        sb_max_scroll_ = std::max(0, sb_content_h - sb_h);
        sidebar_scroll_ = std::clamp(sidebar_scroll_, 0, sb_max_scroll_);
        first_playlist = std::min(playlist_count, sidebar_scroll_ / p_row_h);
        const int end_playlist = std::min(playlist_count, (sidebar_scroll_ + sb_h + p_row_h - 1) / p_row_h);
        playlists.assign(core_->full_playlists.begin() + first_playlist, core_->full_playlists.begin() + end_playlist);
        main_loading = core_->full_loading;
        context_uri = core_->full_context_uri;
        status_msg = core_->full_status;
        header_title = core_->full_header_title;
        if (filter_visible) filter_q = core_->full_filter_query;
        if (lyrics) {
            const auto& data = core_->full_lyrics;
            lyrics_note = data.source_note;
            lyrics_error = data.error;
            instrumental = data.instrumental;
            lyrics_loading = core_->full_lyrics_loading;
            content_h = int(data.lines.size()) * l_row_h;
            list_max_scroll_ = std::max(0, content_h - view_h);
            if (data.synced) {
                const auto pos = snap.interpolated_position_ms(now_tick) + 250;
                for (int i = 0; i < int(data.lines.size()); ++i) {
                    const auto time = data.lines[i].time_ms;
                    if (time >= 0 && time <= pos) active_idx = i;
                }
            }
            if (active_idx >= 0 && active_idx != lyrics_last_active_idx_ && !dragging_main_scroll_) {
                lyrics_last_active_idx_ = active_idx;
                list_scroll_ = active_idx * l_row_h - int(lh * 0.42f);
            }
            list_scroll_ = std::clamp(list_scroll_, 0, list_max_scroll_);
            first_row = list_scroll_ / l_row_h;
            const int end = std::min(int(data.lines.size()), (list_scroll_ + view_h + l_row_h - 1) / l_row_h);
            lines.assign(data.lines.begin() + first_row, data.lines.begin() + end);
        } else if (full_section_ == FullSection::Devices) {
            devs = core_->device_items;
            content_h = int(devs.size()) * row_h;
            list_max_scroll_ = std::max(0, content_h - view_h);
            list_scroll_ = std::clamp(list_scroll_, 0, list_max_scroll_);
        } else {
            const auto& source = queue || wave ? snap.queue : full_section_ == FullSection::Search
                                 ? core_->search_items : core_->full_main_items;
            raw_count = int(source.size());
            const bool mapped = wave || !filter_q.empty();
            auto& map = render_cache_.filter;
            const auto revision = (queue || wave) ? snap.queue_revision : core_->list_revision.load();
            if (mapped && (map.section != int(full_section_) || map.subsection != int(rec_sub_) ||
                           map.revision != revision || map.count != source.size() || map.query != filter_q)) {
                map.indices.clear();
                for (int i = 0; i < raw_count; ++i) {
                    const auto& item = source[i];
                    if (wave ? item.source == "autoplay" : (utf8_contains_icase(item.title, filter_q) ||
                        utf8_contains_icase(item.subtitle, filter_q) || utf8_contains_icase(item.album, filter_q))) {
                        map.indices.push_back(i);
                    }
                }
                map.section = int(full_section_);
                map.subsection = int(rec_sub_);
                map.revision = revision;
                map.count = source.size();
                map.query = filter_q;
            }
            filtered_count = mapped ? int(map.indices.size()) : raw_count;
            show_more = core_->full_has_more && filter_q.empty() && (full_section_ == FullSection::Liked ||
                        full_section_ == FullSection::Playlist || full_section_ == FullSection::Album);
            content_h = (filtered_count + int(show_more)) * row_h;
            list_max_scroll_ = std::max(0, content_h - view_h);
            list_scroll_ = std::clamp(list_scroll_, 0, list_max_scroll_);
            first_row = list_scroll_ / row_h;
            const int end = std::min(filtered_count, (list_scroll_ + view_h + row_h - 1) / row_h);
            rows.reserve(std::max(0, end - first_row));
            for (int i = first_row; i < end; ++i) {
                const int idx = mapped ? map.indices[i] : i;
                rows.push_back({wave ? i : idx, source[idx]});
            }
        }
    }

    // Scrollable playlist sidebar, including optional pagination and retry feedback.
    {
        const int eff_sb_w = sb_w - (sb_max_scroll_ > 0 ? S(10) : 0);
        hit_clip = {sb_x, sb_y, sb_x + eff_sb_w, sb_y + sb_h};
        g.SetClip(Gdiplus::Rect(sb_x, sb_y, eff_sb_w, sb_h));
        if (playlist_count == 0 && playlist_status.empty()) {
            const auto* message = pl_loading ? L"Загрузка..." : (core_->api.is_signed_in() ? L"Плейлисты не найдены" : L"Войдите в Spotify в настройках");
            g.DrawString(message, -1, &f_small, Gdiplus::RectF(sb_x + S(8), sb_y + S(8), eff_sb_w - S(16), S(28)), &sf_left, &br_muted);
        }
        for (int j = 0; j < int(playlists.size()); ++j) {
            const int i = first_playlist + j;
            const auto& playlist = playlists[j];
            const int ry = sb_y + i * p_row_h - sidebar_scroll_;
            const bool sel = full_section_ == FullSection::Playlist && playlist.uri == context_uri;
            if (sel || hover_sidebar_row_ == i) {
                Gdiplus::SolidBrush brp(sel ? pal::AccentTint() : pal::Hover());
                fill_rounded_rect(g, brp, sb_x + S(4), ry + 2, eff_sb_w - S(8), p_row_h - 4, S(6));
            }
            g.DrawString(utf8_to_wide(playlist.title).c_str(), -1, &f_sub,
                         Gdiplus::RectF(sb_x + S(12), ry + S(2), eff_sb_w - S(20), p_row_h - 4),
                         &sf_left, sel ? &br_accent_txt : &br_text);
            add_hit(HIT_SIDEBAR_PL_BASE + i, sb_x, ry, eff_sb_w, p_row_h, playlist.uri, playlist.title);
        }
        int y = sb_y + playlist_count * p_row_h - sidebar_scroll_;
        if (!playlist_status.empty()) {
            Gdiplus::SolidBrush error(pal::ErrFg());
            g.DrawString(utf8_to_wide(playlist_status).c_str(), -1, &f_small,
                         Gdiplus::RectF(sb_x + S(8), y, eff_sb_w - S(16), p_row_h), &sf_left, &error);
            y += p_row_h;
        }
        if (pl_more && y < sb_y + sb_h) {
            if (hover_btn_id_ == HIT_MORE_PLAYLISTS) fill_rounded_rect(g, br_hover, sb_x + S(4), y + 2, eff_sb_w - S(8), p_row_h - 4, S(6));
            const auto* label = pl_loading ? L"Загрузка..." : playlist_status.empty() ? L"Ещё" : L"Повторить";
            g.DrawString(label, -1, &f_tab, Gdiplus::RectF(sb_x, y, eff_sb_w, p_row_h), &sf_center, &br_accent_txt);
            if (!pl_loading) add_hit(HIT_MORE_PLAYLISTS, sb_x, y, eff_sb_w, p_row_h);
        }
        g.ResetClip();
        hit_clip = {0, 0, w, h};
        paint_scrollbar(g, HIT_SCROLL_SIDEBAR, sb_x + sb_w - S(6), sb_y, sb_h, sb_content_h, sb_h, sidebar_scroll_, rc_sb_scroll_);
    }

    // --- Main Content Area (x = 248..908, y = 44..536) ---
    auto draw_pill = [&](int id, float fx, float fy, float fw, float fh, const wchar_t* lbl, bool accent = false) {
        Gdiplus::SolidBrush br(accent ? (hover_btn_id_ == id ? pal::AccentHover() : pal::Accent())
                                      : (hover_btn_id_ == id ? pal::Hover() : pal::Surface()));
        fill_rounded_rect(g, br, fx, fy, fw, fh, static_cast<float>(S(6)));
        if (!accent) draw_rounded_rect(g, pen_border, fx, fy, fw, fh, static_cast<float>(S(6)));
        Gdiplus::SolidBrush txt(accent ? pal::Deep() : pal::Text());
        g.DrawString(lbl, -1, &f_tab, Gdiplus::RectF(fx, fy, fw, fh), &sf_center, &txt);
        add_hit(id, fx, fy, fw, fh);
    };

    float title_x = static_cast<float>(S(248));
    if (can_go_back_to_search_ && (full_section_ == FullSection::Playlist || full_section_ == FullSection::Album)) {
        draw_pill(HIT_FULL_BACK_SEARCH, title_x, static_cast<float>(S(52)), static_cast<float>(S(76)), static_cast<float>(S(28)), L"Назад", false);
        title_x += S(84);
    }

    if (header_title.empty()) {
        if (full_section_ == FullSection::Search) header_title = "Поиск треков, альбомов и плейлистов";
        else if (full_section_ == FullSection::Recommendations) header_title = "Рекомендации";
        else if (full_section_ == FullSection::Liked) header_title = "Любимые треки";
        else if (queue) header_title = "Очередь (" + std::to_string(raw_count) + ")";
        else if (full_section_ == FullSection::Devices) header_title = "Устройства Spotify Connect";
        else if (full_section_ == FullSection::Lyrics) header_title = snap.track_name.empty() ? "Текст песни" : snap.track_name;
    }

    const float filter_x = float(S(full_section_ == FullSection::Liked || queue || !context_uri.empty() ? 536 : 668));
    float max_title_w = filter_visible ? filter_x - title_x - S(8) : static_cast<float>(S(410));
    g.DrawString(utf8_to_wide(header_title).c_str(), -1, &f_h1,
                 Gdiplus::RectF(title_x, static_cast<float>(S(52)), max_title_w, static_cast<float>(S(28))),
                 &sf_left, &br_text);

    if (filter_visible) {
        float fx = filter_x;
        fill_rounded_rect(g, br_surface, fx, static_cast<float>(S(52)), static_cast<float>(S(152)), static_cast<float>(S(28)), static_cast<float>(S(6)));
        draw_rounded_rect(g, pen_border, fx, static_cast<float>(S(52)), static_cast<float>(S(152)), static_cast<float>(S(28)), static_cast<float>(S(6)));
    }

    if (full_section_ == FullSection::Devices) {
        if (snap.soloist_expired) {
            draw_pill(HIT_UPDATE_SOLOIST, static_cast<float>(S(416)), static_cast<float>(S(52)), static_cast<float>(S(136)), static_cast<float>(S(28)),
                      updating_soloist_.load() ? L"Обновление..." : L"Обновить Soloist", true);
        }
        draw_pill(HIT_ACTIVATE_PC, static_cast<float>(S(560)), static_cast<float>(S(52)), static_cast<float>(S(156)), static_cast<float>(S(28)), L"Включить этот ПК", !snap.soloist_expired);
        draw_pill(HIT_RESTART_SOLOIST, static_cast<float>(S(724)), static_cast<float>(S(52)), static_cast<float>(S(96)), static_cast<float>(S(28)), L"Рестарт", false);
        draw_pill(HIT_FULL_REFRESH_MAIN, static_cast<float>(S(828)), static_cast<float>(S(52)), static_cast<float>(S(80)), static_cast<float>(S(28)), L"Обновить", false);
    } else if (full_section_ == FullSection::Recommendations) {
        if (rec_sub_ == RecSub::Wave && !snap.track_uri.empty()) {
            draw_pill(HIT_REC_START_WAVE, static_cast<float>(S(668)), static_cast<float>(S(52)), static_cast<float>(S(152)), static_cast<float>(S(28)), L"Волна от трека", true);
        }
        draw_pill(HIT_FULL_REFRESH_MAIN, static_cast<float>(S(828)), static_cast<float>(S(52)), static_cast<float>(S(80)), static_cast<float>(S(28)),
                  rec_sub_ == RecSub::TasteMix ? L"Новый микс" : L"Обновить", rec_sub_ == RecSub::TasteMix);

        draw_pill(HIT_REC_WAVE,  static_cast<float>(S(248)), static_cast<float>(S(88)), static_cast<float>(S(136)), static_cast<float>(S(26)), L"Волна (Autoplay)", rec_sub_ == RecSub::Wave);
        draw_pill(HIT_REC_TASTE, static_cast<float>(S(392)), static_cast<float>(S(88)), static_cast<float>(S(140)), static_cast<float>(S(26)), L"По вашим вкусам", rec_sub_ == RecSub::TasteMix);
        draw_pill(HIT_REC_TOP,   static_cast<float>(S(540)), static_cast<float>(S(88)), static_cast<float>(S(136)), static_cast<float>(S(26)), L"Топ и недавнее", rec_sub_ == RecSub::TopAndRecent);
        if (!status_msg.empty() && filtered_count > 0) {
            g.DrawString(utf8_to_wide(status_msg).c_str(), -1, &f_small,
                         Gdiplus::RectF(static_cast<float>(S(684)), static_cast<float>(S(90)), static_cast<float>(S(224)), static_cast<float>(S(22))),
                         &sf_left, &br_muted);
        }
    } else if (full_section_ == FullSection::Lyrics) {
        draw_pill(HIT_LYRICS_REFRESH, static_cast<float>(S(804)), static_cast<float>(S(52)), static_cast<float>(S(104)), static_cast<float>(S(28)), L"Обновить текст", false);
        std::string meta = snap.artist_name;
        if (!lyrics_note.empty()) {
            if (!meta.empty()) meta += " · ";
            meta += lyrics_note;
        }
        if (!meta.empty()) {
            g.DrawString(utf8_to_wide(meta).c_str(), -1, &f_small,
                         Gdiplus::RectF(static_cast<float>(S(248)), static_cast<float>(S(84)), static_cast<float>(S(656)), static_cast<float>(S(20))),
                         &sf_left, &br_muted);
        }
    } else {
        if (queue) {
            draw_pill(HIT_EDIT_QUEUE, S(696), S(52), S(124), S(28), L"Порядок", true);
        } else if (full_section_ == FullSection::Liked) {
            draw_pill(HIT_PLAY_ALL_LIKED, S(696), S(52), S(124), S(28), L"Играть до 100", true);
        } else if (!context_uri.empty() && (full_section_ == FullSection::Playlist || full_section_ == FullSection::Album)) {
            draw_pill(HIT_FULL_PLAY_CONTEXT, static_cast<float>(S(696)), static_cast<float>(S(52)), static_cast<float>(S(124)), static_cast<float>(S(28)), L"Играть всё", true);
        }
        draw_pill(HIT_FULL_REFRESH_MAIN, static_cast<float>(S(828)), static_cast<float>(S(52)), static_cast<float>(S(80)), static_cast<float>(S(28)), L"Обновить", false);
    }

    // List / lyrics viewport
    const float eff_w = list_max_scroll_ > 0 ? lw - S(12) : lw;
    hit_clip = {LONG(lx), LONG(ly), LONG(lx + eff_w), LONG(ly + lh)};
    g.SetClip(Gdiplus::RectF(lx, ly, eff_w, lh));
    if (lyrics) {
        if (lyrics_loading) {
            g.DrawString(L"Загрузка текста песни из LRCLIB...", -1, &f_sub, Gdiplus::RectF(lx, ly, eff_w, lh), &sf_center, &br_muted);
        } else if (snap.track_name.empty()) {
            g.DrawString(L"Включите любой трек, чтобы увидеть текст песни", -1, &f_sub, Gdiplus::RectF(lx, ly, eff_w, lh), &sf_center, &br_muted);
        } else if (instrumental && lines.empty()) {
            g.DrawString(L"Инструментальная композиция без текста", -1, &f_sub, Gdiplus::RectF(lx, ly, eff_w, lh), &sf_center, &br_muted);
        } else if (lines.empty()) {
            std::wstring em = utf8_to_wide(lyrics_error.empty() ? "Текст не найден. Нажмите «Обновить текст»" : lyrics_error);
            g.DrawString(em.c_str(), -1, &f_sub, Gdiplus::RectF(lx, ly, eff_w, lh), &sf_center, &br_muted);
        } else {
            for (int j = 0; j < int(lines.size()); ++j) {
                const int i = first_row + j;
                const auto& line = lines[j];
                float ry = ly + static_cast<float>(i * l_row_h - list_scroll_);
                bool active = (i == active_idx);
                if (active) {
                    Gdiplus::SolidBrush ba(pal::AccentTint());
                    fill_rounded_rect(g, ba, lx, ry + 2, eff_w, static_cast<float>(l_row_h - 4), static_cast<float>(S(6)));
                } else if (hover_row_ == i && line.time_ms >= 0) {
                    fill_rounded_rect(g, br_hover, lx, ry + 2, eff_w, static_cast<float>(l_row_h - 4), static_cast<float>(S(6)));
                }
                std::wstring line_w = line.text.empty() ? L"· · ·" : utf8_to_wide(line.text);
                if (line.time_ms >= 0) {
                    g.DrawString(utf8_to_wide(format_ms(line.time_ms)).c_str(), -1, &f_small,
                                 Gdiplus::RectF(lx + S(8), ry, static_cast<float>(S(44)), static_cast<float>(l_row_h)),
                                 &sf_left, active ? &br_accent_txt : &br_muted);
                    add_hit(HIT_LYRIC_SEEK_BASE + i, lx, ry, eff_w, static_cast<float>(l_row_h), std::to_string(line.time_ms));
                }
                float txt_x = line.time_ms >= 0 ? (lx + S(56)) : (lx + S(12));
                g.DrawString(line_w.c_str(), -1, active ? &f_lyric_act : &f_lyric,
                             Gdiplus::RectF(txt_x, ry, eff_w - (txt_x - lx) - S(8), static_cast<float>(l_row_h)),
                             &sf_left, active ? &br_accent_txt : (i < active_idx ? &br_muted : &br_text));
            }
        }
    } else if (full_section_ == FullSection::Devices) {
        if (devs.empty()) {
            std::wstring m = main_loading ? L"Загрузка устройств..." : utf8_to_wide(status_msg.empty() ? "Нет устройств. Войдите в Spotify в Настройках" : status_msg);
            g.DrawString(m.c_str(), -1, &f_sub, Gdiplus::RectF(lx, ly, eff_w, lh), &sf_center, &br_muted);
        } else {
            for (int i = 0; i < static_cast<int>(devs.size()); ++i) {
                float ry = ly + static_cast<float>(i * row_h - list_scroll_);
                if (ry + row_h < ly || ry > ly + lh) continue;
                if (hover_row_ == i || devs[i].is_active) {
                    Gdiplus::SolidBrush br_d(devs[i].is_active ? pal::AccentTint() : pal::Hover());
                    fill_rounded_rect(g, br_d, lx, ry + 2, eff_w, static_cast<float>(row_h - 4), static_cast<float>(S(6)));
                }
                std::wstring dn = utf8_to_wide(devs[i].name + (devs[i].is_active ? " · Активно" : ""));
                std::wstring dt = utf8_to_wide(devs[i].type + " · громкость " + std::to_string(devs[i].volume_percent) + "%");
                g.DrawString(dn.c_str(), -1, &f_title, Gdiplus::RectF(lx + S(12), ry + S(4), eff_w - S(24), static_cast<float>(S(18))), &sf_left, devs[i].is_active ? &br_accent_txt : &br_text);
                g.DrawString(dt.c_str(), -1, &f_small, Gdiplus::RectF(lx + S(12), ry + S(24), eff_w - S(24), static_cast<float>(S(16))), &sf_left, &br_muted);
                add_hit(HIT_ROW_DEVICE_BASE + i, lx, ry, eff_w, static_cast<float>(row_h), devs[i].id);
            }
        }
    } else {
        if (filtered_count == 0) {
            std::string empty_hint = "Список пуст";
            if (!filter_q.empty() && raw_count) empty_hint = "По фильтру ничего не найдено. Очистите поле справа";
            else if (full_section_ == FullSection::Search) empty_hint = "Введите запрос сверху и нажмите Enter";
            else if (full_section_ == FullSection::Queue) empty_hint = "Очередь пуста. Включите трек или нажмите + у любого трека";
            else if (full_section_ == FullSection::Recommendations && rec_sub_ == RecSub::Wave) {
                empty_hint = snap.track_uri.empty()
                    ? "Включите трек или перейдите во вкладку «По вашим вкусам»"
                    : "Сейчас играет плейлист. Нажмите «Волна от трека» или откройте «По вашим вкусам»";
            }
            std::wstring m = main_loading ? L"Загрузка списка..." : utf8_to_wide(status_msg.empty() ? empty_hint : status_msg);
            g.DrawString(m.c_str(), -1, &f_sub, Gdiplus::RectF(lx, ly, eff_w, lh), &sf_center, &br_muted);
        } else {
            for (int j = 0; j < int(rows.size()); ++j) {
                const int vi = first_row + j;
                float ry = ly + static_cast<float>(vi * row_h - list_scroll_);
                const auto& [orig_idx, item] = rows[j];
                bool is_cur = !item.uri.empty() && item.uri == snap.track_uri;
                if (hover_row_ == orig_idx || is_cur) {
                    Gdiplus::SolidBrush br_r(is_cur ? pal::AccentTint() : pal::Hover());
                    fill_rounded_rect(g, br_r, lx, ry + 2, eff_w, static_cast<float>(row_h - 4), static_cast<float>(S(6)));
                }

                // Index column
                g.DrawString(std::to_wstring(orig_idx + 1).c_str(), -1, &f_small,
                             Gdiplus::RectF(lx + S(4), ry + S(12), static_cast<float>(S(26)), static_cast<float>(S(18))),
                             &sf_center, is_cur ? &br_accent_txt : &br_muted);

                // Lazy 32x32 row cover thumbnail (drawn only in Full Mode)
                float thumb_x = lx + S(32);
                float thumb_s = static_cast<float>(S(32));
                float thumb_y = ry + S(6);
                Gdiplus::Bitmap* tbmp = find_or_request_thumb(item.cover_url);
                {
                    Gdiplus::GraphicsPath tclip;
                    add_rounded_rect(tclip, thumb_x, thumb_y, thumb_s, thumb_s, static_cast<float>(S(4)));
                    g.SetClip(&tclip, Gdiplus::CombineModeIntersect);
                    if (tbmp) {
                        g.DrawImage(tbmp, thumb_x, thumb_y, thumb_s, thumb_s);
                    } else {
                        g.FillRectangle(&br_surface, thumb_x, thumb_y, thumb_s, thumb_s);
                        draw_vec_icon(g, VecIcon::MusicNote, thumb_x + thumb_s * 0.5f, thumb_y + thumb_s * 0.5f, static_cast<float>(S(14)), pal::Muted(), static_cast<float>(S(1.4f)));
                    }
                    g.SetClip(Gdiplus::RectF(lx, ly, eff_w, lh));
                }

                // Title + Subtitle
                g.DrawString(utf8_to_wide(item.title.empty() ? item.uri : item.title).c_str(), -1, &f_title,
                             Gdiplus::RectF(lx + S(72), ry + S(4), static_cast<float>(S(292)), static_cast<float>(S(18))),
                             &sf_left, is_cur ? &br_accent_txt : &br_text);
                g.DrawString(utf8_to_wide(item.subtitle).c_str(), -1, &f_small,
                             Gdiplus::RectF(lx + S(72), ry + S(24), static_cast<float>(S(292)), static_cast<float>(S(16))),
                             &sf_left, &br_muted);

                // Album or Context Badge
                if (!item.album.empty()) {
                    g.DrawString(utf8_to_wide(item.album).c_str(), -1, &f_small,
                                 Gdiplus::RectF(lx + S(372), ry + S(12), static_cast<float>(S(144)), static_cast<float>(S(18))),
                                 &sf_left, &br_muted);
                } else if (item.is_playlist) {
                    std::wstring badge = is_album_uri(item.uri) ? L"Открыть альбом" : L"Открыть плейлист";
                    g.DrawString(badge.c_str(), -1, &f_small,
                                 Gdiplus::RectF(lx + S(372), ry + S(12), static_cast<float>(S(144)), static_cast<float>(S(18))),
                                 &sf_left, &br_accent_txt);
                }

                float rx = lx + eff_w - S(8);
                if (item.is_playlist) {
                    float ps = static_cast<float>(S(26));
                    rx -= ps;
                    float py = ry + S(9);
                    fill_rounded_rect(g, br_surface, rx, py, ps, ps, static_cast<float>(S(5)));
                    draw_vec_icon(g, VecIcon::Play, rx + ps * 0.5f, py + ps * 0.5f, static_cast<float>(S(12)),
                                  hover_btn_id_ == HIT_ROW_PLAY_BASE + orig_idx ? pal::AccentHover() : pal::Accent(), static_cast<float>(S(1.5f)));
                    add_hit(HIT_ROW_PLAY_BASE + orig_idx, rx, py, ps, ps, item.uri);
                    add_hit(HIT_ROW_OPEN_BASE + orig_idx, lx, ry, rx - lx - S(4), static_cast<float>(row_h), item.uri, item.title + "\n" + item.cover_url);
                } else {
                    bool can_queue = !item.uri.empty() && (full_section_ != FullSection::Queue);
                    bool is_track = item.uri.find(":track:") != std::string::npos;
                    if (can_queue) {
                        float qs = static_cast<float>(S(26));
                        rx -= qs;
                        float qy = ry + S(9);
                        fill_rounded_rect(g, br_surface, rx, qy, qs, qs, static_cast<float>(S(5)));
                        draw_vec_icon(g, VecIcon::Plus, rx + qs * 0.5f, qy + qs * 0.5f, static_cast<float>(S(12)),
                                      hover_btn_id_ == HIT_ROW_QUEUE_BASE + orig_idx ? pal::AccentHover() : pal::Accent(), static_cast<float>(S(1.6f)));
                        add_hit(HIT_ROW_QUEUE_BASE + orig_idx, rx, qy, qs, qs, item.uri);
                        rx -= S(4);
                    }
                    if (is_track) {
                        float ls = static_cast<float>(S(26));
                        rx -= ls;
                        float lry = ry + S(9);
                        bool liked = (item.is_liked == 1);
                        if (hover_btn_id_ == HIT_ROW_LIKE_BASE + orig_idx) {
                            fill_rounded_rect(g, br_surface, rx, lry, ls, ls, static_cast<float>(S(5)));
                        }
                        draw_vec_icon(g, liked ? VecIcon::HeartFilled : VecIcon::HeartOutline,
                                      rx + ls * 0.5f, lry + ls * 0.5f, static_cast<float>(S(14)),
                                      liked ? pal::Accent() : (hover_btn_id_ == HIT_ROW_LIKE_BASE + orig_idx ? pal::Text() : pal::Muted()),
                                      static_cast<float>(S(1.5f)));
                        add_hit(HIT_ROW_LIKE_BASE + orig_idx, rx, lry, ls, ls, item.uri);
                        rx -= S(4);
                    }
                    if (item.duration_ms > 0) {
                        g.DrawString(utf8_to_wide(format_ms(item.duration_ms)).c_str(), -1, &f_small,
                                     Gdiplus::RectF(rx - S(42), ry + S(12), static_cast<float>(S(42)), static_cast<float>(S(18))),
                                     &sf_center, &br_muted);
                        rx -= S(44);
                    }
                    add_hit(HIT_ROW_PLAY_BASE + orig_idx, lx, ry, rx - lx, static_cast<float>(row_h), item.uri);
                }
            }

        }
        if (show_more) {
            const float ry = ly + float(filtered_count * row_h - list_scroll_);
            if (ry + row_h > ly && ry < ly + lh) {
                draw_pill(HIT_FULL_LOAD_MORE, lx + eff_w * 0.5f - S(96), ry + S(8), S(192), S(28),
                          main_loading ? L"Загрузка..." : L"Загрузить ещё (+50)", false);
            }
        }
    }
    g.ResetClip();
    hit_clip = {0, 0, w, h};
    paint_scrollbar(g, HIT_SCROLL_MAIN, lx + lw - S(6), ly, lh, content_h, view_h, list_scroll_, rc_main_scroll_);

    // --- Bottom Player Bar (y = h - 84 .. h) ---
    float fy = static_cast<float>(h - S(84));
    paint_cover_box(g, static_cast<float>(S(12)), fy + S(14), static_cast<float>(S(56)));

    if (!snap.track_name.empty()) {
        g.DrawString(utf8_to_wide(snap.track_name).c_str(), -1, &f_title,
                     Gdiplus::RectF(static_cast<float>(S(80)), fy + S(16), static_cast<float>(S(172)), static_cast<float>(S(20))),
                     &sf_left, &br_text);
        std::string sub = snap.artist_name.empty() ? snap.status_text : snap.artist_name;
        g.DrawString(utf8_to_wide(sub).c_str(), -1, &f_small,
                     Gdiplus::RectF(static_cast<float>(S(80)), fy + S(40), static_cast<float>(S(172)), static_cast<float>(S(18))),
                     &sf_left, &br_muted);

        float hx = static_cast<float>(S(256));
        float hy = fy + S(28);
        float hs = static_cast<float>(S(28));
        if (hover_btn_id_ == HIT_LIKE) fill_rounded_rect(g, br_hover, hx, hy, hs, hs, static_cast<float>(S(6)));
        draw_vec_icon(g, snap.is_liked == 1 ? VecIcon::HeartFilled : VecIcon::HeartOutline,
                      hx + hs * 0.5f, hy + hs * 0.5f, static_cast<float>(S(16)),
                      snap.is_liked == 1 ? pal::Accent() : (hover_btn_id_ == HIT_LIKE ? pal::Text() : pal::Muted()),
                      static_cast<float>(S(1.6f)));
        add_hit(HIT_LIKE, hx, hy, hs, hs);
    } else {
        g.DrawString(L"Нет активного трека", -1, &f_title,
                     Gdiplus::RectF(static_cast<float>(S(80)), fy + S(18), static_cast<float>(S(196)), static_cast<float>(S(20))),
                     &sf_left, &br_muted);
        g.DrawString(utf8_to_wide(snap.status_text).c_str(), -1, &f_small,
                     Gdiplus::RectF(static_cast<float>(S(80)), fy + S(42), static_cast<float>(S(196)), static_cast<float>(S(18))),
                     &sf_left, &br_muted);
    }

    paint_transport_buttons(g, static_cast<float>(S(472)), fy + S(26), snap);
    paint_seek_bar(g, static_cast<float>(S(304)), fy + S(60), static_cast<float>(S(336)), static_cast<float>(S(40)), snap, now_tick);
    paint_volume_control(g, static_cast<float>(S(664)), static_cast<float>(S(692)), static_cast<float>(S(96)), fy + S(42), snap);

    draw_pill(HIT_COMPACT, S(836), fy + S(28), S(72), S(28), L"Компакт", false);
}


} // namespace sl
