#pragma once

#include "shared_core.hpp"
#include "render_cache.hpp"
#include "player_extras.hpp"
#include "player_state.hpp"
#include "settings_dialog.hpp"
#include "audio_viz.hpp"
#include <objidl.h>
#include <gdiplus.h>
#include <commctrl.h>
#include <shellapi.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace sl {

class MainWindow {
public:
    MainWindow();
    ~MainWindow();

    bool create(HINSTANCE hInst, int nCmdShow, bool start_in_tray = false);
    HWND hwnd() const { return hwnd_; }
    HWND search_edit_hwnd() const { return ed_search_; }
    HWND filter_edit_hwnd() const { return ed_filter_; }
    HWND settings_hwnd() const { return settings_dlg_ ? settings_dlg_->hwnd() : nullptr; }
    void trigger_search_from_enter();
    void trigger_filter_escape();
    bool handle_window_keydown(WPARAM vk);

private:
    enum class ViewMode { Mini = 0, Full = 1, Compact = 2 };
    enum class DrawerTab { None = 0, Search = 1, Queue = 2, Library = 3, Devices = 4 };
    enum class LibrarySub { SavedTracks = 0, Playlists = 1 };
    enum class FullSection { Search = 0, Recommendations = 1, Liked = 2, Playlist = 3, Album = 4, Queue = 5, Devices = 6, Lyrics = 7 };
    enum class RecSub { Wave = 0, TasteMix = 1, TopAndRecent = 2 };

    struct HitBox {
        int id = 0;
        RECT rc{};
        std::string payload;
        std::string aux;
    };

    struct RowThumb {
        std::string url;
        std::unique_ptr<Gdiplus::Bitmap> bmp;
        uint64_t last_used = 0;
    };

    struct PendingThumb {
        uint64_t gen = 0;
        std::string url;
        std::vector<uint8_t> bytes;
    };

    struct ToastState {
        std::string text;
        int kind = 0; // 0 info, 1 success, 2 error, 3 warn
        uint64_t until_tick = 0;
    };

    HINSTANCE hinst_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND ed_search_ = nullptr;
    HWND ed_filter_ = nullptr;
    HWND hwnd_tooltip_ = nullptr;
    TOOLINFOW tt_info_{};
    int dpi_ = 96;

    std::shared_ptr<SharedCore> core_;
    std::unique_ptr<SettingsDialog> settings_dlg_;

    ViewMode view_mode_ = ViewMode::Mini;
    DrawerTab active_tab_ = DrawerTab::None;
    LibrarySub lib_sub_ = LibrarySub::SavedTracks;
    FullSection full_section_ = FullSection::Liked;
    RecSub rec_sub_ = RecSub::Wave;
    uint32_t rec_salt_ = 0;
    bool can_go_back_to_search_ = false;
    std::string active_album_cover_;
    std::string last_search_query_;

    RenderCache render_cache_;
    SleepTimer sleep_;
    LyricsOverlay lyrics_overlay_;
    QueueEditor queue_editor_;
    bool resizing_ = false;
    bool viz_timer_running_ = false;
    bool observing_playback_ = false;
    std::string hotkey_conflicts_;
    std::wstring tooltip_buffer_;
    std::string requested_cover_;
    uint64_t cover_retry_tick_ = 0;
    std::vector<std::pair<std::string, uint64_t>> failed_thumbs_;
    std::atomic<uint64_t> thumb_generation_{0};
    std::string enriching_uri_;
    int mini_x_ = -1;
    int mini_y_ = -1;

    bool hidden_to_tray_ = false;
    bool tray_added_ = false;
    NOTIFYICONDATAW nid_{};
    HICON tray_icon_ = nullptr;

    // Cover art & UI cache (mini keeps max 1 small bitmap; full keeps up to 24 small 32px row thumbs)
    std::string cover_loaded_url_;
    std::unique_ptr<Gdiplus::Bitmap> cover_bmp_;
    std::vector<RowThumb> row_thumbs_;
    std::vector<std::string> thumb_requested_urls_;
    std::mutex pending_thumbs_mtx_;
    std::vector<PendingThumb> pending_thumbs_;
    uint64_t thumb_use_seq_ = 0;

    // Toast feedback & updating state
    ToastState toast_;
    std::atomic<bool> updating_soloist_{false};

    // List scroll, scrollbar drag & hover/focus states
    int list_scroll_ = 0;
    int sidebar_scroll_ = 0;
    int list_max_scroll_ = 0;
    int sb_max_scroll_ = 0;
    RECT rc_main_scroll_{};
    RECT rc_sb_scroll_{};
    int hover_row_ = -1;
    int hover_sidebar_row_ = -1;
    int hover_btn_id_ = 0;
    int lyrics_last_active_idx_ = -1;
    int focused_btn_id_ = 0;
    bool keyboard_focus_visible_ = false;
    int last_tip_id_ = 0;

    // Drag states
    bool dragging_seek_ = false;
    int64_t drag_seek_ms_ = 0;
    bool dragging_vol_ = false;
    int drag_vol_ = 50;
    uint64_t last_vol_send_tick_ = 0;
    bool dragging_main_scroll_ = false;
    bool dragging_sb_scroll_ = false;
    int scroll_drag_anchor_y_ = 0;
    int scroll_drag_start_ = 0;

