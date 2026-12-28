#include <winsock2.h>
#include <ws2tcpip.h>
#include "spotify_api.hpp"
#include "crypto_util.hpp"
#include "http_client.hpp"
#include "mini_json.hpp"
#include "utf8.hpp"
#include <shellapi.h>
#include <ctime>

namespace sl {

namespace {
constexpr uint16_t kOAuthPort = 8989;
constexpr const char* kRedirectUri = "http://127.0.0.1:8989/callback";
constexpr const char* kScopes =
    "user-read-playback-state user-modify-playback-state user-read-currently-playing "
    "user-library-read user-library-modify playlist-read-private playlist-read-collaborative "
    "user-top-read user-read-recently-played";

std::string extract_spotify_id(const std::string& uri) {
    auto pos = uri.rfind(':');
    return (pos != std::string::npos) ? uri.substr(pos + 1) : uri;
}

std::string pick_image_url(const JsonValue& images) {
    if (!images.is_arr() || images.as_arr().empty()) return {};
    const auto& arr = images.as_arr();
    // Spotify usually orders largest first; pick medium/smallest readable thumbnail (~300px or last/middle) to minimize RAM
    if (arr.size() >= 2) return arr[1].get("url").as_str();
    return arr[0].get("url").as_str();
}

TrackItem parse_web_track(const JsonValue& tr) {
    TrackItem item;
    item.uri = tr.get("uri").as_str();
    item.title = tr.get("name").as_str();
    item.duration_ms = tr.get("duration_ms").as_i64(0);

    std::string artists;
    for (const auto& a : tr.get("artists").as_arr()) {
        std::string n = a.get("name").as_str();
        if (!n.empty()) {
            if (!artists.empty()) artists += ", ";
            artists += n;
        }
    }
    item.subtitle = artists;
    const JsonValue& alb = tr.get("album");
    if (alb.is_obj()) {
        item.album = alb.get("name").as_str();
        item.cover_url = pick_image_url(alb.get("images"));
    }
    return item;
}

std::string extract_query_param(const std::string& query, const std::string& key) {
    size_t pos = 0;
    while (pos < query.size()) {
        size_t amp = query.find('&', pos);
        std::string part = (amp == std::string::npos) ? query.substr(pos) : query.substr(pos, amp - pos);
        size_t eq = part.find('=');
        if (eq != std::string::npos && part.substr(0, eq) == key) {
            return url_decode(part.substr(eq + 1));
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return {};
}
} // namespace

SpotifyApi::SpotifyApi(AppConfig& cfg) : cfg_(cfg) {}

bool SpotifyApi::is_signed_in() const {
    std::lock_guard lock(config_mutex);
    return !cfg_.refresh_token.empty() || !cfg_.access_token.empty();
}

void SpotifyApi::sign_out() {
    std::lock_guard lock(config_mutex);
    ++auth_generation_;
    cfg_.access_token.clear();
    cfg_.refresh_token.clear();
    cfg_.token_expires_at = 0;
    save_config(cfg_);
}

bool SpotifyApi::login_pkce(std::string& err, const std::atomic<bool>* cancel_flag) {
    std::string client_id;
    uint64_t generation;
    {
        std::lock_guard lock(config_mutex);
        generation = auth_generation_;
        client_id = trim(cfg_.spotify_client_id);
    }
    if (client_id.empty()) {
        err = "Сначала укажите Spotify Client ID в Настройках.";
        return false;
    }

    std::string verifier = random_url_token(48);
    auto hash = sha256_bytes(verifier);
    std::string challenge = base64_encode(hash.data(), hash.size(), true, false);
    std::string state = random_url_token(16);

    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (srv == INVALID_SOCKET) {
        err = "Ошибка создания локального сокета";
        return false;
    }
    int reuse = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kOAuthPort);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(srv, 4) != 0) {
        closesocket(srv);
        err = "Порт 8989 занят (возможно, запущен Spotifast). Закройте приложение на порту 8989.";
        return false;
    }

    std::string auth_url =
        "https://accounts.spotify.com/authorize"
        "?client_id=" + url_encode(client_id) +
        "&response_type=code"
        "&redirect_uri=" + url_encode(kRedirectUri) +
        "&code_challenge_method=S256"
        "&code_challenge=" + url_encode(challenge) +
        "&state=" + url_encode(state) +
        "&scope=" + url_encode(kScopes);

    if (cancel_flag && cancel_flag->load()) {
        closesocket(srv);
        err = "Авторизация отменена";
        return false;
    }
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", utf8_to_wide(auth_url).c_str(),
                                               nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
        closesocket(srv);
        err = "Не удалось открыть браузер для входа";
        return false;
    }

    std::string auth_code;
    std::string oauth_err;
    for (int step = 0; step < 480; ++step) { // 120 seconds max
        if (cancel_flag && cancel_flag->load()) {
            oauth_err = "Авторизация отменена";
            break;
        }
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(srv, &rfds);
        timeval tv{0, 250000};
        int ready = select(0, &rfds, nullptr, nullptr, &tv);
        if (ready <= 0) continue;

        SOCKET cli = accept(srv, nullptr, nullptr);
        if (cli == INVALID_SOCKET) continue;

        DWORD timeout = 1000;
        if (setsockopt(cli, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout)) != 0) {
            closesocket(cli);
            continue;
        }

