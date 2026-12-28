#pragma once

#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace sl {

// Owned by the window and used exclusively by the UI thread.
class RenderCache {
public:
    RenderCache() = default;
    RenderCache(const RenderCache&) = delete;
    RenderCache& operator=(const RenderCache&) = delete;
    ~RenderCache() { release_surface(); }

    HDC surface(HDC target, int width, int height) {
        if (dc_ && width == width_ && height == height_) return dc_;
        release_surface();
        dc_ = CreateCompatibleDC(target);
        if (dc_) bitmap_ = CreateCompatibleBitmap(target, width, height);
        if (bitmap_) original_ = SelectObject(dc_, bitmap_);
        if (!original_ || original_ == HGDI_ERROR) {
            release_surface();
            return nullptr;
        }
        width_ = width;
        height_ = height;
        return dc_;
    }

    void reset() {
        release_surface();
        filter = {};
    }

    struct Filter {
        int section = -1;
        int subsection = -1;
        std::uint64_t revision = 0;
        size_t count = 0;
        std::string query;
        std::vector<int> indices;
    } filter;

private:
    void release_surface() {
        if (original_ && original_ != HGDI_ERROR) SelectObject(dc_, original_);
        if (bitmap_) DeleteObject(bitmap_);
        if (dc_) DeleteDC(dc_);
        dc_ = nullptr;
        bitmap_ = nullptr;
        original_ = nullptr;
    }

    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ original_ = nullptr;
    int width_ = 0;
    int height_ = 0;
};

} // namespace sl
