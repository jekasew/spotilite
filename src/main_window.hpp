#pragma once

#include "shared_core.hpp"
#include "player_state.hpp"
#include "settings_dialog.hpp"
#include <objidl.h>
#include <gdiplus.h>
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

    bool create(HINSTANCE hInst, int nCmdShow);
    HWND hwnd() const { return hwnd_; }
    HWND search_edit_hwnd() const { return ed_search_; }
    void trigger_search_from_enter();

private:
    enum class ViewMode { Mini = 0, Full = 1 };
    enum class DrawerTab { None = 0, Search = 1, Queue = 2, Library = 3, Devices = 4 };
    enum class LibrarySub { SavedTracks = 0, Playlists = 1 };
    enum class FullSection { Search = 0, Recommendations = 1, Liked = 2, Playlist = 3, Album = 4, Queue = 5, Devices = 6 };
    enum class RecSub { Wave = 0, TasteMix = 1, TopAndRecent = 2 };

    struct HitBox {
        int id = 0;
        RECT rc{};
        std::string payload;
        std::string aux;
    };

    HINSTANCE hinst_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND ed_search_ = nullptr;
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

    int mini_x_ = -1;
    int mini_y_ = -1;

    bool hidden_to_tray_ = false;
    bool tray_added_ = false;
    NOTIFYICONDATAW nid_{};
    HICON tray_icon_ = nullptr;

    // Cover art & UI cache (only 1 small bitmap kept in memory)
    std::string cover_loaded_url_;
    std::unique_ptr<Gdiplus::Bitmap> cover_bmp_;

    // List scroll & hover states
    int list_scroll_ = 0;
    int sidebar_scroll_ = 0;
    int hover_row_ = -1;
    int hover_sidebar_row_ = -1;
    int hover_btn_id_ = 0;

    // Drag states
    bool dragging_seek_ = false;
    int64_t drag_seek_ms_ = 0;
    bool dragging_vol_ = false;
    int drag_vol_ = 50;
    uint64_t last_vol_send_tick_ = 0;

    // Live UI RAM readout
    double ui_ram_mb_ = 0.0;
    uint64_t last_ram_check_tick_ = 0;
    uint64_t last_remote_poll_tick_ = 0;

    std::vector<HitBox> hitboxes_;
    HBRUSH br_edit_ = nullptr;
    HFONT font_edit_ = nullptr;

    int S(int px) const { return MulDiv(px, dpi_, 96); }
    int window_width() const { return view_mode_ == ViewMode::Full ? S(920) : S(436); }
    int window_height() const {
        if (view_mode_ == ViewMode::Full) return S(620);
        return active_tab_ == DrawerTab::None ? S(208) : S(488);
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handle_msg(UINT msg, WPARAM wParam, LPARAM lParam);

    void init_tray();
    void remove_tray();
    void register_hotkeys();
    void unregister_hotkeys();
    void apply_window_size(bool preserve_pos = true);
    void apply_topmost();
    void trim_working_set();
    void show_from_tray();
    void hide_to_tray();
    void show_tray_menu();
    void toggle_view_mode();

    void on_paint(HDC hdc);
    void paint_mini_mode(Gdiplus::Graphics& g, int w, int h, const PlayerSnapshot& snap, uint64_t now_tick);
    void paint_full_mode(Gdiplus::Graphics& g, int w, int h, const PlayerSnapshot& snap, uint64_t now_tick);
    void paint_seek_bar(Gdiplus::Graphics& g, float x, float y, float w, float time_w, const PlayerSnapshot& snap, uint64_t now_tick);
    void paint_transport_buttons(Gdiplus::Graphics& g, float center_x, float center_y, const PlayerSnapshot& snap);
    void paint_volume_control(Gdiplus::Graphics& g, float mute_x, float bar_x, float bar_w, float center_y, const PlayerSnapshot& snap);
    void paint_cover_box(Gdiplus::Graphics& g, float x, float y, float size);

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
    void do_full_load_playlists();
    void do_full_load_liked(bool append = false);
    void do_full_load_recommendations();
    void do_full_open_playlist(const std::string& uri, const std::string& title, bool append = false, bool from_search = false);
    void do_full_open_album(const std::string& uri, const std::string& title, const std::string& cover_url, bool append = false, bool from_search = false);
    void do_activate_this_pc();
    void do_toggle_play();
    void do_next();
    void do_prev();
    void do_seek(int64_t ms);
    void do_volume(int vol);
    void do_shuffle();
    void do_repeat();
    void do_toggle_like();
    void do_play_uri(const std::string& uri);
    void do_play_row(int row_index, const std::string& uri);
    void do_play_all_liked();
    void do_play_uris_batch(std::vector<std::string> uris, int offset_pos);
    void do_queue_uri(const std::string& uri);
    void do_poll_remote();
};

} // namespace sl