        char buf[4096]{};
        int r = recv(cli, buf, sizeof(buf) - 1, 0);
        if (r > 0) {
            std::string req(buf, static_cast<size_t>(r));
            size_t sp1 = req.find(' ');
            size_t sp2 = (sp1 != std::string::npos) ? req.find(' ', sp1 + 1) : std::string::npos;
            std::string target = (sp1 != std::string::npos && sp2 != std::string::npos)
                                     ? req.substr(sp1 + 1, sp2 - sp1 - 1)
                                     : "";
            if (target.rfind("/callback", 0) == 0) {
                size_t qpos = target.find('?');
                std::string query = (qpos != std::string::npos) ? target.substr(qpos + 1) : "";
                std::string got_state = extract_query_param(query, "state");
                std::string got_code = extract_query_param(query, "code");
                std::string got_err = extract_query_param(query, "error");

                std::string html;
                if (!got_err.empty() || got_state != state || got_code.empty()) {
                    oauth_err = !got_err.empty() ? ("Spotify: " + got_err) : "Некорректный OAuth ответ";
                    html = "<html><body style='background:#0d0f12;color:#e6edf3;font-family:Segoe UI;padding:32px'>"
                           "<h2>Ошибка входа</h2><p>Закройте вкладку и попробуйте снова.</p></body></html>";
                } else {
                    auth_code = got_code;
                    html = "<html><body style='background:#0d0f12;color:#e6edf3;font-family:Segoe UI;padding:32px'>"
                           "<h2 style='color:#1ed760'>SpotiLite подключён!</h2>"
                           "<p>Можно закрыть эту вкладку браузера и вернуться в плеер.</p></body></html>";
                }
                std::string resp =
                    "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: " +
                    std::to_string(html.size()) + "\r\n\r\n" + html;
                send(cli, resp.data(), static_cast<int>(resp.size()), 0);
                closesocket(cli);
                break;
            }
        }
        closesocket(cli);
    }

    closesocket(srv);

    if (cancel_flag && cancel_flag->load()) {
        err = "Авторизация отменена";
        return false;
    }
    if (auth_code.empty()) {
        err = oauth_err.empty() ? "Таймаут ожидания входа в браузере" : oauth_err;
        return false;
    }

    std::string form =
        "grant_type=authorization_code"
        "&code=" + url_encode(auth_code) +
        "&redirect_uri=" + url_encode(kRedirectUri) +
        "&client_id=" + url_encode(client_id) +
        "&code_verifier=" + url_encode(verifier);

    HttpResponse hr = http_request(
        "POST",
        "https://accounts.spotify.com/api/token",
        {{"Content-Type", "application/x-www-form-urlencoded"}},
        form);

    if (!hr.error.empty()) {
        err = hr.error;
        return false;
    }
    JsonValue j;
    if (!parse_json(hr.body, j) || hr.status_code != 200 || j.get("access_token").as_str().empty()) {
        err = "Token exchange error (" + std::to_string(hr.status_code) + ")";
        return false;
    }

    {
        std::lock_guard lock(config_mutex);
        if ((cancel_flag && cancel_flag->load()) || generation != auth_generation_ ||
            client_id != trim(cfg_.spotify_client_id)) {
            err = "Авторизация отменена";
            return false;
        }
        ++auth_generation_;
        cfg_.access_token = j.get("access_token").as_str();
        cfg_.refresh_token = j.get("refresh_token").as_str();
        int64_t exp = j.get("expires_in").as_i64(3600);
        cfg_.token_expires_at = static_cast<int64_t>(std::time(nullptr)) + exp;
        save_config(cfg_);
    }
    return true;
}

bool SpotifyApi::ensure_valid_token(std::string& token_out, std::string& err, bool rejected) {
    // Only API workers wait for another refresh. The UI can read the current
    // login state or sign out while the HTTP request is in flight.
    std::lock_guard refresh_lock(refresh_mutex_);
    std::string refresh_token, client_id;
    uint64_t generation;
    {
        std::lock_guard lock(config_mutex);
        int64_t now = static_cast<int64_t>(std::time(nullptr));
        if (!cfg_.access_token.empty() && now + 60 < cfg_.token_expires_at &&
            (!rejected || token_out != cfg_.access_token)) {
            token_out = cfg_.access_token;
            return true;
        }
        generation = auth_generation_;
        refresh_token = cfg_.refresh_token;
        client_id = trim(cfg_.spotify_client_id);
        if (refresh_token.empty() || client_id.empty()) {
            err = "Выполните вход через Spotify в Настройках";
            return false;
        }
    }

    std::string form =
        "grant_type=refresh_token"
        "&refresh_token=" + url_encode(refresh_token) +
        "&client_id=" + url_encode(client_id);

    HttpResponse hr = http_request(
        "POST",
        "https://accounts.spotify.com/api/token",
        {{"Content-Type", "application/x-www-form-urlencoded"}},
        form);

    if (!hr.error.empty()) {
        err = hr.error;
        return false;
    }
    JsonValue j;
    if (!parse_json(hr.body, j) || hr.status_code != 200 || j.get("access_token").as_str().empty()) {
        err = "Ошибка обновления токена (" + std::to_string(hr.status_code) + ")";
        return false;
    }
    std::lock_guard lock(config_mutex);
    if (generation != auth_generation_ || refresh_token != cfg_.refresh_token || client_id != trim(cfg_.spotify_client_id)) {
        err = "Сеанс Spotify изменился";
        return false;
    }
    cfg_.access_token = j.get("access_token").as_str();
    if (j.has("refresh_token") && !j.get("refresh_token").as_str().empty()) {
        cfg_.refresh_token = j.get("refresh_token").as_str();
    }
    int64_t exp = j.get("expires_in").as_i64(3600);
    cfg_.token_expires_at = static_cast<int64_t>(std::time(nullptr)) + exp;
    save_config(cfg_);
    token_out = cfg_.access_token;
    return true;
}

