#include "http_client.hpp"
#include "utf8.hpp"
#include <winhttp.h>

namespace sl {

namespace {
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
} // namespace

HttpResponse http_request(
    const std::string& method,
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& headers,
    const std::string& body,
    int timeout_ms) {

    HttpResponse res;
    URL_COMPONENTSW uc{};
    std::wstring host, path;
    if (!crack_url(url, uc, host, path)) {
        res.error = "Invalid URL";
        return res;
    }

    HInternetGuard session(WinHttpOpen(L"SpotiLite/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) {
        res.error = "WinHttpOpen failed";
        return res;
    }
    WinHttpSetTimeouts(session.h, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    HInternetGuard connect(WinHttpConnect(session.h, host.c_str(), uc.nPort, 0));
    if (!connect.h) {
        res.error = "WinHttpConnect failed";
        return res;
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    std::wstring wmethod = utf8_to_wide(method);
    HInternetGuard req(WinHttpOpenRequest(connect.h, wmethod.c_str(), path.c_str(),
                                          nullptr, WINHTTP_NO_REFERER,
                                          WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!req.h) {
        res.error = "WinHttpOpenRequest failed";
        return res;
    }

    std::wstring hdr_str;
    for (const auto& [k, v] : headers) {
        hdr_str += utf8_to_wide(k + ": " + v + "\r\n");
    }

    LPCWSTR hdr_ptr = hdr_str.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr_str.c_str();
    DWORD hdr_len = hdr_str.empty() ? 0 : static_cast<DWORD>(hdr_str.size());
    LPVOID body_ptr = body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data());
    DWORD body_len = static_cast<DWORD>(body.size());

    if (!WinHttpSendRequest(req.h, hdr_ptr, hdr_len, body_ptr, body_len, body_len, 0)) {
        res.error = "WinHttpSendRequest failed (" + std::to_string(GetLastError()) + ")";
        return res;
    }

    if (!WinHttpReceiveResponse(req.h, nullptr)) {
        res.error = "WinHttpReceiveResponse failed (" + std::to_string(GetLastError()) + ")";
        return res;
    }

    DWORD status = 0;
    DWORD status_sz = sizeof(status);
    if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX)) {
        res.status_code = static_cast<int>(status);
    }

    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(req.h, &avail) && avail > 0) {
        size_t old_sz = res.body.size();
        res.body.resize(old_sz + avail);
        DWORD read = 0;
        if (!WinHttpReadData(req.h, res.body.data() + old_sz, avail, &read)) {
            res.error = "WinHttpReadData failed";
            res.body.resize(old_sz);
            break;
        }
        res.body.resize(old_sz + read);
    }

    return res;
}

bool http_download_bytes(const std::string& url, std::vector<uint8_t>& out, std::string& err, int timeout_ms) {
    HttpResponse res = http_request("GET", url, {}, {}, timeout_ms);
    if (!res.error.empty()) {
        err = res.error;
        return false;
    }
    if (res.status_code < 200 || res.status_code >= 300) {
        err = "HTTP " + std::to_string(res.status_code);
        return false;
    }
    out.assign(res.body.begin(), res.body.end());
    return true;
}

bool http_download_file(const std::string& url, const std::wstring& dest_path, std::string& err, int timeout_ms) {
    URL_COMPONENTSW uc{};
    std::wstring host, path;
    if (!crack_url(url, uc, host, path)) {
        err = "Invalid URL";
        return false;
    }

    HInternetGuard session(WinHttpOpen(L"SpotiLite/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) { err = "WinHttpOpen failed"; return false; }
    WinHttpSetTimeouts(session.h, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    HInternetGuard connect(WinHttpConnect(session.h, host.c_str(), uc.nPort, 0));
    if (!connect.h) { err = "WinHttpConnect failed"; return false; }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HInternetGuard req(WinHttpOpenRequest(connect.h, L"GET", path.c_str(),
                                          nullptr, WINHTTP_NO_REFERER,
                                          WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!req.h) { err = "WinHttpOpenRequest failed"; return false; }

    if (!WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req.h, nullptr)) {
        err = "Download request failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }

    DWORD status = 0;
    DWORD status_sz = sizeof(status);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
    if (status < 200 || status >= 300) {
        err = "HTTP " + std::to_string(status);
        return false;
    }

    HANDLE file = CreateFileW(dest_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        err = "Cannot open destination file";
        return false;
    }

    std::vector<uint8_t> chunk(65536);
    bool ok = true;
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(req.h, &avail) && avail > 0) {
        DWORD to_read = avail > chunk.size() ? static_cast<DWORD>(chunk.size()) : avail;
        DWORD read = 0;
        if (!WinHttpReadData(req.h, chunk.data(), to_read, &read) || read == 0) {
            ok = false;
            err = "Read error";
            break;
        }
        DWORD written = 0;
        if (!WriteFile(file, chunk.data(), read, &written, nullptr) || written != read) {
            ok = false;
            err = "Write error";
            break;
        }
    }
    CloseHandle(file);
    return ok;
}

} // namespace sl
