#include "ui_common.hpp"
#include "ui_memory.hpp"
#include "theme.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>

// Offline harness. We bind the production window procedure to an invisible test
// window, without launching Soloist, registering hotkeys or reading user data.
namespace {
using namespace sl;
void test_model() {
    // Moving by one 4 KiB page can change the displayed tenth of a MiB.
    static_assert(memory_tenths(4 * 1048576 + 12 * 4096) == 40);
    static_assert(memory_tenths(4 * 1048576 + 13 * 4096) == 41);
    auto p = fit_origin({-454, 700}, 436, 492, {-1920,0,0,1040});
    assert(p.x == -454 && p.y == 548);
    std::vector<TrackItem> queue(3);
    queue[0].title="a"; queue[1].title="b"; queue[2].title="c";
    assert(move_row(queue,0,2) && queue[0].title=="b" && queue[2].title=="a");
    assert(move_row(queue,2,0) && queue[0].title=="a");
    assert(!move_row(queue,3,0) && !move_row(queue,0,-1));
    SleepTimer timer;
    timer.deadline = 50000;
    timer.initial_volume = 76;
    assert(timer.volume_at(0)==76 && timer.volume_at(42500)==38 && timer.volume_at(50000)==0);
    std::vector<std::string> history;
    for(int i=0;i<20;++i) remember_query(history, std::to_string(i));
    remember_query(history,"14");
    assert(history.size()==10 && history.front()=="14" && history.back()=="10");
    auto lyric=parse_lrc_lines("[00:02] second\n[ar:demo]\n[00:01] first");
    assert(lyric.size()==3 && lyric[0].text=="first" && lyric.back().time_ms<0);
    for(int i: {999,1000,1001,5000,50000}) {
        assert(HIT_ROW_PLAY_BASE + i < HIT_ROW_QUEUE_BASE);
        assert(HIT_ROW_QUEUE_BASE + i < HIT_ROW_DEVICE_BASE);
        assert(HIT_ROW_LIKE_BASE + i < HIT_LYRIC_SEEK_BASE);
    }
}

using Clock = std::chrono::steady_clock;
void measure_usage(const char* name, const std::function<void(int)>& frame = {}) {
    FILETIME a{},b{},k{},u{};
    auto cpu = [&] {
        GetProcessTimes(GetCurrentProcess(), &a,&b,&k,&u);
        ULARGE_INTEGER kr{},us{};
        kr.LowPart=k.dwLowDateTime; kr.HighPart=k.dwHighDateTime;
        us.LowPart=u.dwLowDateTime; us.HighPart=u.dwHighDateTime;
        return kr.QuadPart+us.QuadPart;
    };
    auto start=Clock::now(); auto pc=cpu();
    const auto end=start+std::chrono::seconds(4);
    int frames = 0;
    auto next = start;
    while(Clock::now()<end) {
        if (frame && Clock::now() >= next) {
            frame(frames++);
            next += std::chrono::milliseconds(40);
        }
        auto wait = frame ? std::max<int64_t>(0, std::chrono::ceil<std::chrono::milliseconds>(next-Clock::now()).count()) : 100;
        MsgWaitForMultipleObjects(0,nullptr,FALSE,static_cast<DWORD>(wait),QS_ALLINPUT);
        MSG m{};
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    double used_ms=double(cpu()-pc)/10000;
    double elapsed_ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    PROCESS_MEMORY_COUNTERS_EX mem{};
    GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem),sizeof(mem));
    const auto resident = ui_private_working_set();
    assert(resident);
    std::printf("%s | %.2f MiB WS | %.2f MiB private WS | %.2f MiB private commit | %.2f ms CPU / %.1f s (%.3f%% of one core)\n",name,
           double(mem.WorkingSetSize)/1048576,double(*resident)/1048576,double(mem.PrivateUsage)/1048576,
           used_ms,elapsed_ms/1000,100*used_ms/elapsed_ms);
}

