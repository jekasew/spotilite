#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace sl {

class WsClient {
public:
    WsClient() = default;
    ~WsClient();

    WsClient(const WsClient&) = delete;
    WsClient& operator=(const WsClient&) = delete;

    bool connect_localhost(uint16_t port, std::string& err, const std::atomic<bool>* running = nullptr);
    // Call interrupt from another thread. The reader owns connect, close and rx_buf_.
    void interrupt();
    void close();
    bool is_connected() const { return connected_.load(); }

    bool send_text(const std::string& text);
    bool recv_text(std::string& out_text);

private:
    uintptr_t sock_ = ~uintptr_t(0);
    std::atomic<bool> connected_{false};
    std::mutex socket_mtx_;
    std::mutex send_mtx_;
    std::vector<uint8_t> rx_buf_;

    bool read_exact(uint8_t* dst, size_t n);
    bool send_frame(uint8_t opcode, const uint8_t* payload, size_t len);
};

} // namespace sl