bool SpotifyApi::api_call(const std::string& method, const std::string& path_and_query,
                          const std::string& body, int& status_out, std::string& resp_out, std::string& err) {
    std::string token;
    if (!ensure_valid_token(token, err)) return false;

    std::string url = "https://api.spotify.com" + path_and_query;
    std::vector<std::pair<std::string, std::string>> hdrs = {
        {"Authorization", "Bearer " + token}
    };
    if (!body.empty()) {
        hdrs.emplace_back("Content-Type", "application/json");
    }

    HttpResponse hr = http_request(method, url, hdrs, body);
    if (!hr.error.empty()) {
        err = hr.error;
        return false;
    }
    if (hr.status_code == 401) {
        if (!ensure_valid_token(token, err, true)) return false;
        hdrs[0].second = "Bearer " + token;
        hr = http_request(method, url, hdrs, body);
        if (!hr.error.empty()) {
            err = hr.error;
            return false;
        }
    }

    status_out = hr.status_code;
    resp_out = std::move(hr.body);
    return true;
}

SearchResults SpotifyApi::search(const std::string& query) {
    SearchResults out;
    if (trim(query).empty()) return out;

    // Spotify Feb 2026 Development Mode caps search at limit=10
    std::string path = "/v1/search?q=" + url_encode(query) + "&type=track,playlist,album&limit=10";
    int status = 0;
    std::string body;
    if (!api_call("GET", path, {}, status, body, out.error)) {
        return out;
    }
    if (status < 200 || status >= 300) {
        out.error = "Поиск HTTP " + std::to_string(status);
        return out;
    }

    JsonValue j;
    if (!parse_json(body, j)) {
        out.error = "Ошибка разбора JSON";
        return out;
    }

    for (const auto& tr : j.get("tracks").get("items").as_arr()) {
        if (!tr.is_obj()) continue;
        TrackItem ti = parse_web_track(tr);
        if (!ti.uri.empty()) out.tracks.push_back(std::move(ti));
    }

    for (const auto& al : j.get("albums").get("items").as_arr()) {
        if (!al.is_obj()) continue;
        TrackItem ai;
        ai.is_playlist = true;
        ai.uri = al.get("uri").as_str();
        ai.title = al.get("name").as_str();
        std::string artists;
        for (const auto& a : al.get("artists").as_arr()) {
            std::string n = a.get("name").as_str();
            if (!n.empty()) {
                if (!artists.empty()) artists += ", ";
                artists += n;
            }
        }
        ai.subtitle = artists.empty() ? "Альбом" : ("Альбом • " + artists);
        ai.cover_url = pick_image_url(al.get("images"));
        if (!ai.uri.empty()) out.albums.push_back(std::move(ai));
    }

    for (const auto& pl : j.get("playlists").get("items").as_arr()) {
        if (!pl.is_obj()) continue;
        TrackItem pi;
        pi.is_playlist = true;
        pi.uri = pl.get("uri").as_str();
        pi.title = pl.get("name").as_str();
        std::string owner = pl.get("owner").get("display_name").as_str();
        pi.subtitle = owner.empty() ? "Плейлист" : ("Плейлист • " + owner);
        pi.cover_url = pick_image_url(pl.get("images"));
        if (!pi.uri.empty()) out.playlists.push_back(std::move(pi));
    }
    return out;
}

std::vector<TrackItem> SpotifyApi::get_saved_tracks(int offset, int limit, std::string& err, bool* has_more) {
    std::vector<TrackItem> items;
    if (has_more) *has_more = false;
    if (limit > 50) limit = 50;
    std::string path = "/v1/me/tracks?limit=" + std::to_string(limit) + "&offset=" + std::to_string(offset);
    int status = 0;
    std::string body;
    if (!api_call("GET", path, {}, status, body, err)) return items;
    if (status < 200 || status >= 300) {
        err = "Любимые треки HTTP " + std::to_string(status);
        return items;
    }
    JsonValue j;
    if (!parse_json(body, j) || !j.get("items").is_arr()) {
        err = "Не удалось прочитать список Любимых";
        return items;
    }
    if (has_more) *has_more = !j.get("next").is_null() && !j.get("next").as_str().empty();
    for (const auto& entry : j.get("items").as_arr()) {
        const JsonValue& tr = entry.has("item") && entry.get("item").is_obj() ? entry.get("item") : entry.get("track");
        if (!tr.is_obj()) continue;
        TrackItem ti = parse_web_track(tr);
        ti.is_liked = 1;
        if (!ti.uri.empty()) items.push_back(std::move(ti));
    }
    return items;
}

