#include "http_client.hpp"
#include "utf8.hpp"
#include <winhttp.h>
#include <array>
#include <algorithm>
#include <atomic>

namespace sl {

namespace {
std::atomic<bool> stopping{false};
struct HInternetGuard {
    HINTERNET h = nullptr;
    HInternetGuard() = default;
    explicit HInternetGuard(HINTERNET handle) : h(handle) {}
    ~HInternetGuard() {
        if (h) WinHttpCloseHandle(h);
    }
    HInternetGuard(const HInternetGuard&) = delete;
    HInternetGuard& operator=(const HInternetGuard&) = delete;
};

bool crack_url(const std::string& url, URL_COMPONENTSW& uc, std::wstring& host, std::wstring& path) {
    std::wstring wurl = utf8_to_wide(url);
    host.assign(256, L'\0');
    path.assign(2048, L'\0');
    uc = {};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host.data();
    uc.dwHostNameLength = static_cast<DWORD>(host.size());
    uc.lpszUrlPath = path.data();
    uc.dwUrlPathLength = static_cast<DWORD>(path.size());
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        return false;
    }
    host.resize(uc.dwHostNameLength);
    path.resize(uc.dwUrlPathLength);
    if (path.empty()) path = L"/";
    return true;
}

struct Event {
    HANDLE handle;
    explicit Event(bool manual = false) : handle(CreateEventW(nullptr,manual,FALSE,nullptr)) {}
    ~Event() { if (handle) CloseHandle(handle); }
    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;
};
HANDLE stop_event() {
    static Event event(true);
    return event.handle;
}

// Only the owning worker closes the request. A stop signal wakes every worker
// even when the server has not sent its headers or the next block of data.
struct Request {
    HINTERNET handle;
    Event done, closed;
    bool subscribed = false;
    std::atomic<DWORD> error{0}, bytes{0};
    explicit Request(HINTERNET h) : handle(h) {}
    ~Request() {
        if (handle && WinHttpCloseHandle(handle) && subscribed) {
            // HANDLE_CLOSING is the last callback. Keep the context and I/O buffers alive until then.
            WaitForSingleObject(closed.handle, INFINITE);
        }
    }
    static void CALLBACK notify(HINTERNET, DWORD_PTR ctx, DWORD status, void* data, DWORD length) {
        auto* self = reinterpret_cast<Request*>(ctx);
        if (!self) return;
        switch (status) {
            case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING: SetEvent(self->closed.handle); return;
            case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
                self->error = static_cast<WINHTTP_ASYNC_RESULT*>(data)->dwError; break;
            case WINHTTP_CALLBACK_STATUS_READ_COMPLETE: self->bytes = length; break;
            case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
            case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: break;
            default: return;
        }
        SetEvent(self->done.handle);
    }
    bool subscribe() {
        DWORD_PTR ctx = reinterpret_cast<DWORD_PTR>(this);
        if (!handle || !done.handle || !closed.handle || !stop_event() ||
            !WinHttpSetOption(handle, WINHTTP_OPTION_CONTEXT_VALUE, &ctx, sizeof(ctx))) return false;
        constexpr DWORD flags = WINHTTP_CALLBACK_FLAG_HANDLES | WINHTTP_CALLBACK_FLAG_SENDREQUEST_COMPLETE |
            WINHTTP_CALLBACK_FLAG_HEADERS_AVAILABLE | WINHTTP_CALLBACK_FLAG_READ_COMPLETE | WINHTTP_CALLBACK_FLAG_REQUEST_ERROR;
        subscribed = WinHttpSetStatusCallback(handle, notify, flags, 0) != WINHTTP_INVALID_STATUS_CALLBACK;
        return subscribed;
    }
    bool wait(BOOL started, std::string& message) {
        if (!started) error = GetLastError();
        else {
            HANDLE events[] = { stop_event(), done.handle };
            if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
                message = "Запрос отменён";
                return false;
            }
        }
        if (error != 0) message = "WinHTTP (" + std::to_string(error.load()) + ")";
        return started && error == 0;
    }
};