void test_memory(MainWindow& app, HDC dc) {
    const auto wd = app.hwnd();
    const auto header = app.memory_rect();
    assert(!IsRectEmpty(&header));
    const auto hit_count = app.hitboxes_.size();
    auto pixels = [&] {
        std::vector<COLORREF> image;
        for (int y = header.top; y < header.bottom; ++y)
            for (int x = header.left; x < header.right; ++x)
                image.push_back(GetPixel(app.render_cache_.dc_, x, y));
        return image;
    };
    auto tick = [&] {
        SendMessageW(wd, WM_TIMER, TIMER_MEMORY_ID, 0);
        app.on_paint(dc, &header);
        assert(app.hitboxes_.size() == hit_count);
        return app.ui_ram_tenths_;
    };
    app.refresh_timers();
    assert(app.memory_timer_running_);
    SendMessageW(wd, WM_PAINT, 0, 0);
    assert(!app.sample_after_paint_ && app.ui_ram_tenths_ > 0);
    const auto counted = private_bytes_from_pages();
    const int before = tick();
    assert(counted && std::abs(memory_tenths(*counted) - before) < 10);
    const auto original = pixels();
    constexpr SIZE_T size = 4 * 1048576;
    void* allocation = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    assert(allocation);
    std::memset(allocation, 1, size);
    const int during = tick();
    const auto increased = pixels();
    assert(VirtualFree(allocation, 0, MEM_RELEASE));
    assert(during - before >= 30 && increased != original);
    const int after = tick();
    const auto decreased = pixels();
    assert(during - after >= 30 && increased != decreased);
    app.on_paint(dc);
    assert(pixels() == decreased);
    std::printf("UI private working set (MiB), baseline / +4 / released: %.1f / %.1f / %.1f\n",
                before / 10., during / 10., after / 10.);
}

