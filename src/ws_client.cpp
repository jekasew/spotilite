#include <winsock2.h>
#include <ws2tcpip.h>
#include "ws_client.hpp"
#include "crypto_util.hpp"
#include "utf8.hpp"
#include <cstring>

namespace sl {

namespace {
constexpr SOCKET kInvalidSock = INVALID_SOCKET;

int connect_with_cancel(SOCKET s, sockaddr_in& address, const std::atomic<bool>* running) {
    u_long nonblocking = 1;
    if (ioctlsocket(s, FIONBIO, &nonblocking) != 0) return WSAGetLastError();
    if (::connect(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        int error = WSAGetLastError();
        if (error != WSAEWOULDBLOCK) return error;
        const auto deadline = GetTickCount64() + 5000;
        for (;;) {
            if (running && !running->load()) return WSAEINTR;
            if (GetTickCount64() >= deadline) return WSAETIMEDOUT;
            fd_set writable{}, failed{};
            FD_SET(s, &writable);
            FD_SET(s, &failed);
            timeval timeout{0, 100000};
            int ready = select(0, nullptr, &writable, &failed, &timeout);
            if (ready == SOCKET_ERROR) return WSAGetLastError();
            if (!ready) continue;
            int size = sizeof(error);
            if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) != 0)
                return WSAGetLastError();
            if (error) return error;
            break;
        }
    }
    nonblocking = 0;
    return ioctlsocket(s, FIONBIO, &nonblocking) == 0 ? 0 : WSAGetLastError();
}
}

WsClient::~WsClient() {
    close();
}

bool WsClient::connect_localhost(uint16_t port, std::string& err, const std::atomic<bool>* running) {
    close();
    if (running && !running->load()) return false;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kInvalidSock) {
        err = "socket() failed";
        return false;
    }

    int nodelay = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));

    DWORD timeout = 8000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (int error = connect_with_cancel(s, addr, running)) {
        err = "connect() failed (" + std::to_string(error) + ")";
        closesocket(s);
        return false;
    }

    // Publish before the upgrade so shutdown can also interrupt a stalled handshake.
    {
        std::scoped_lock lock(send_mtx_, socket_mtx_);
        if (running && !running->load()) {
            closesocket(s);
            return false;
        }
        sock_ = static_cast<uintptr_t>(s);
    }

    auto key_bytes = random_bytes(16);
    std::string ws_key = base64_encode(key_bytes.data(), key_bytes.size(), false, true);

    std::string req =
        "GET / HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + std::to_string(port) + "\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: " + ws_key + "\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";

    int sent = ::send(s, req.data(), static_cast<int>(req.size()), 0);
    if (sent != static_cast<int>(req.size())) {
        err = "WS handshake send failed";
        close();
        return false;
    }

    std::string hdr;
    char buf[1024];
    size_t hdr_end = std::string::npos;
    while (hdr.size() < 8192) {
        int r = ::recv(s, buf, sizeof(buf), 0);
        if (r <= 0) {
            err = "WS handshake recv failed";
            close();
            return false;
        }
        hdr.append(buf, static_cast<size_t>(r));
        hdr_end = hdr.find("\r\n\r\n");
        if (hdr_end != std::string::npos) break;
    }
    if (hdr_end == std::string::npos || hdr.find(" 101 ") == std::string::npos) {
        err = "WS upgrade rejected";
        close();
        return false;
    }

    // Preserve any bytes sent immediately after the HTTP 101 header
    size_t tail_off = hdr_end + 4;
    rx_buf_.clear();
    if (tail_off < hdr.size()) {
        rx_buf_.assign(hdr.begin() + static_cast<std::ptrdiff_t>(tail_off), hdr.end());
    }

    // Blocking reads for WS event stream (no spurious 8s idle timeouts)
    DWORD no_timeout = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&no_timeout), sizeof(no_timeout));

    {
        std::lock_guard lock(socket_mtx_);
        if (!running || running->load()) {
            connected_.store(true);
            return true;
        }
    }
    close();
    return false;
}

void WsClient::interrupt() {
    std::lock_guard lock(socket_mtx_);
    connected_.store(false);
    SOCKET s = static_cast<SOCKET>(sock_);
    if (s != kInvalidSock) {
        shutdown(s, SD_BOTH);
        // Winsock may keep an already pending receive blocked after shutdown.
        CancelIoEx(reinterpret_cast<HANDLE>(s), nullptr);
    }
}

void WsClient::close() {
    interrupt();
    std::scoped_lock lock(send_mtx_, socket_mtx_);
    SOCKET s = static_cast<SOCKET>(sock_);
    if (s != kInvalidSock) {
        sock_ = static_cast<uintptr_t>(kInvalidSock);
        closesocket(s);
    }
    rx_buf_.clear();
}

