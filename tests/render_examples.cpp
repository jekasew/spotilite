// Offline documentation renderer. Build this file with renderer.cpp, mini_player.cpp and
// full_player.cpp only, using GCC -fno-access-control. Run from the project root.
#include "draw.hpp"
#include <array>
#include <cassert>
#include <filesystem>
#include <stdexcept>

namespace sl {
// Test doubles keep this executable independent of the Win32 message loop, networking,
// audio capture, the Soloist process and any saved user configuration.
MainWindow::MainWindow() : core_(std::make_shared<SharedCore>()) {}
MainWindow::~MainWindow() = default;
SettingsDialog::~SettingsDialog() = default;
SoloistManager::~SoloistManager() = default;
WsClient::~WsClient() = default;
PlayerSnapshot SoloistManager::snapshot() const { return state_; }
SpotifyApi::SpotifyApi(AppConfig& cfg) : cfg_(cfg) {}
bool SpotifyApi::is_signed_in() const { return true; }
Gdiplus::Bitmap* MainWindow::find_or_request_thumb(const std::string& key) {
    for (auto& row : row_thumbs_) if (row.url == key) return row.bmp.get();
    return nullptr;
}

namespace {
using namespace Gdiplus;
using Mode = MainWindow::ViewMode;

std::unique_ptr<Bitmap> illustration(int index) {
    constexpr int size = 144;
    constexpr DWORD palettes[][4] = {
        {0x181438,0xfe5e62,0xffdc89,0x431855}, {0x122541,0x6ce1d7,0xfbeeab,0x19617e},
        {0x311846,0xff76b3,0xffccb0,0x531f84}, {0x26221b,0xf0a74d,0xffffcc,0x773734},
        {0x0f3143,0x7596f2,0xccf3ff,0x28245c}, {0x321220,0xff573a,0xffde97,0x751f25},
        {0x1e1c44,0x9666ec,0xfcd7f8,0x402f8c}, {0x13231a,0xa8d681,0xffe4ae,0x225452},
        {0x0b1746,0x2671d9,0xeaf7ff,0x13306d}, {0x411a24,0xed9159,0xffedb9,0x9d4248}
    };
    auto ink = [&](int i) { return Color(0xff000000 | palettes[index % 10][i]); };
    auto bmp = std::make_unique<Bitmap>(size, size, PixelFormat32bppRGB);
    Graphics g(bmp.get());
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    LinearGradientBrush sky(Point(0, 0), Point(16, 116), ink(0), ink(1));
    g.FillRectangle(&sky, 0, 0, size, size);
    SolidBrush sun(ink(2));
    int cx = 52 + index * 26 % 54;
    if (index % 3 == 0) {
        g.FillEllipse(&sun, cx - 34, 23, 68, 68);
        for (int i = 0; i < 3; ++i) {
            SolidBrush hills(i == 0 ? ink(3) : i == 1 ? pal::mix(ink(3), ink(0), 55) : ink(0));
            std::array<PointF, 75> ridge{};
            for (int j = 0; j <= 72; ++j) {
                float y = 78.f + i * 18 + 13 * std::sin(0.064f * j + index + i * 2) + 6 * std::cos(0.116f * j - i * 0.4f);
                ridge[j] = PointF(2.f * j, y);
            }
            ridge[73] = {144,144}; ridge[74] = {0,144};
            g.FillPolygon(&hills, ridge.data(), int(ridge.size()));
        }
    } else if (index % 3 == 1) {
        g.TranslateTransform(72.f, 72.f);
        g.RotateTransform(21.f + index * 25);
        for (int i = -5; i <= 5; ++i) {
            Pen pen(pal::mix(ink(0), ink(2), 50 + i * 9), 5.f);
            g.DrawBezier(&pen, -110, i*15, -20, -136 + i*10, 20, 136 + i*10, 110, i*15);
        }
    } else {
        for (int i = 0; i < 10; ++i) {
            Pen ring(pal::mix(ink(3), ink(2), 10 * i), 4.f);
            const int r = 74 - 7 * i;
            g.DrawEllipse(&ring, cx - r, 65 - r, r * 2, r * 2);
        }
    }
    return bmp;
}

void fill_demo(MainWindow& window) {
    struct Sample { const char* title; const char* artist; const char* album; int seconds; };
    constexpr Sample tracks[] = {
        {"Между орбитами", "Северный контур", "После заката", 217},
        {"Cobalt Current", "Paper Shore", "Coastlines", 242},
        {"Янтарный свет", "Тихий меридиан", "Пластинка № 3", 196},
        {"Still in Transit", "Fallow Avenue", "Window Seat", 225},
        {"Тёплый фронт", "Июль и маяк", "Погода на завтра", 183},
        {"Signal Garden", "Low Lanterns", "Frequencies", 263},
        {"Нежный шум", "Вера Снегова", "За рекой", 208},
        {"Velvet Trails", "Oak Arcade", "Soft Maps", 236},
        {"Пятый причал", "Восточная линия", "Вечерний рейс", 169},
        {"Gold at Dusk", "Haze Forecast", "Fieldwork", 205}
    };
    auto& core = *window.core_;
    for (const auto& track : tracks) {
        const int i = int(core.full_main_items.size());
        TrackItem row;
        row.uri = "demo:track:" + std::to_string(i);
        row.title = track.title;
        row.subtitle = track.artist;
        row.album = track.album;
        row.is_liked = 1;
        row.duration_ms = track.seconds * 1000;
        row.cover_url = row.uri;
        window.row_thumbs_.push_back({row.uri, illustration(i), 0});
        core.full_main_items.push_back(std::move(row));
    }
    for (const auto* name : {"Вечерняя прогулка", "Мастерская", "Дорога к морю", "Январский джаз", "На повторе", "Окна города", "Для пробежки"}) {
        TrackItem playlist;
        playlist.uri = std::string("demo:playlist:") + name;
        playlist.title = name;
        playlist.is_playlist = true;
        core.full_playlists.push_back(std::move(playlist));
    }
    auto& snap = core.soloist.state_;
    const auto& first = core.full_main_items.front();
    snap.playing = snap.authenticated = snap.is_active_device = snap.ws_connected = true;
    snap.track_name = first.title;
    snap.track_uri = first.uri;
    snap.album_name = first.album;
    snap.artist_name = first.subtitle;
    snap.status_text = "Играет (SpotiLite)";
    snap.volume = 68;
    snap.is_liked = 1;
    snap.position_ms = 83000;
    snap.duration_ms = first.duration_ms;
    core.cfg.show_visualizer = true;
    window.viz_.has_signal_ = true;
    window.viz_.bands_ = {0.96f,0.49f,0.85f,0.7f,0.24f,0.79f,0.39f,0.22f,0.88f,0.51f,0.26f,0.69f,
                          0.42f,0.22f,0.57f,0.64f,0.21f,0.43f,0.67f,0.28f,0.2f,0.31f,0.17f,0.08f};
    window.cover_bmp_ = illustration(0);
}

bool render(MainWindow& window, Mode mode, const wchar_t* filename) {
    window.view_mode_ = mode;
    window.hitboxes_.clear();
    const int w = window.window_width(), h = window.window_height();
    const auto snap = window.core_->soloist.snapshot();
    Bitmap output(w, h, PixelFormat32bppRGB);
    {
        Graphics g(&output);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        if (mode == Mode::Full) {
            window.paint_full_mode(g, w, h, snap, 0);
            // The native EDIT children normally draw their own cue banners.
            FontFamily family(L"Segoe UI");
            Font font(&family, float(window.S(14)), FontStyleRegular, UnitPixel);
            SolidBrush ink(pal::Muted());
            g.DrawString(L"Найти трек, альбом или плейлист", -1, &font, PointF(window.S(256), window.S(12)), &ink);
            g.DrawString(L"Фильтр списка", -1, &font, PointF(window.S(544), window.S(56)), &ink);
        } else if (mode == Mode::Mini) window.paint_mini_mode(g, w, h, snap, 0);
        else window.paint_compact_mode(g, w, h, snap, 0);
    }
    bool play = false, seek = false, mode_switch = false;
    for (const auto& hit : window.hitboxes_) {
        assert(hit.rc.left >= 0 && hit.rc.top >= 0 && hit.rc.right <= w && hit.rc.bottom <= h);
        assert(!IsRectEmpty(&hit.rc));
        play |= hit.id == HIT_PLAY_PAUSE;
        seek |= hit.id == HIT_SEEK_BAR;
        mode_switch |= hit.id == HIT_TOGGLE_MODE;
    }
    assert(play && seek && mode_switch);
    constexpr CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
    return !filename || output.Save(filename, &png, nullptr) == Ok;
}
} // namespace
} // namespace sl

int main() {
    using namespace sl;
    Gdiplus::GdiplusStartupInput in;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &in, nullptr) != Gdiplus::Ok) return 1;
    std::filesystem::create_directories("docs");
    bool ok = true;
    {
        MainWindow demo;
        fill_demo(demo);
        for (int dpi : {96,120,144,192}) {
            demo.dpi_ = dpi;
            const bool save = dpi == 192;
            pal::set_theme(0, nullptr);
            ok &= render(demo, Mode::Mini, save ? L"docs/mini.png" : nullptr);
            ok &= render(demo, Mode::Full, save ? L"docs/full.png" : nullptr);
            pal::set_theme(3, demo.cover_bmp_.get());
            ok &= render(demo, Mode::Compact, save ? L"docs/compact.png" : nullptr);
        }
    }
    Gdiplus::GdiplusShutdown(token);
    if (ok) std::puts("Offline render checks passed. Wrote docs/mini.png, docs/full.png and docs/compact.png.");
    return ok ? 0 : 1;
}
