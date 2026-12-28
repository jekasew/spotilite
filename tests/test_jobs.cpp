#include <winsock2.h>
#include "shared_core.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>

namespace {
using namespace std::chrono_literals;

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAILED: %s\n", message);
        std::abort();
    }
}

void wait(std::future<void>& future) {
    check(future.wait_for(5s) == std::future_status::ready, "Worker timed out");
    future.get();
}

void test_control_lane_and_shutdown() {
    sl::TaskQueue jobs;
    std::promise<void> unblock, started, control_done;
    auto released = unblock.get_future().share();
    auto ready = started.get_future();
    auto done = control_done.get_future();
    check(jobs.post_low([&] {
        started.set_value();
        released.wait();
    }), "Start image job");
    wait(ready);

    // The pending job owns the last copy of this object. Its destruction
    // tells us shutdown has cleared the queue, without relying on sleeps.
    std::promise<void> discarded;
    auto cleared = discarded.get_future();
    auto flag = std::shared_ptr<int>(new int(0), [&](int* p) { delete p; discarded.set_value(); });
    std::atomic<bool> ran{false};
    check(jobs.post_low([flag = std::move(flag), &ran] { ran = true; }), "Queue pending job");
    size_t accepted = 0;
    while (accepted < 1000 && jobs.post_low([&] { ran = true; })) ++accepted;
    check(accepted > 0 && accepted < 1000, "Image queue must be bounded");
    int sequence = 0;
    check(jobs.post_control([&] { sequence = 1; }), "First control command");
    check(jobs.post_control([&] {
        check(sequence == 1, "Commands execute in order");
        control_done.set_value();
    }), "Controls do not share image queue capacity");
    wait(done);
    auto shutdown = std::async(std::launch::async, [&] { jobs.shutdown(); });
    wait(cleared);
    check(!jobs.post([] {}), "No new jobs during shutdown");
    check(shutdown.wait_for(0s) != std::future_status::ready, "Shutdown must join active jobs");
    unblock.set_value();
    wait(shutdown);
    check(!ran.load(), "Pending image jobs cancelled on shutdown");
    jobs.shutdown();
    check(!jobs.post_control([] {}) && !jobs.post_low([] {}), "Shutdown is permanent");
}

sl::PagedTracks page(const std::string& title, bool more) {
    sl::PagedTracks result;
    result.items.emplace_back().title = title;
    result.has_more = more;
    return result;
}

void test_out_of_order_playlist_requests() {
    using Request = sl::TrackPageRequest;
    sl::SharedCore core;
    auto a = Request::begin(core, "Playlist A", "a", false);
    check(a.has_value(), "Open A");
    std::promise<void> started, unblock, completed;
    auto ready = started.get_future();
    auto released = unblock.get_future().share();
    auto done = completed.get_future();
    check(core.jobs.post([&] {
        started.set_value();
        released.wait();
        check(!a->commit(core, page("Late result", true), {}), "Reject stale response A");
        completed.set_value();
    }), "Dispatch A");
    wait(ready);
    auto b = Request::begin(core, "Playlist B", "b", false);
    check(b && b->commit(core, page("First", true), {}), "Commit B first");
    const auto version = core.list_revision.load();
    unblock.set_value();
    wait(done);
    check(core.list_revision.load() == version && core.full_context_uri == "b" &&
          core.full_main_items.size() == 1 && core.full_main_items.front().title == "First", "Only B remains");

    auto next = Request::begin(core, "Playlist B", "b", true);
    check(next && next->offset == 50, "Correct next offset");
    check(!Request::begin(core, "Playlist B", "b", true), "Reject duplicate pagination");
    check(next->commit(core, {}, "offline"), "Commit failed request");
    check(!core.full_loading && core.full_has_more && core.full_next_offset == 50, "Failed fetch preserves offset");
    auto retry = Request::begin(core, "Playlist B", "b", true);
    check(retry && retry->commit(core, page("Last", false), {}), "Retry the same page");
    check(!retry->commit(core, page("Duplicate", false), {}), "No duplicate result");
    check(core.full_main_items.size() == 2 && !core.full_has_more, "No more pages");
    check(!Request::begin(core, "Playlist B", "b", true), "Stop at final page");
    auto closing = Request::begin(core, "Playlist C", "c", false);
    core.release_full_mode_memory();
    check(closing && !closing->commit(core, page("Late", false), {}) && core.full_main_items.empty(),
          "Closing the browser invalidates pending work");
}

void test_navigation_generations() {
    sl::SharedCore core;
    sl::ListRequest search, lyrics, devices, sidebar;
    {
        std::lock_guard lock(core.list_mtx);
        search = sl::ListRequest::begin(core, true);
        lyrics = sl::ListRequest::begin(core, true);
        devices = sl::ListRequest::begin(core, false);
        sidebar = {sl::ListRequest::Sidebar, ++core.sidebar_req_gen};
        check(!search.current(core) && lyrics.current(core), "Lyrics replace pending search");
    }
    core.invalidate_drawer();
    {
        std::lock_guard lock(core.list_mtx);
        check(!devices.current(core) && lyrics.current(core), "Drawer has an independent generation");
    }
    core.invalidate_main();
    {
        std::lock_guard lock(core.list_mtx);
        check(!lyrics.current(core) && sidebar.current(core), "Navigation preserves sidebar request");
    }
    core.release_full_mode_memory();
    std::lock_guard lock(core.list_mtx);
    check(!sidebar.current(core), "Sidebar request cancelled on close");
}
} // namespace

int main() {
    test_control_lane_and_shutdown();
    test_out_of_order_playlist_requests();
    test_navigation_generations();
    std::puts("ALL SPOTILITE JOB TESTS PASSED");
}