std::vector<TrackItem> SpotifyApi::get_playlists(int offset, int limit, std::string& err, bool* has_more) {
    std::vector<TrackItem> items;
    if (has_more) *has_more = false;
    std::string path = "/v1/me/playlists?limit=" + std::to_string(limit) + "&offset=" + std::to_string(offset);
    int status = 0;
    std::string body;
    if (!api_call("GET", path, {}, status, body, err)) return items;
    if (status < 200 || status >= 300) {
        err = "Плейлисты HTTP " + std::to_string(status);
        return items;
    }
    JsonValue j;
    if (!parse_json(body, j) || !j.get("items").is_arr()) {
        err = "Не удалось прочитать список плейлистов";
        return items;
    }
    if (has_more) *has_more = !j.get("next").as_str().empty();
    for (const auto& pl : j.get("items").as_arr()) {
        if (!pl.is_obj()) continue;
        TrackItem pi;
        pi.is_playlist = true;
        pi.uri = pl.get("uri").as_str();
        pi.title = pl.get("name").as_str();
        int64_t total = pl.get("tracks").get("total").as_i64(0);
        if (total <= 0) total = pl.get("items").get("total").as_i64(0);
        pi.subtitle = "Плейлист" + (total > 0 ? (" • " + std::to_string(total) + " тр.") : "");
        pi.cover_url = pick_image_url(pl.get("images"));
        if (!pi.uri.empty()) items.push_back(std::move(pi));
    }
    return items;
}

PagedTracks SpotifyApi::get_playlist_items(const std::string& playlist_uri, int offset, int limit, std::string& err) {
    PagedTracks out;
    std::string id = extract_spotify_id(playlist_uri);
    if (id.empty()) {
        err = "Некорректный ID плейлиста";
        return out;
    }
    if (limit > 50) limit = 50;
    std::string q = "?limit=" + std::to_string(limit) + "&offset=" + std::to_string(offset);

    int status = 0;
    std::string body;
    if (!api_call("GET", "/v1/playlists/" + url_encode(id) + "/items" + q, {}, status, body, err)) {
        return out;
    }
    if (status == 404 || status == 400) {
        err.clear();
        if (!api_call("GET", "/v1/playlists/" + url_encode(id) + "/tracks" + q, {}, status, body, err)) {
            return out;
        }
    }
    if (status < 200 || status >= 300) {
        err = "Треки плейлиста HTTP " + std::to_string(status);
        return out;
    }
    JsonValue j;
    if (!parse_json(body, j) || !j.get("items").is_arr()) {
        err = "Ошибка JSON плейлиста";
        return out;
    }
    out.total = static_cast<int>(j.get("total").as_i64(0));
    out.has_more = !j.get("next").is_null() && !j.get("next").as_str().empty();
    for (const auto& entry : j.get("items").as_arr()) {
        const JsonValue& tr = entry.has("item") && entry.get("item").is_obj() ? entry.get("item") : entry.get("track");
        if (!tr.is_obj()) continue;
        TrackItem ti = parse_web_track(tr);
        if (!ti.uri.empty()) out.items.push_back(std::move(ti));
    }
    return out;
}

PagedTracks SpotifyApi::get_album_tracks(const std::string& album_uri, const std::string& album_name, const std::string& cover_url, int offset, int limit, std::string& err) {
    PagedTracks out;
    std::string id = extract_spotify_id(album_uri);
    if (id.empty()) {
        err = "Некорректный ID альбома";
        return out;
    }
    if (limit > 50) limit = 50;
    std::string path = "/v1/albums/" + url_encode(id) + "/tracks?limit=" + std::to_string(limit) + "&offset=" + std::to_string(offset);
    int status = 0;
    std::string body;
    if (!api_call("GET", path, {}, status, body, err)) return out;
    if (status < 200 || status >= 300) {
        err = "Треки альбома HTTP " + std::to_string(status);
        return out;
    }
    JsonValue j;
    if (!parse_json(body, j) || !j.get("items").is_arr()) {
        err = "Не удалось прочитать список треков альбома";
        return out;
    }
    out.total = static_cast<int>(j.get("total").as_i64(0));
    out.has_more = !j.get("next").is_null() && !j.get("next").as_str().empty();
    for (const auto& tr : j.get("items").as_arr()) {
        if (!tr.is_obj()) continue;
        TrackItem ti = parse_web_track(tr);
        if (ti.album.empty()) ti.album = album_name;
        if (ti.cover_url.empty()) ti.cover_url = cover_url;
        if (!ti.uri.empty()) out.items.push_back(std::move(ti));
    }
    return out;
}

std::vector<TrackItem> SpotifyApi::get_top_tracks(int limit, std::string& err) {
    std::vector<TrackItem> items;
    if (limit > 50) limit = 50;
    std::string path = "/v1/me/top/tracks?time_range=short_term&limit=" + std::to_string(limit);
    int status = 0;
    std::string body;
    if (!api_call("GET", path, {}, status, body, err)) return items;
    if (status == 403) {
        err = "SCOPE_MISSING";
        return items;
    }
    if (status < 200 || status >= 300) {
        err = "Top Tracks HTTP " + std::to_string(status);
        return items;
    }
    JsonValue j;
    if (!parse_json(body, j)) return items;
    for (const auto& tr : j.get("items").as_arr()) {
        if (!tr.is_obj()) continue;
        TrackItem ti = parse_web_track(tr);
        if (!ti.uri.empty()) items.push_back(std::move(ti));
    }
    return items;
}

std::vector<std::string> SpotifyApi::get_top_artist_names(int limit, std::string& err) {
    std::vector<std::string> names;
    if (limit > 50) limit = 50;
    std::string path = "/v1/me/top/artists?time_range=short_term&limit=" + std::to_string(limit);
    int status = 0;
    std::string body;
    if (!api_call("GET", path, {}, status, body, err)) return names;
    if (status == 403) {
        err = "SCOPE_MISSING";
        return names;
    }
    if (status < 200 || status >= 300) {
        err = "Top Artists HTTP " + std::to_string(status);
        return names;
    }
    JsonValue j;
    if (!parse_json(body, j)) return names;
    for (const auto& a : j.get("items").as_arr()) {
        std::string n = a.get("name").as_str();
        if (!n.empty()) names.push_back(std::move(n));
    }
    return names;
}

