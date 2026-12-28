#include <winsock2.h>
#include <ws2tcpip.h>
#include "utf8.hpp"
#include "mini_json.hpp"
#include "crypto_util.hpp"
#include "player_state.hpp"
#include "soloist_manager.hpp"
#include "ws_client.hpp"
#include "config.hpp"
#include "audio_viz.hpp"
#include <cmath>
#include <cassert>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace {

void test_utf8_and_encoding() {
    std::string orig = "Привет, Spotify! 100% / ?=&";
    std::wstring w = sl::utf8_to_wide(orig);
    assert(sl::wide_to_utf8(w) == orig);

    std::string enc = sl::url_encode(orig);
    assert(sl::url_decode(enc) == orig);

    std::vector<uint8_t> raw = {0, 1, 2, 250, 255, 65, 66};
    std::string b64 = sl::base64_encode(raw.data(), raw.size(), false, true);
    assert(sl::base64_decode(b64) == raw);

    std::string b64u = sl::base64_encode(raw.data(), raw.size(), true, false);
    assert(sl::base64_decode(b64u) == raw);

    assert(sl::format_ms(0) == "0:00");
    assert(sl::format_ms(65000) == "1:05");
    assert(sl::format_ms(210000) == "3:30");
}

void test_json() {
    std::string sample = R"({
        "type": "track_changed",
        "position_ms": 12345,
        "playing": true,
        "item": {
            "uri": "spotify:track:abc123",
            "decorations": {
                "identity": {
                    "name": "Тест \u041f\u0440\u0438\u0432\u0435\u0442",
                    "artists": [{"name": "Artist One"}]
                },
                "playback": {"duration_ms": 180000}
            }
        },
        "arr": [1, 2, 3, null, false]
    })";

    sl::JsonValue v;
    assert(sl::parse_json(sample, v));
    assert(v.get("type").as_str() == "track_changed");
    assert(v.get("position_ms").as_i64() == 12345);
    assert(v.get("playing").as_bool() == true);
    assert(v.get("item").get("uri").as_str() == "spotify:track:abc123");
    assert(v.get("item").get("decorations").get("identity").get("name").as_str() == "Тест Привет");
    assert(v.get("item").get("decorations").get("playback").get("duration_ms").as_i64() == 180000);
    assert(v.get("arr").as_arr().size() == 5);
    assert(v.get("arr").as_arr()[3].is_null());

    std::string dumped = v.dump();
    sl::JsonValue v2;
    assert(sl::parse_json(dumped, v2));
    assert(v2.get("item").get("decorations").get("identity").get("name").as_str() == "Тест Привет");
}

void test_crypto() {
    std::string secret = "spak_test_secret_12345_!@#";
    std::string enc = sl::dpapi_encrypt_b64(secret);
    assert(!enc.empty());
    assert(enc != secret);
    assert(sl::dpapi_decrypt_b64(enc) == secret);

    auto h1 = sl::sha256_bytes("abc");
    assert(h1.size() == 32);
    // SHA-256("abc") starts with ba 78 16 bf
    assert(h1[0] == 0xba && h1[1] == 0x78 && h1[2] == 0x16 && h1[3] == 0xbf);
}

void test_player_interpolation() {
    sl::PlayerSnapshot snap;
    snap.playing = true;
    snap.buffering = false;
    snap.duration_ms = 100000;
    snap.position_ms = 10000;
    snap.position_anchor_tick = 1000;
    snap.speed = 1.0;

    assert(snap.interpolated_position_ms(6000) == 15000);
    assert(snap.interpolated_position_ms(200000) == 100000);
    snap.playing = false;
    assert(snap.interpolated_position_ms(6000) == 10000);
}