bool WsClient::read_exact(uint8_t* dst, size_t n) {
    size_t copied = 0;
    if (!rx_buf_.empty()) {
        size_t take = (n < rx_buf_.size()) ? n : rx_buf_.size();
        std::memcpy(dst, rx_buf_.data(), take);
        rx_buf_.erase(rx_buf_.begin(), rx_buf_.begin() + static_cast<std::ptrdiff_t>(take));
        copied += take;
    }
    SOCKET s = static_cast<SOCKET>(sock_);
    while (copied < n) {
        if (!connected_.load() || s == kInvalidSock) return false;
        int r = ::recv(s, reinterpret_cast<char*>(dst + copied), static_cast<int>(n - copied), 0);
        if (r <= 0) return false;
        copied += static_cast<size_t>(r);
    }
    return true;
}

bool WsClient::send_frame(uint8_t opcode, const uint8_t* payload, size_t len) {
    std::lock_guard<std::mutex> lk(send_mtx_);
    SOCKET s = static_cast<SOCKET>(sock_);
    if (!connected_.load() || s == kInvalidSock) return false;

    std::vector<uint8_t> frame;
    frame.reserve(14 + len);
    frame.push_back(static_cast<uint8_t>(0x80 | (opcode & 0x0F)));

    if (len < 126) {
        frame.push_back(static_cast<uint8_t>(0x80 | len));
    } else if (len <= 0xFFFF) {
        frame.push_back(0x80 | 126);
        frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        frame.push_back(static_cast<uint8_t>(len & 0xFF));
    } else {
        frame.push_back(0x80 | 127);
        uint64_t l64 = static_cast<uint64_t>(len);
        for (int shift = 56; shift >= 0; shift -= 8) {
            frame.push_back(static_cast<uint8_t>((l64 >> shift) & 0xFF));
        }
    }

    auto mask = random_bytes(4);
    frame.insert(frame.end(), mask.begin(), mask.end());
    size_t hdr_sz = frame.size();
    frame.resize(hdr_sz + len);
    for (size_t i = 0; i < len; ++i) {
        frame[hdr_sz + i] = payload[i] ^ mask[i & 3];
    }

    size_t total = 0;
    while (total < frame.size()) {
        int sent = ::send(s, reinterpret_cast<const char*>(frame.data() + total),
                          static_cast<int>(frame.size() - total), 0);
        if (sent <= 0) {
            interrupt();
            return false;
        }
        total += static_cast<size_t>(sent);
    }
    return true;
}

bool WsClient::send_text(const std::string& text) {
    return send_frame(0x1, reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

bool WsClient::recv_text(std::string& out_text) {
    std::string msg;
    bool in_frag = false;

    for (;;) {
        uint8_t hdr[2];
        if (!read_exact(hdr, 2)) {
            connected_.store(false);
            return false;
        }
        bool fin = (hdr[0] & 0x80) != 0;
        uint8_t opcode = hdr[0] & 0x0F;
        bool masked = (hdr[1] & 0x80) != 0;
        uint64_t len = hdr[1] & 0x7F;

        if (len == 126) {
            uint8_t ext[2];
            if (!read_exact(ext, 2)) { connected_.store(false); return false; }
            len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
        } else if (len == 127) {
            uint8_t ext[8];
            if (!read_exact(ext, 8)) { connected_.store(false); return false; }
            len = 0;
            for (int i = 0; i < 8; ++i) len = (len << 8) | ext[i];
        }

        if (len > 4 * 1024 * 1024) {
            connected_.store(false);
            return false;
        }

        uint8_t mask[4]{};
        if (masked && !read_exact(mask, 4)) {
            connected_.store(false);
            return false;
        }

        std::vector<uint8_t> payload(static_cast<size_t>(len));
        if (len > 0 && !read_exact(payload.data(), static_cast<size_t>(len))) {
            connected_.store(false);
            return false;
        }
        if (masked) {
            for (size_t i = 0; i < payload.size(); ++i) payload[i] ^= mask[i & 3];
        }

        if (opcode == 0x8) { // Close
            send_frame(0x8, nullptr, 0);
            connected_.store(false);
            return false;
        }
        if (opcode == 0x9) { // Ping -> Pong
            send_frame(0xA, payload.data(), payload.size());
            continue;
        }
        if (opcode == 0xA) { // Pong
            continue;
        }

        if (opcode == 0x1 || opcode == 0x2) {
            msg.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
            in_frag = !fin;
            if (fin) {
                out_text = std::move(msg);
                return true;
            }
        } else if (opcode == 0x0 && in_frag) {
            msg.append(reinterpret_cast<const char*>(payload.data()), payload.size());
            if (fin) {
                out_text = std::move(msg);
                return true;
            }
        }
    }
}

} // namespace sl