    // Private working set of this process, rounded exactly as displayed.
    int ui_ram_tenths_ = -1;
    bool memory_timer_running_ = false;
    bool sample_after_paint_ = false;
    uint64_t last_remote_poll_tick_ = 0;
    AudioVisualizer viz_;
    bool viz_had_motion_ = false;

    std::vector<HitBox> hitboxes_;
    HBRUSH br_edit_ = nullptr;
    HFONT font_edit_ = nullptr;

    int S(int px) const { return MulDiv(px, dpi_, 96); }
    int viz_offset() const { return core_->cfg.show_visualizer ? S(26) : 0; }
    int window_width() const { return S(view_mode_ == ViewMode::Full ? 920 : view_mode_ == ViewMode::Compact ? 320 : 436); }
    int window_height() const {
        if (view_mode_ == ViewMode::Compact) return S(64);
        if (view_mode_ == ViewMode::Full) return S(620);
        int base = (active_tab_ == DrawerTab::None) ? S(212) : S(492);
        return base + viz_offset();
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handle_msg(UINT msg, WPARAM wParam, LPARAM lParam);

    void init_tray();
    void remove_tray();
    void init_tooltip();
    void update_tooltip_for_hover(int hit_id);
    std::wstring tooltip_text_for_hit(int hit_id) const;
    void on_filter_changed();
    void register_hotkeys();
    void unregister_hotkeys();
    void apply_window_size(bool preserve_pos = true);
    void apply_topmost();
    void update_memory();
    void trim_working_set();
    void show_from_tray();
    void hide_to_tray();
    void show_tray_menu();
    void toggle_view_mode(bool open_lyrics = false);
    void toggle_compact();
    void show_history();
    void show_context_menu(POINT screen_point);
    void show_queue_editor();
    void toggle_lyrics_overlay();
    void update_overlay(const PlayerSnapshot& snap);
    void update_timers(bool playing);
    void set_sleep_timer(int minutes);
    void tick_sleep_timer();
    void remember_playlist(const std::string& uri, const std::string& title);
    void fit_to_desktop(int x, int y);
    void toggle_visualizer();
    void refresh_timers();
    void show_toast(const std::string& msg, int kind = 0, int duration_ms = 2800);
    void release_thumb_cache();
    Gdiplus::Bitmap* find_or_request_thumb(const std::string& url);

    RECT visualizer_rect() const;
    RECT memory_rect() const;
    void paint_memory(Gdiplus::Graphics& g) const;
    RECT progress_rect() const;
    void on_paint(HDC hdc, const RECT* dirty = nullptr);
    void paint_compact_mode(Gdiplus::Graphics& g, int w, int h, const PlayerSnapshot& snap, uint64_t now_tick);
    void paint_mini_mode(Gdiplus::Graphics& g, int w, int h, const PlayerSnapshot& snap, uint64_t now_tick);
    void paint_full_mode(Gdiplus::Graphics& g, int w, int h, const PlayerSnapshot& snap, uint64_t now_tick);
    void paint_seek_bar(Gdiplus::Graphics& g, float x, float y, float w, float time_w, const PlayerSnapshot& snap, uint64_t now_tick, bool record_hits = true);
    void paint_transport_buttons(Gdiplus::Graphics& g, float center_x, float center_y, const PlayerSnapshot& snap);
    void paint_volume_control(Gdiplus::Graphics& g, float mute_x, float bar_x, float bar_w, float center_y, const PlayerSnapshot& snap);
    void paint_cover_box(Gdiplus::Graphics& g, float x, float y, float size);
    void paint_scrollbar(Gdiplus::Graphics& g, int hit_id, float x, float y, float h, int content_h, int view_h, int scroll, RECT& track_rc_out);
    void paint_toast(Gdiplus::Graphics& g, int w, int bottom_y, uint64_t now_tick);
    void paint_visualizer_strip(Gdiplus::Graphics& g, float x, float y, float w, float h);
    void paint_focus_ring(Gdiplus::Graphics& g);

    void on_lbutton_down(int x, int y);
    void on_lbutton_up(int x, int y);
    void on_mouse_move(int x, int y);
    void on_mouse_wheel(int x, int y, int delta);
    void on_command_hit(int id, const std::string& payload, const std::string& aux);

    void toggle_tab(DrawerTab tab);
    void start_cover_fetch(const std::string& url);
    void start_track_enrichment(const std::string& uri, bool need_meta);
    void do_search(const std::string& query);
    void do_load_queue();
    void do_load_library(LibrarySub sub);
    void do_load_devices();
    void do_full_load_playlists(bool append = false);
    void do_full_load_liked(bool append = false);
    void do_full_load_recommendations();
    void do_full_load_lyrics();
    void do_full_open_playlist(const std::string& uri, const std::string& title, bool append = false, bool from_search = false);
    void do_full_open_album(const std::string& uri, const std::string& title, const std::string& cover_url, bool append = false, bool from_search = false);
    void do_update_soloist_inline();
    void do_activate_this_pc();
    void do_toggle_play();
    void do_next();
    void do_prev();
    void do_seek(int64_t ms);
    void do_volume(int vol);
    void do_shuffle();
    void do_repeat();
    void do_toggle_like();
    void do_toggle_row_like(const std::string& uri);
    void do_play_uri(const std::string& uri);
    void do_play_row(int row_index, const std::string& uri);
    void do_play_all_liked();
    void do_play_uris_batch(std::vector<std::string> uris, int offset_pos);
    void do_queue_uri(const std::string& uri);
    void do_poll_remote();
};

} // namespace sl