void test_websocket_loopback() {
    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    assert(srv != INVALID_SOCKET);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    assert(bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    int addrlen = sizeof(addr);
    assert(getsockname(srv, reinterpret_cast<sockaddr*>(&addr), &addrlen) == 0);
    uint16_t port = ntohs(addr.sin_port);
    assert(listen(srv, 1) == 0);

    std::thread server_thr([srv]() {
        SOCKET cli = accept(srv, nullptr, nullptr);
        assert(cli != INVALID_SOCKET);

        char buf[2048]{};
        int r = recv(cli, buf, sizeof(buf) - 1, 0);
        assert(r > 0);
        std::string resp =
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: dummy\r\n\r\n";
        send(cli, resp.data(), static_cast<int>(resp.size()), 0);

        // Send a server text frame: {"type":"auth_state","authenticated":true}
        std::string msg = R"({"type":"auth_state","authenticated":true})";
        std::vector<uint8_t> frame;
        frame.push_back(0x81);
        frame.push_back(static_cast<uint8_t>(msg.size()));
        frame.insert(frame.end(), msg.begin(), msg.end());
        send(cli, reinterpret_cast<const char*>(frame.data()), static_cast<int>(frame.size()), 0);

        // Receive masked client frame
        uint8_t hdr[2]{};
        assert(recv(cli, reinterpret_cast<char*>(hdr), 2, MSG_WAITALL) == 2);
        assert((hdr[0] & 0x0F) == 0x1);
        assert((hdr[1] & 0x80) != 0);
        size_t plen = hdr[1] & 0x7F;
        uint8_t mask[4]{};
        assert(recv(cli, reinterpret_cast<char*>(mask), 4, MSG_WAITALL) == 4);
        std::string client_msg(plen, '\0');
        assert(recv(cli, client_msg.data(), static_cast<int>(plen), MSG_WAITALL) == static_cast<int>(plen));
        for (size_t i = 0; i < plen; ++i) client_msg[i] ^= mask[i & 3];
        assert(client_msg == R"({"type":"command","command":"pause"})");

        closesocket(cli);
        closesocket(srv);
    });

    sl::WsClient ws;
    std::string err;
    assert(ws.connect_localhost(port, err));
    std::string got;
    assert(ws.recv_text(got));
    assert(got == R"({"type":"auth_state","authenticated":true})");
    assert(ws.send_text(R"({"type":"command","command":"pause"})"));
    ws.close();
    server_thr.join();
}

void test_real_soloist_json() {
    sl::SoloistManager mgr;
    std::string now_json = R"({
        "type": "playback_state",
        "status": "playing",
        "is_active": true,
        "volume": 40,
        "position": {"position_ms": 83035, "timestamp_ms": 1797731606934, "speed": 1},
        "item": {
            "uri": "spotify:track:2fZUqNHa6gSskIpsMA6Nuq",
            "entity_type": "track",
            "decorations": {
                "identity": {"name": "andy warhol"},
                "visual_identity": {
                    "cover": [
                        {"url": "https://i.scdn.co/image/small", "size": "small"},
                        {"url": "https://i.scdn.co/image/default", "size": "default"}
                    ]
                },
                "parent": {"entity": {"decorations": {"identity": {"name": "Shh..."}}}},
                "creators": [{"entity": {"decorations": {"identity": {"name": "Kai Angel"}}}}],
                "playback": {"duration_ms": 176640}
            }
        }
    })";
    mgr.apply_json_event(now_json);
    auto snap = mgr.snapshot();
    assert(snap.playing == true);
    assert(snap.track_name == "andy warhol");
    assert(snap.artist_name == "Kai Angel");
    assert(snap.album_name == "Shh...");
    assert(snap.cover_url == "https://i.scdn.co/image/default");
    assert(snap.position_ms == 83035);
    assert(snap.duration_ms == 176640);

    std::string queue_json = R"({
        "type": "queue_changed",
        "previous": [],
        "upcoming": [
            {
                "uid": "u1",
                "source": "autoplay",
                "item": {
                    "uri": "spotify:track:5c5PYbVqMGltm76SjqmF0o",
                    "entity_type": "track",
                    "decorations": {
                        "identity": {"name": "днями и ночами"},
                        "parent": {"entity": {"decorations": {"identity": {"name": "sweet and tearz"}}}},
                        "creators": [
                            {"entity": {"decorations": {"identity": {"name": "BUSHIDO ZHO"}}}},
                            {"entity": {"decorations": {"identity": {"name": "Scally Milano"}}}}
                        ],
                        "playback": {"duration_ms": 142000}
                    }
                }
            },
            {
                "uid": "u2",
                "source": "queue",
                "item": {
                    "uri": "spotify:track:2O9gTMtQz4mSnn0z58o5x5",
                    "entity_type": "track",
                    "decorations": {
                        "identity": {"name": "ЗНАК"},
                        "creators": [{"entity": {"decorations": {"identity": {"name": "Toxi$"}}}}],
                        "playback": {"duration_ms": 216000}
                    }
                }
            }
        ]
    })";
    mgr.apply_json_event(queue_json);
    snap = mgr.snapshot();
    assert(snap.queue.size() == 2);
    assert(snap.queue[0].title == "днями и ночами");
    assert(snap.queue[0].subtitle == "BUSHIDO ZHO, Scally Milano");
    assert(snap.queue[0].source == "autoplay");
    assert(snap.queue[0].duration_ms == 142000);
    assert(snap.queue[1].title == "ЗНАК");
    assert(snap.queue[1].subtitle == "В очереди • Toxi$");
    assert(snap.queue[1].source == "queue");
}

} // namespace

