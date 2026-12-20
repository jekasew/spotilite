#pragma once

#include "shared_core.hpp"
#include <functional>
#include <windows.h>

namespace sl {

class SettingsDialog {
public:
    using SaveCallback = std::function<void(const AppConfig& new_cfg, bool restart_soloist)>;

    SettingsDialog(std::shared_ptr<SharedCore> core, SaveCallback on_save);
    ~SettingsDialog();

    void show(HWND parent);
    bool is_open() const { return hwnd_ != nullptr && IsWindow(hwnd_); }

private:
    std::shared_ptr<SharedCore> core_;
    SaveCallback on_save_;
    HWND hwnd_ = nullptr;
    HWND parent_ = nullptr;

    HWND ed_soloist_path_ = nullptr;
    HWND ed_soloist_key_ = nullptr;
    HWND ed_device_name_ = nullptr;
    HWND ed_client_id_ = nullptr;
    HWND chk_remote_only_ = nullptr;
    HWND chk_topmost_ = nullptr;
    HWND chk_tray_ = nullptr;
    HWND chk_trim_ = nullptr;
    HWND lbl_oauth_status_ = nullptr;
    HWND lbl_dl_status_ = nullptr;
    HWND btn_download_ = nullptr;
    HWND btn_oauth_ = nullptr;

    HBRUSH br_bg_ = nullptr;
    HBRUSH br_edit_ = nullptr;
    HFONT font_normal_ = nullptr;
    HFONT font_bold_ = nullptr;
    HFONT font_small_ = nullptr;

    bool busy_download_ = false;
    bool busy_oauth_ = false;

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handle_msg(UINT msg, WPARAM wParam, LPARAM lParam);
    void create_controls(HWND hwnd);
    void update_oauth_label();
    void on_browse_soloist();
    void on_download_soloist();
    void on_oauth_click();
    void on_save_click();
};

} // namespace sl
