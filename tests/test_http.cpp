#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "http_client.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
using namespace std::chrono_literals;

void check(bool condition, const char* detail) {
    if (!condition) throw std::runtime_error(detail);
}

struct Socket {
    SOCKET value;
    explicit Socket(SOCKET s) : value(s) { check(s != INVALID_SOCKET, "socket/accept failed"); }
    ~Socket() { closesocket(value); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
};

struct TempFile {
    wchar_t path[MAX_PATH]{};
    TempFile() {
        wchar_t dir[MAX_PATH]{};
        const DWORD count = GetTempPathW(MAX_PATH, dir);
        check(count && count < MAX_PATH, "GetTempPath failed");
        // A zero unique number asks Windows to atomically reserve a previously unused file.
        check(GetTempFileNameW(dir, L"SLT", 0, path) != 0, "GetTempFileName failed");
    }
    ~TempFile() { DeleteFileW(path); }
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
};

void send_all(SOCKET peer, std::string_view bytes) {
    while (!bytes.empty()) {
        const int n = send(peer, bytes.data(), static_cast<int>(std::min<size_t>(bytes.size(), 4093)), 0);
        check(n > 0, "send failed");
        bytes.remove_prefix(static_cast<size_t>(n));
    }
}

void read_request(SOCKET peer, const std::string& expected, const std::string& body) {
    std::string request;
    char buffer[2048];
    for (;;) {
        const int n = recv(peer, buffer, sizeof(buffer), 0);
        check(n > 0, "missing or incomplete request");
        request.append(buffer, n);
        check(request.size() < 65536, "oversized request");
        const auto end = request.find("\r\n\r\n");
        if (end == std::string::npos || request.size() < end + 4 + body.size()) continue;
        check(request.starts_with(expected + " HTTP/"), "method, path or query differs");
        check(request.substr(end + 4) == body, "POST body differs");
        if (!body.empty()) check(request.find("X-Test-Value: offline\r\n") != std::string::npos, "custom header missing");
        return;
    }
}

// Serve a single HTTP exchange on a fresh OS-assigned IPv4 loopback port. The main
// thread holds the accepted socket until the client completes, even during cancellation.
template<class Client, class Serve>
auto exchange(const std::string& request, const std::string& body, Client client, Serve serve) {
    Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int length = sizeof(address);
    check(bind(listener.value, reinterpret_cast<sockaddr*>(&address), length) == 0, "bind failed");
    check(getsockname(listener.value, reinterpret_cast<sockaddr*>(&address), &length) == 0, "getsockname failed");
    check(listen(listener.value, 1) == 0, "listen failed");
    const auto url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + request.substr(request.find(' ') + 1);
    auto result = std::async(std::launch::async, client, url);
    fd_set readable{};
    FD_ZERO(&readable);
    FD_SET(listener.value, &readable);
    timeval limit{5, 0};
    check(select(0, &readable, nullptr, nullptr, &limit) == 1, "loopback connection timed out");
    Socket peer(accept(listener.value, nullptr, nullptr));
    const DWORD timeout = 5000;
    for (int option : {SO_RCVTIMEO, SO_SNDTIMEO}) {
        check(setsockopt(peer.value, SOL_SOCKET, option, reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == 0,
              "setting loopback timeouts failed");
    }
    read_request(peer.value, request, body);
    serve(peer.value, result);
    check(result.wait_for(5s) == std::future_status::ready, "client did not finish after response");
    return result.get();
}

std::string response_headers(size_t length) {
    return "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + std::to_string(length) + "\r\n\r\n";
}

void tests() {
    std::string bytes(96 * 1024 + 137, '\0');
    for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<char>((73 * i + i / 256) & 0xff);
    auto get = [](const std::string& url) { return sl::http_request("GET", url, {}, {}, 5000); };
    auto response = exchange("GET /tracks?q=blue%20sky&offset=12", {}, get, [&](SOCKET peer, auto&) {
        send_all(peer, response_headers(bytes.size()));
        send_all(peer, bytes);
    });
    check(response.status_code == 200 && response.error.empty() && response.body == bytes, "large GET differs");

    const std::string body = R"({"name":"Тест","count":17})";
    auto post = [&](const std::string& url) {
        return sl::http_request("POST", url, {{"Content-Type", "application/json"}, {"X-Test-Value", "offline"}}, body, 5000);
    };
    response = exchange("POST /echo", body, post, [&](SOCKET peer, auto&) {
        send_all(peer, response_headers(body.size()));
        send_all(peer, body);
    });
    check(response.status_code == 200 && response.error.empty() && response.body == body, "POST echo differs");

    TempFile file;
    std::string error;
    auto download = [&](const std::string& url) { return sl::http_download_file(url, file.path, error, 5000); };
    bool saved = exchange("GET /file?part=1", {}, download, [&](SOCKET peer, auto&) {
        send_all(peer, "HTTP/1.1 200 OK\r\nConnection: close\r\nTransfer-Encoding: chunked\r\n\r\n");
        std::string_view rest(bytes);
        while (!rest.empty()) {
            const auto chunk = rest.substr(0, 8191);
            char hex[32]{};
            std::snprintf(hex, sizeof(hex), "%x\r\n", static_cast<unsigned>(chunk.size()));
            send_all(peer, hex);
            send_all(peer, chunk);
            send_all(peer, "\r\n");
            rest.remove_prefix(chunk.size());
        }
        send_all(peer, "0\r\n\r\n");
    });
    check(saved && error.empty(), "file download failed");
    const auto read_saved = [&file] {
        std::ifstream in(std::filesystem::path(file.path), std::ios::binary);
        check(in.is_open(), "downloaded file cannot be read");
        return std::string(std::istreambuf_iterator<char>{in}, {});
    };
    check(read_saved() == bytes, "chunked file differs");

    auto truncated = [&](SOCKET peer, auto&) {
        send_all(peer, response_headers(bytes.size()));
        send_all(peer, std::string_view(bytes).substr(0, 18000));
        check(shutdown(peer, SD_SEND) == 0, "early EOF failed");
    };
    response = exchange("GET /truncated", {}, get, truncated);
    check(!response.error.empty(), "truncated HTTP response reported as success");
    error.clear();
    saved = exchange("GET /truncated-file", {}, download, truncated);
    check(!saved && !error.empty(), "truncated file reported as success");
    check(read_saved() == bytes, "interrupted download replaced the previous file");
    check(!std::filesystem::exists(std::wstring(file.path) + L".part"), "partial file left on disk");

    // Must run last: stop_http_requests() is process-wide and irreversible. The server
    // has received the request, but deliberately withholds headers for the entire wait.
    auto slow = [](const std::string& url) { return sl::http_request("GET", url, {}, {}, 30000); };
    response = exchange("GET /pending", {}, slow, [](SOCKET, auto& result) {
        check(result.wait_for(0s) == std::future_status::timeout, "long request already finished");
        const auto deadline = std::chrono::steady_clock::now() + 3s;
        sl::stop_http_requests();
        check(result.wait_until(deadline) == std::future_status::ready && std::chrono::steady_clock::now() < deadline,
              "cancelling the in-flight request took 3 seconds or longer");
    });
    check(!response.error.empty(), "cancelled request reported as success");
}
} // namespace

int main() {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return 1;
    int status = 0;
    try {
        tests();
        std::puts("ALL OFFLINE HTTP TESTS PASSED");
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "HTTP test failed: %s\n", ex.what());
        status = 1;
    }
    WSACleanup();
    return status;
}