std::vector<TrackItem> SpotifyApi::get_recently_played(int limit, std::string& err) {
    std::vector<TrackItem> items;
    if (limit > 50) limit = 50;
    std::string path = "/v1/me/player/recently-played?limit=" + std::to_string(limit);
    int status = 0;
    std::string body;
    if (!api_call("GET", path, {}, status, body, err)) return items;
    if (status == 403) {
        err = "SCOPE_MISSING";
        return items;
    }
    if (status < 200 || status >= 300) {
        err = "Recently Played HTTP " + std::to_string(status);
        return items;
    }
    JsonValue j;
    if (!parse_json(body, j)) return items;
    for (const auto& entry : j.get("items").as_arr()) {
        const JsonValue& tr = entry.get("track");
        if (!tr.is_obj()) continue;
        TrackItem ti = parse_web_track(tr);
        if (!ti.uri.empty()) items.push_back(std::move(ti));
    }
    return items;
}

std::vector<TrackItem> SpotifyApi::build_taste_recommendations(const std::string& current_artist, uint32_t seed_salt, std::string& note_out, std::string& err) {
    std::vector<std::string> seed_artists;
    std::vector<std::string> known_uris;

    // 1. Try user's top artists first
    std::string top_err;
    auto top_artists = get_top_artist_names(15, top_err);
    for (auto& a : top_artists) seed_artists.push_back(std::move(a));

    // 2. Also inspect recent saved tracks to collect extra artists and avoid suggesting duplicates
    std::string lib_err;
    auto saved = get_saved_tracks(0, 25, lib_err);
    for (const auto& t : saved) {
        if (!t.uri.empty()) known_uris.push_back(t.uri);
        if (seed_artists.size() < 15 && !t.subtitle.empty()) {
            // Take primary artist before ", "
            auto comma = t.subtitle.find(',');
            std::string primary = trim(comma == std::string::npos ? t.subtitle : t.subtitle.substr(0, comma));
            if (!primary.empty()) {
                bool exists = false;
                for (const auto& s : seed_artists) {
                    if (s == primary) { exists = true; break; }
                }
                if (!exists) seed_artists.push_back(std::move(primary));
            }
        }
    }

    if (!trim(current_artist).empty()) {
        auto comma = current_artist.find(',');
        std::string cur = trim(comma == std::string::npos ? current_artist : current_artist.substr(0, comma));
        if (!cur.empty()) {
            bool exists = false;
            for (const auto& s : seed_artists) {
                if (s == cur) { exists = true; break; }
            }
            if (!exists) seed_artists.insert(seed_artists.begin(), cur);
        }
    }

    if (seed_artists.empty()) {
        err = !lib_err.empty() ? lib_err : (!top_err.empty() && top_err != "SCOPE_MISSING" ? top_err : "Нет данных для подбора (войдите в Spotify или включите трек)");
        return {};
    }

    // Rotate up to 3 seed artists based on seed_salt for fresh discoveries on refresh
    std::vector<std::string> chosen;
    size_t n = seed_artists.size();
    for (size_t k = 0; k < 3 && k < n; ++k) {
        chosen.push_back(seed_artists[(seed_salt + k * 2) % n]);
    }

    std::vector<std::vector<TrackItem>> buckets;
    std::string last_search_err;
    for (const auto& art : chosen) {
        SearchResults sr = search("artist:\"" + art + "\"");
        if (!sr.error.empty()) {
            last_search_err = sr.error;
            continue;
        }
        std::vector<TrackItem> filtered;
        for (auto& tr : sr.tracks) {
            bool is_saved = false;
            for (const auto& ku : known_uris) {
                if (ku == tr.uri) { is_saved = true; break; }
            }
            if (!is_saved) {
                filtered.push_back(std::move(tr));
            }
        }
        // If all 10 were saved, still include a few tracks from search
        if (filtered.empty() && !sr.tracks.empty()) {
            for (auto& tr : sr.tracks) filtered.push_back(std::move(tr));
        }
        if (!filtered.empty()) buckets.push_back(std::move(filtered));
    }

    std::vector<TrackItem> out;
    if (buckets.empty()) {
        err = last_search_err.empty() ? "Не удалось загрузить подборку" : last_search_err;
        return out;
    }

    // Interleave buckets round-robin and deduplicate by URI
    for (size_t idx = 0; idx < 10; ++idx) {
        for (auto& b : buckets) {
            if (idx < b.size()) {
                bool dup = false;
                for (const auto& existing : out) {
                    if (existing.uri == b[idx].uri) { dup = true; break; }
                }
                if (!dup) out.push_back(b[idx]);
            }
        }
    }

    std::string seeds_lbl;
    for (size_t i = 0; i < chosen.size(); ++i) {
        if (i > 0) seeds_lbl += ", ";
        seeds_lbl += chosen[i];
    }
    note_out = "По вашим артистам: " + seeds_lbl;
    if (top_err == "SCOPE_MISSING") {
        note_out += "  (для топа треков перелогиньтесь в ⚙)";
    }
    return out;
}