// Share the proxy configuration and persistent connections. Stream directly
// into the destination to avoid a second full-size copy of every cover.
struct Destination {
    std::vector<uint8_t>* image = nullptr;
    const std::wstring* file = nullptr;
};
HttpResponse transfer(const std::string& method, const std::string& url,
        const std::vector<std::pair<std::string,std::string>>& headers, const std::string& body,
        int timeout_ms, Destination dest = {}) {
    if (stopping.load()) return {0, {}, "Запрос отменён"};
    URL_COMPONENTSW uc{};
    std::wstring host, path;
    if (!crack_url(url,uc,host,path)) return {0, {}, "Invalid URL"};
    static HInternetGuard session(WinHttpOpen(L"SpotiLite/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC));
    if (!session.h) return {0, {}, "WinHttpOpen failed"};
    HInternetGuard connect(WinHttpConnect(session.h, host.c_str(), uc.nPort, 0));
    if (!connect.h) return {0, {}, "WinHttpConnect failed"};
    std::wstring verb = utf8_to_wide(method), fields;
    for (const auto& [k,v] : headers) fields += utf8_to_wide(k + ": " + v + "\r\n");
    std::array<uint8_t,16384> block;
    Request req(WinHttpOpenRequest(connect.h, verb.c_str(), path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
    if (!req.subscribe()) return {0, {}, "WinHTTP initialization failed"};
    int connect_ms = std::min(timeout_ms, 8000);
    if (!WinHttpSetTimeouts(req.handle, connect_ms, connect_ms, timeout_ms, timeout_ms))
        return {0, {}, "WinHttpSetTimeouts failed"};
    HttpResponse res;
    auto& err = res.error;
    DWORD size = static_cast<DWORD>(body.size());
    if (!req.wait(WinHttpSendRequest(req.handle, fields.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : fields.c_str(),
            static_cast<DWORD>(fields.size()), body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
            size, size, reinterpret_cast<DWORD_PTR>(&req)), err) ||
        !req.wait(WinHttpReceiveResponse(req.handle, nullptr), err)) return res;
    DWORD status = 0, len = sizeof(status);
    if (!WinHttpQueryHeaders(req.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX)) return {0, {}, "HTTP status unavailable"};
    res.status_code = static_cast<int>(status);
    if ((dest.image || dest.file) && (status < 200 || status >= 300)) {
        err = "HTTP " + std::to_string(status);
        return res;
    }
    DWORD expected = 0, expected_size = sizeof(expected);
    const bool known_size = method != "HEAD" && status != 204 && status != 304 &&
        WinHttpQueryHeaders(req.handle, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &expected, &expected_size, WINHTTP_NO_HEADER_INDEX);
    uint64_t received = 0;
    HANDLE output = INVALID_HANDLE_VALUE;
    std::wstring part;
    if (dest.file) {
        part = *dest.file + L".part";
        output = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (output == INVALID_HANDLE_VALUE) return {res.status_code, {}, "Cannot open destination file"};
    }
    while (!stopping.load()) {
        if (!req.wait(WinHttpReadData(req.handle, block.data(), static_cast<DWORD>(block.size()), nullptr), err)) break;
        DWORD n = req.bytes.load();
        if (!n) break;
        received += n;
        if (dest.file) {
            DWORD written = 0;
            if (!WriteFile(output, block.data(), n, &written, nullptr) || written != n) { err = "Write error"; break; }
        } else if (dest.image) {
            if (dest.image->size() + n > 8 * 1024 * 1024) { err = "Слишком большая обложка"; break; }
            dest.image->insert(dest.image->end(), block.begin(), block.begin() + n);
        } else res.body.append(reinterpret_cast<const char*>(block.data()), n);
    }
    if (stopping.load()) err = "Запрос отменён";
    if (known_size && received != expected && err.empty()) err = "Получен неполный ответ";
    if (output != INVALID_HANDLE_VALUE) {
        if (!CloseHandle(output)) err = "Write error";
        if (err.empty() && !MoveFileExW(part.c_str(), dest.file->c_str(), MOVEFILE_REPLACE_EXISTING)) err = "Cannot save file";
        if (!err.empty()) DeleteFileW(part.c_str());
    }
    return res;
}
} // namespace

void stop_http_requests() {
    stopping.store(true);
    SetEvent(stop_event());
}

HttpResponse http_request(const std::string& method, const std::string& url,
        const std::vector<std::pair<std::string,std::string>>& headers, const std::string& body, int timeout_ms) {
    return transfer(method, url, headers, body, timeout_ms);
}

bool http_download_bytes(const std::string& url, std::vector<uint8_t>& out, std::string& err, int timeout_ms) {
    std::vector<uint8_t> bytes;
    err = transfer("GET", url, {}, {}, timeout_ms, {&bytes,nullptr}).error;
    if (!err.empty()) return false;
    out = std::move(bytes);
    return true;
}

bool http_download_file(const std::string& url, const std::wstring& dest_path, std::string& err, int timeout_ms) {
    err = transfer("GET", url, {}, {}, timeout_ms, {nullptr,&dest_path}).error;
    return err.empty();
}

} // namespace sl