void test_lrc_filter_and_hotkeys() {
    assert(sl::utf8_contains_icase("Привет, Spotify Мир", "SPOTIFY"));
    assert(sl::utf8_contains_icase("Привет, Spotify Мир", "привет"));
    assert(!sl::utf8_contains_icase("Hello World", "Missing"));

    std::string lrc = "[00:12.50] First line\n[01:02.00][01:30.25] Chorus line\n";
    auto lines = sl::parse_lrc_lines(lrc);
    assert(lines.size() == 3);
    assert(lines[0].time_ms == 12500 && lines[0].text == "First line");
    assert(lines[1].time_ms == 62000 && lines[1].text == "Chorus line");
    assert(lines[2].time_ms == 90250 && lines[2].text == "Chorus line");

    UINT mods = 0, vk = 0;
    assert(sl::parse_hotkey_spec("Ctrl+Alt+Space", mods, vk));
    assert((mods & MOD_CONTROL) && (mods & MOD_ALT) && vk == VK_SPACE);
    assert(sl::format_hotkey_spec(MOD_CONTROL | MOD_ALT, VK_SPACE) == "Ctrl+Alt+Space");
    assert(sl::parse_hotkey_spec("F9", mods, vk) && vk == VK_F9);
}

void test_visualizer_fft() {
    std::array<float, sl::kVizFftSize> sine{};
    for (size_t i = 0; i < sl::kVizFftSize; ++i) {
        sine[i] = 0.6f * std::sin(6.2831853f * 100.0f * static_cast<float>(i) / 48000.0f);
    }
    float macro = 0.32f;
    std::array<float, sl::kVizBands> bands{};
    sl::compute_musical_bands(sine, 0, 48000, macro, bands);
    // Bass band around 100 Hz should be active while top treble bands remain near zero
    float bass_peak = std::max(bands[2], std::max(bands[3], bands[4]));
    assert(bass_peak > 0.3f);
    assert(bands[sl::kVizBands - 1] < bass_peak * 0.35f);

    std::array<float, sl::kVizFftSize> silence{};
    sl::compute_musical_bands(silence, 0, 48000, macro, bands);
    for (float b : bands) assert(b == 0.0f);
}

int main() {
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    test_utf8_and_encoding();
    test_json();
    test_crypto();
    test_player_interpolation();
    test_websocket_loopback();
    test_real_soloist_json();
    test_lrc_filter_and_hotkeys();
    test_visualizer_fft();
    WSACleanup();
    std::printf("ALL SPOTILITE CORE TESTS PASSED\n");
    return 0;
}