std::vector<TrackItem> SpotifyApi::get_queue(std::string& err) {
    std::vector<TrackItem> items;
    int status = 0;
    std::string body;
    if (!api_call("GET", "/v1/me/player/queue", {}, status, body, err)) return items;
    if (status < 200 || status >= 300) {
        err = "Очередь HTTP " + std::to_string(status);
        return items;
    }
    JsonValue j;
    if (!parse_json(body, j) || !j.get("queue").is_arr()) {
        err = "Не удалось прочитать очередь";
        return items;
    }
    for (const auto& tr : j.get("queue").as_arr()) {
        if (!tr.is_obj()) continue;
        TrackItem ti = parse_web_track(tr);
        if (!ti.uri.empty()) {
            items.push_back(std::move(ti));
            if (items.size() >= 30) break;
        }
    }
    return items;
}

std::vector<DeviceItem> SpotifyApi::get_devices(std::string& err) {
    std::vector<DeviceItem> out;
    int status = 0;
    std::string body;
    if (!api_call("GET", "/v1/me/player/devices", {}, status, body, err)) return out;
    if (status < 200 || status >= 300) {
        err = "Устройства HTTP " + std::to_string(status);
        return out;
    }
    JsonValue j;
    if (!parse_json(body, j) || !j.get("devices").is_arr()) {
        err = "Не удалось прочитать список устройств";
        return out;
    }
    for (const auto& d : j.get("devices").as_arr()) {
        DeviceItem item;
        item.id = d.get("id").as_str();
        item.name = d.get("name").as_str();
        item.type = d.get("type").as_str();
        item.is_active = d.get("is_active").as_bool(false);
        item.volume_percent = static_cast<int>(d.get("volume_percent").as_i64(50));
        out.push_back(std::move(item));
    }
    return out;
}

bool SpotifyApi::check_saved_track(const std::string& track_uri) {
    auto res = check_saved_tracks({track_uri});
    return !res.empty() && res[0] == 1;
}

std::vector<int> SpotifyApi::check_saved_tracks(const std::vector<std::string>& track_uris) {
    std::vector<int> out(track_uris.size(), -1);
    std::vector<size_t> valid_indices;
    for (size_t i = 0; i < track_uris.size(); ++i) {
        if (track_uris[i].find(":track:") != std::string::npos) {
            valid_indices.push_back(i);
        }
    }
    for (size_t start = 0; start < valid_indices.size(); start += 40) {
        size_t end = std::min(valid_indices.size(), start + 40);
        std::string uris_param;
        std::string ids_param;
        for (size_t k = start; k < end; ++k) {
            if (k > start) {
                uris_param += ',';
                ids_param += ',';
            }
            const std::string& u = track_uris[valid_indices[k]];
            uris_param += url_encode(u);
            ids_param += url_encode(extract_spotify_id(u));
        }

        int status = 0;
        std::string body, err;
        JsonValue j;
        bool ok = api_call("GET", "/v1/me/library/contains?uris=" + uris_param, {}, status, body, err) &&
                  status == 200 && parse_json(body, j) && j.is_arr();
        if (!ok) {
            body.clear();
            err.clear();
            ok = api_call("GET", "/v1/me/tracks/contains?ids=" + ids_param, {}, status, body, err) &&
                 status == 200 && parse_json(body, j) && j.is_arr();
        }
        if (ok) {
            const auto& arr = j.as_arr();
            for (size_t k = start; k < end && (k - start) < arr.size(); ++k) {
                out[valid_indices[k]] = arr[k - start].as_bool(false) ? 1 : 0;
            }
        }
    }
    return out;
}

bool SpotifyApi::fetch_lyrics_lrclib(const std::string& artist, const std::string& track, const std::string& album, int64_t duration_ms, LyricsData& out) {
    out = LyricsData{};
    out.track_title = track;
    out.artist_name = artist;

    std::string tr_clean = trim(track);
    std::string ar_clean = trim(artist);
    if (tr_clean.empty()) {
        out.error = "Нет названия трека для поиска текста";
        return false;
    }

    auto comma = ar_clean.find(',');
    std::string primary_artist = trim(comma == std::string::npos ? ar_clean : ar_clean.substr(0, comma));
    std::vector<std::pair<std::string, std::string>> headers = {
        {"User-Agent", "SpotiLite/1.3 (https://github.com/jekasew/spotilite)"}
    };

    auto fill_from_record = [&](const JsonValue& rec) -> bool {
        if (!rec.is_obj()) return false;
        out.instrumental = rec.get("instrumental").as_bool(false);
        std::string synced = trim(rec.get("syncedLyrics").as_str());
        std::string plain = trim(rec.get("plainLyrics").as_str());
        if (!synced.empty()) {
            out.synced = true;
            out.lines = parse_lrc_lines(synced);
            out.loaded = !out.lines.empty();
            out.source_note = "LRCLIB (синхронизированный текст)";
            return out.loaded;
        }
        if (!plain.empty()) {
            out.synced = false;
            out.lines = split_plain_lyrics(plain);
            out.loaded = !out.lines.empty();
            out.source_note = "LRCLIB (обычный текст)";
            return out.loaded;
        }
        if (out.instrumental) {
            out.loaded = true;
            out.source_note = "LRCLIB (инструментальная композиция)";
            return true;
        }
        return false;
    };

    auto try_exact = [&](const std::string& ar) -> bool {
        if (ar.empty()) return false;
        std::string url = "https://lrclib.net/api/get?track_name=" + url_encode(tr_clean) +
                          "&artist_name=" + url_encode(ar);
        if (!trim(album).empty()) url += "&album_name=" + url_encode(trim(album));
        if (duration_ms > 0) url += "&duration=" + std::to_string(std::max<int64_t>(1, duration_ms / 1000));
        HttpResponse r = http_request("GET", url, headers, {}, 9000);
        if (r.status_code == 200) {
            JsonValue j;
            if (parse_json(r.body, j) && fill_from_record(j)) return true;
        }
        return false;
    };

    if (try_exact(ar_clean)) return true;
    if (primary_artist != ar_clean && try_exact(primary_artist)) return true;

    // Fallback fuzzy search via /api/search
    std::string surl = "https://lrclib.net/api/search?track_name=" + url_encode(tr_clean);
    if (!primary_artist.empty()) surl += "&artist_name=" + url_encode(primary_artist);
    HttpResponse sr = http_request("GET", surl, headers, {}, 9000);
    if (sr.status_code == 200) {
        JsonValue arr;
        if (parse_json(sr.body, arr) && arr.is_arr() && !arr.as_arr().empty()) {
            double target_s = duration_ms > 0 ? static_cast<double>(duration_ms) / 1000.0 : -1.0;
            const JsonValue* best = nullptr;
            double best_score = 1e9;
            for (const auto& item : arr.as_arr()) {
                if (!item.is_obj()) continue;
                bool has_synced = !trim(item.get("syncedLyrics").as_str()).empty();
                bool has_plain = !trim(item.get("plainLyrics").as_str()).empty();
                bool inst = item.get("instrumental").as_bool(false);
                if (!has_synced && !has_plain && !inst) continue;
                double score = has_synced ? 0.0 : (has_plain ? 10.0 : 40.0);
                if (target_s > 0.0 && item.has("duration")) {
                    double dur = item.get("duration").as_num(target_s);
                    score += std::abs(dur - target_s);
                }
                if (!best || score < best_score) {
                    best = &item;
                    best_score = score;
                }
            }
            if (best && fill_from_record(*best)) return true;
        }
    } else if (sr.status_code == 0 && !sr.error.empty()) {
        out.error = "Не удалось подключиться к LRCLIB (" + sr.error + ")";
        return false;
    }

    out.error = "Текст для этого трека не найден в базе LRCLIB";
    return false;
}

