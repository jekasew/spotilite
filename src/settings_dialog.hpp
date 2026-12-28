#pragma once

#include "shared_core.hpp"
#include <array>
#include <atomic>
#include <functional>
#include <string>
#include <vector>
#include <windows.h>

namespace sl {

class SettingsDialog {
public:
    using SaveCallback = std::function<void(const AppConfig& new_cfg, bool restart_soloist)>;

    SettingsDialog(std::shared_ptr<SharedCore> core, SaveCallback on_save);
    ~SettingsDialog();

    void show(HWND parent);
    void cancel_pending();
    HWND hwnd() const { return hwnd_; }
    bool is_open() const { return hwnd_ != nullptr && IsWindow(hwnd_); }

private:
    std::shared_ptr<SharedCore> core_;
    SaveCallback on_save_;
    HWND hwnd_ = nullptr;
    int dpi_ = 96;
    int scale(int pixels) const { return MulDiv(pixels, dpi_, 96); }

    enum Page { Connection, Appearance, Shortcuts, LocalOnly, RemoteOnly, PageCount };
    std::array<std::vector<HWND>, PageCount> groups_;
    Page page_ = Connection;
    bool remote_ = false;
    int theme_ = 0;
    int viz_style_ = 0;
    bool clear_history_ = false;

    HWND ed_soloist_path_ = nullptr;
    HWND ed_soloist_key_ = nullptr;
    HWND ed_device_name_ = nullptr;
    HWND ed_client_id_ = nullptr;
    HWND chk_remember_ = nullptr;
    HWND lbl_api_ = nullptr;
    HWND chk_topmost_ = nullptr;
    HWND chk_tray_ = nullptr;
    HWND chk_trim_ = nullptr;
    HWND chk_autostart_ = nullptr;
    HWND chk_media_keys_ = nullptr;
    HWND chk_visualizer_ = nullptr;
    HWND lbl_oauth_status_ = nullptr;
    HWND lbl_dl_status_ = nullptr;
    HWND btn_download_ = nullptr;
    HWND btn_oauth_ = nullptr;

    std::array<HWND, 6> btn_hotkeys_{};
    std::array<std::string, 6> hotkey_specs_{};
    int capturing_hk_idx_ = -1;

    HBRUSH br_bg_ = nullptr;
    HBRUSH br_edit_ = nullptr;
    HFONT font_normal_ = nullptr;
    HFONT font_bold_ = nullptr;
    HFONT font_small_ = nullptr;

    struct PendingAction {
        std::atomic<bool> cancelled{false};
        std::atomic<bool> done{false};
        bool ok = false;
        std::string result;
    };
    std::shared_ptr<PendingAction> download_;
    std::shared_ptr<PendingAction> oauth_;

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK HotkeyBtnSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
    LRESULT handle_msg(UINT msg, WPARAM wParam, LPARAM lParam);
    void create_controls(HWND hwnd);
    void release_controls();
    void show_page(Page page);
    void check_pending();
    void update_oauth_label();
    void update_hotkey_buttons();
    void on_browse_soloist();
    void on_download_soloist();
    void on_oauth_click();
    void on_save_click();
};

} // namespace sl