void test_view(bool bench) {
    MainWindow app;
    auto core=app.core_;
    app.hinst_=GetModuleHandleW(nullptr);
    app.dpi_=96;
    WNDCLASSW wc{};
    wc.hInstance=app.hinst_;
    wc.lpszClassName=L"SpotiLiteOfflineTest";
    wc.lpfnWndProc=MainWindow::WndProc;
    assert(RegisterClassW(&wc));
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&wa,0);
    app.mini_x_=wa.right-app.window_width()-24;
    app.mini_y_=wa.bottom-app.window_height()-24;
    HWND wd=CreateWindowW(wc.lpszClassName,L"Test",WS_POPUP|WS_CLIPCHILDREN,app.mini_x_,app.mini_y_,
        app.window_width(),app.window_height(),nullptr,nullptr,app.hinst_,&app);
    assert(wd && !IsWindowVisible(wd));
    HDC dc=GetDC(wd);
    assert(dc);
    auto draw = [&] { app.on_paint(dc); GdiFlush(); };
    auto hit = [&](int id) {
        for (const auto& h:app.hitboxes_) if(h.id==id) {
            POINT pt{(h.rc.left+h.rc.right)/2,(h.rc.top+h.rc.bottom)/2}; ClientToScreen(wd,&pt);
            assert(SendMessageW(wd,WM_NCHITTEST,0,MAKELPARAM(pt.x,pt.y))==HTCLIENT);
            return h.payload;
        }
        std::fprintf(stderr,"Missing hit %d\n",id); std::abort();
    };
    draw(); hit(HIT_VISUALIZER); hit(HIT_COMPACT);
    if (!bench) test_memory(app, dc);
    if (bench) {
        app.refresh_timers();
        measure_usage("Offline Mini, paused");
        assert(app.ui_ram_tenths_ > 0 && !app.sample_after_paint_);
        app.hide_to_tray();
        measure_usage("Offline tray, paused");
        assert(app.ui_ram_tenths_ == -1);
        app.hidden_to_tray_=false;
    }
    app.toggle_tab(MainWindow::DrawerTab::Search);
    RECT r{}; GetWindowRect(wd,&r);
    assert(r.bottom<=wa.bottom || wa.bottom-wa.top<app.window_height());
    draw(); hit(HIT_HISTORY);
    app.toggle_tab(MainWindow::DrawerTab::Search);
    GetWindowRect(wd,&r);
    assert(r.top==app.mini_y_);
    app.toggle_compact(); draw();
    assert(app.window_width()==320 && app.window_height()==64);
    assert(!app.memory_timer_running_ && !KillTimer(wd, TIMER_MEMORY_ID));
    SendMessageW(wd, WM_TIMER, TIMER_MEMORY_ID, 0);
    assert(app.ui_ram_tenths_ == -1);
    AppConfig saved;
    assert(load_config(saved) && saved.compact_mode);
    hit(HIT_PLAY_PAUSE); hit(HIT_TOGGLE_MODE);
    core->cfg.show_visualizer = true;
    app.update_timers(true);
    assert(!app.viz_.is_enabled() && !app.viz_timer_running_ && app.observing_playback_);
    app.hide_to_tray(); app.update_timers(true);
    assert(!app.viz_.is_enabled() && !app.viz_timer_running_ && !app.observing_playback_);
    assert(!KillTimer(wd,TIMER_MEMORY_ID) && !KillTimer(wd,TIMER_PROGRESS_ID) && !KillTimer(wd,TIMER_VIZ_ID));
    app.hidden_to_tray_ = false;
    core->cfg.show_visualizer = false;
    app.toggle_compact();
    assert(load_config(saved) && !saved.compact_mode);
    assert(app.memory_timer_running_ && app.sample_after_paint_);
    app.hide_to_tray();
    assert(!app.memory_timer_running_ && !KillTimer(wd, TIMER_MEMORY_ID));
    app.hidden_to_tray_ = false;
    app.refresh_timers();
    app.view_mode_=MainWindow::ViewMode::Full;
    app.apply_window_size();
    draw(); hit(HIT_VISUALIZER); hit(HIT_HISTORY); hit(HIT_COMPACT);
    if (!bench) test_memory(app, dc);
    TrackItem track;
    track.title="An example track title"; track.subtitle="Demo Artist One, Second Artist"; track.album="An example long album title";
    auto& list=core->full_main_items;
    for(int i=0;i<5000;++i) {track.uri="spotify:track:"+std::to_string(i); list.push_back(track);}
    ++core->list_revision;
    app.list_scroll_=1000*app.S(44);
    draw();
    for(int base:{HIT_ROW_PLAY_BASE,HIT_ROW_QUEUE_BASE,HIT_ROW_LIKE_BASE}) assert(hit(base+1000)=="spotify:track:1000");
    list[1000].title="unique title";
    ++core->list_revision;
    core->full_filter_query="unique";
    draw(); assert(hit(HIT_ROW_PLAY_BASE+1000)=="spotify:track:1000");
    assert(app.render_cache_.filter.indices.size()==1);
    core->full_filter_query="artist";
    draw();
    assert(app.render_cache_.filter.indices.size()==5000);
    auto measure=[&](const RECT* region) {
        std::vector<double> timings;
        for(int i=0;i<21;++i) {
            auto start=Clock::now(); app.on_paint(dc,region); GdiFlush();
            timings.push_back(std::chrono::duration<double,std::milli>(Clock::now()-start).count());
        }
        std::sort(timings.begin(),timings.end()); return timings[10];
    };
    if(bench) std::printf("5000 filtered rows, full median %.3f ms\n",measure(nullptr));
    if (bench) {
        const auto header = app.memory_rect();
        app.update_memory();
        std::printf("5000 filtered rows, memory update median %.3f ms\n",measure(&header));
    }
    const auto target_count = app.hitboxes_.size();
    const auto progress = app.progress_rect();
    assert(!IsRectEmpty(&progress));
    app.on_paint(dc,&progress);
    assert(app.hitboxes_.size()==target_count);
    if(bench) std::printf("5000 filtered rows, progress update median %.3f ms\n",measure(&progress));
    core->cfg.show_visualizer=true;
    draw();
    auto count=app.hitboxes_.size();
    auto strip=app.visualizer_rect();
    assert(!IsRectEmpty(&strip));
    // Inject synthetic magnitudes into the inactive capture object. No audio device is opened.
    for (size_t i=0; i<app.viz_.bands_.size(); ++i) app.viz_.bands_[i]=0.1f + (i%7)*0.14f;
    app.viz_.has_signal_ = true;
    if (bench) {
        std::printf("5000 filtered rows with synthetic bars, full median %.3f ms\n",measure(nullptr));
        std::printf("5000 filtered rows with synthetic bars, strip median %.3f ms\n",measure(&strip));
        measure_usage("Full, synthetic 25 FPS bars + 1 Hz progress", [&](int frame) {
            std::rotate(app.viz_.bands_.begin(), app.viz_.bands_.begin()+1, app.viz_.bands_.end());
            app.on_paint(dc, &strip);
            if (frame % 25 == 0) app.on_paint(dc, &progress);
            GdiFlush();
        });
    }
    for(int variant=0; variant<3; ++variant) {
        core->cfg.viz_style=variant; app.on_paint(dc,&strip); assert(app.hitboxes_.size()==count);
    }
    core->cfg.show_visualizer=false;
    app.toggle_view_mode();
    assert(list.empty() && app.render_cache_.filter.indices.empty());
    assert(!app.viz_.is_enabled() && !app.viz_timer_running_ && !app.observing_playback_);
    ReleaseDC(wd,dc);
    DestroyWindow(wd);
}
} // namespace
int main(int argc,char** argv) {
    SetProcessDPIAware();
    INITCOMMONCONTROLSEX icc{sizeof(icc),ICC_STANDARD_CLASSES}; InitCommonControlsEx(&icc);
    Gdiplus::GdiplusStartupInput gi; ULONG_PTR gt=0;
    assert(Gdiplus::GdiplusStartup(&gt,&gi,nullptr)==Gdiplus::Ok);
    test_model(); test_view(argc>1 && std::strcmp(argv[1],"--bench")==0);
    Gdiplus::GdiplusShutdown(gt);
    std::puts("ALL SPOTILITE WINDOW TESTS PASSED");
}