bool SpotifyApi::set_saved_track(const std::string& track_uri, bool save, std::string& err) {
    if (track_uri.find(":track:") == std::string::npos) return false;
    std::string method = save ? "PUT" : "DELETE";
    int status = 0;
    std::string body;
    if (api_call(method, "/v1/me/library?uris=" + url_encode(track_uri), {}, status, body, err) &&
        status >= 200 && status < 300) {
        return true;
    }
    std::string id = extract_spotify_id(track_uri);
    if (api_call(method, "/v1/me/tracks?ids=" + url_encode(id), {}, status, body, err) &&
        status >= 200 && status < 300) {
        return true;
    }
    if (err.empty()) err = "Ошибка сохранения лайка (HTTP " + std::to_string(status) + ")";
    return false;
}

bool SpotifyApi::play_uri(const std::string& uri, const std::string& device_id, std::string& err) {
    JsonObject req;
    if (uri.find(":track:") != std::string::npos || uri.find(":episode:") != std::string::npos) {
        req["uris"] = JsonArray{JsonValue(uri)};
    } else {
        req["context_uri"] = uri;
    }
    std::string path = "/v1/me/player/play";
    if (!device_id.empty()) path += "?device_id=" + url_encode(device_id);

    int status = 0;
    std::string body;
    if (!api_call("PUT", path, JsonValue(std::move(req)).dump(), status, body, err)) return false;
    if (status >= 200 && status < 300) return true;
    err = "Play HTTP " + std::to_string(status);
    return false;
}

bool SpotifyApi::play_payload_with_fallback(const std::string& payload, const std::string& preferred_device_name, std::string& err) {
    int status = 0;
    std::string body;
    if (!api_call("PUT", "/v1/me/player/play", payload, status, body, err)) return false;
    if (status >= 200 && status < 300) return true;

    if (status == 404) {
        std::string derr;
        auto devs = get_devices(derr);
        std::string target_id;
        for (const auto& d : devs) {
            if (!preferred_device_name.empty() && d.name == preferred_device_name) {
                target_id = d.id;
                break;
            }
        }
        if (target_id.empty() && !devs.empty()) target_id = devs[0].id;
        if (!target_id.empty()) {
            err.clear();
            if (!api_call("PUT", "/v1/me/player/play?device_id=" + url_encode(target_id), payload, status, body, err)) return false;
            if (status >= 200 && status < 300) return true;
        }
    }
    err = "Play HTTP " + std::to_string(status);
    return false;
}

bool SpotifyApi::play_uris(const std::vector<std::string>& uris, int offset_pos, const std::string& preferred_device_name, std::string& err) {
    if (uris.empty()) {
        err = "Список треков пуст";
        return false;
    }
    JsonArray arr;
    size_t limit = uris.size() > 100 ? 100 : uris.size();
    arr.reserve(limit);
    for (size_t i = 0; i < limit; ++i) {
        arr.emplace_back(uris[i]);
    }
    if (offset_pos < 0 || offset_pos >= static_cast<int>(limit)) offset_pos = 0;

    JsonObject req;
    req["uris"] = std::move(arr);
    JsonObject off;
    off["position"] = offset_pos;
    req["offset"] = std::move(off);
    return play_payload_with_fallback(JsonValue(std::move(req)).dump(), preferred_device_name, err);
}

bool SpotifyApi::play_in_context(const std::string& context_uri, const std::string& track_uri, const std::string& preferred_device_name, std::string& err) {
    if (context_uri.empty()) return play_uri(track_uri, {}, err);
    JsonObject req;
    req["context_uri"] = context_uri;
    if (!track_uri.empty() && track_uri.find(":track:") != std::string::npos) {
        JsonObject off;
        off["uri"] = track_uri;
        req["offset"] = std::move(off);
    }
    return play_payload_with_fallback(JsonValue(std::move(req)).dump(), preferred_device_name, err);
}

bool SpotifyApi::add_to_queue(const std::string& uri, std::string& err) {
    int status = 0;
    std::string body;
    if (!api_call("POST", "/v1/me/player/queue?uri=" + url_encode(uri), {}, status, body, err)) return false;
    if (status >= 200 && status < 300) return true;
    err = "Queue HTTP " + std::to_string(status);
    return false;
}

bool SpotifyApi::transfer_playback(const std::string& device_id, bool play, std::string& err) {
    JsonObject req;
    req["device_ids"] = JsonArray{JsonValue(device_id)};
    req["play"] = play;
    int status = 0;
    std::string body;
    if (!api_call("PUT", "/v1/me/player", JsonValue(std::move(req)).dump(), status, body, err)) return false;
    if (status >= 200 && status < 300) return true;
    err = "Transfer HTTP " + std::to_string(status);
    return false;
}

bool SpotifyApi::fetch_player_state(PlayerSnapshot& out, std::string& err) {
    int status = 0;
    std::string body;
    if (!api_call("GET", "/v1/me/player", {}, status, body, err)) return false;
    if (status == 204) {
        out.playing = false;
        out.authenticated = true;
        out.status_text = "Нет активного устройства Spotify";
        return true;
    }
    if (status < 200 || status >= 300) {
        err = "Player HTTP " + std::to_string(status);
        return false;
    }
    JsonValue j;
    if (!parse_json(body, j)) return false;
    out.authenticated = true;
    out.playing = j.get("is_playing").as_bool(false);
    out.shuffle = j.get("shuffle_state").as_bool(false);
    out.repeat_mode = j.get("repeat_state").as_str("off");
    out.position_ms = j.get("progress_ms").as_i64(0);
    out.position_anchor_tick = GetTickCount64();

    const JsonValue& dev = j.get("device");
    if (dev.is_obj()) {
        out.active_device_name = dev.get("name").as_str();
        out.volume = static_cast<int>(dev.get("volume_percent").as_i64(50));
        out.is_active_device = dev.get("is_active").as_bool(false);
    }

    const JsonValue& item = j.get("item");
    if (item.is_obj()) {
        TrackItem ti = parse_web_track(item);
        out.track_uri = ti.uri;
        out.track_name = ti.title;
        out.artist_name = ti.subtitle;
        out.album_name = ti.album;
        out.cover_url = ti.cover_url;
        out.duration_ms = ti.duration_ms;
    }
    out.status_text = out.active_device_name.empty()
        ? "Пульт Connect"
        : ("Устройство: " + out.active_device_name);
    return true;
}

bool SpotifyApi::fetch_current_track_meta(const std::string& expected_uri, std::string& artist, std::string& album, std::string& cover_url) {
    int status = 0;
    std::string body, err;
    if (!api_call("GET", "/v1/me/player/currently-playing", {}, status, body, err) || status != 200) {
        return false;
    }
    JsonValue j;
    if (!parse_json(body, j)) return false;
    const JsonValue& item = j.get("item");
    if (!item.is_obj()) return false;
    if (!expected_uri.empty() && item.get("uri").as_str() != expected_uri) return false;
    TrackItem ti = parse_web_track(item);
    artist = ti.subtitle;
    album = ti.album;
    cover_url = ti.cover_url;
    return true;
}

bool SpotifyApi::remote_play(std::string& err) {
    int status = 0; std::string body;
    return api_call("PUT", "/v1/me/player/play", "{}", status, body, err) && status >= 200 && status < 300;
}

bool SpotifyApi::remote_pause(std::string& err) {
    int status = 0; std::string body;
    return api_call("PUT", "/v1/me/player/pause", {}, status, body, err) && status >= 200 && status < 300;
}

bool SpotifyApi::remote_next(std::string& err) {
    int status = 0; std::string body;
    return api_call("POST", "/v1/me/player/next", {}, status, body, err) && status >= 200 && status < 300;
}

bool SpotifyApi::remote_prev(std::string& err) {
    int status = 0; std::string body;
    return api_call("POST", "/v1/me/player/previous", {}, status, body, err) && status >= 200 && status < 300;
}

bool SpotifyApi::remote_seek(int64_t pos_ms, std::string& err) {
    int status = 0; std::string body;
    return api_call("PUT", "/v1/me/player/seek?position_ms=" + std::to_string(pos_ms), {}, status, body, err) && status >= 200 && status < 300;
}

bool SpotifyApi::remote_volume(int vol, std::string& err) {
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    int status = 0; std::string body;
    return api_call("PUT", "/v1/me/player/volume?volume_percent=" + std::to_string(vol), {}, status, body, err) && status >= 200 && status < 300;
}

bool SpotifyApi::remote_shuffle(bool on, std::string& err) {
    int status = 0; std::string body;
    return api_call("PUT", std::string("/v1/me/player/shuffle?state=") + (on ? "true" : "false"), {}, status, body, err) && status >= 200 && status < 300;
}

bool SpotifyApi::remote_repeat(const std::string& mode, std::string& err) {
    int status = 0; std::string body;
    return api_call("PUT", "/v1/me/player/repeat?state=" + url_encode(mode), {}, status, body, err) && status >= 200 && status < 300;
}

} // namespace sl
