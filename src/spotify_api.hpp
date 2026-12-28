#pragma once

#include "config.hpp"
#include "player_state.hpp"
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace sl {

struct SearchResults {
    std::vector<TrackItem> tracks;
    std::vector<TrackItem> playlists;
    std::vector<TrackItem> albums;
    std::string error;
};

struct PagedTracks {
    std::vector<TrackItem> items;
    bool has_more = false;
    int total = 0;
};

class SpotifyApi {
public:
    explicit SpotifyApi(AppConfig& cfg);

    bool is_signed_in() const;
    void sign_out();

    // Blocking OAuth2 PKCE flow (call on worker thread). Listens on 127.0.0.1:8989/callback.
    bool login_pkce(std::string& err, const std::atomic<bool>* cancel_flag = nullptr);

    SearchResults search(const std::string& query);
    std::vector<TrackItem> get_saved_tracks(int offset, int limit, std::string& err, bool* has_more = nullptr);
    std::vector<TrackItem> get_playlists(int offset, int limit, std::string& err, bool* has_more = nullptr);
    PagedTracks get_playlist_items(const std::string& playlist_uri, int offset, int limit, std::string& err);
    PagedTracks get_album_tracks(const std::string& album_uri, const std::string& album_name, const std::string& cover_url, int offset, int limit, std::string& err);
    std::vector<TrackItem> get_top_tracks(int limit, std::string& err);
    std::vector<std::string> get_top_artist_names(int limit, std::string& err);
    std::vector<TrackItem> get_recently_played(int limit, std::string& err);
    std::vector<TrackItem> build_taste_recommendations(const std::string& current_artist, uint32_t seed_salt, std::string& note_out, std::string& err);
    std::vector<TrackItem> get_queue(std::string& err);
    std::vector<DeviceItem> get_devices(std::string& err);

    bool check_saved_track(const std::string& track_uri);
    std::vector<int> check_saved_tracks(const std::vector<std::string>& track_uris);
    bool set_saved_track(const std::string& track_uri, bool save, std::string& err);
    bool fetch_lyrics_lrclib(const std::string& artist, const std::string& track, const std::string& album, int64_t duration_ms, LyricsData& out);
    bool play_uri(const std::string& uri, const std::string& device_id, std::string& err);
    bool play_uris(const std::vector<std::string>& uris, int offset_pos, const std::string& preferred_device_name, std::string& err);
    bool play_in_context(const std::string& context_uri, const std::string& track_uri, const std::string& preferred_device_name, std::string& err);
    bool add_to_queue(const std::string& uri, std::string& err);
    bool transfer_playback(const std::string& device_id, bool play, std::string& err);
    bool fetch_player_state(PlayerSnapshot& out, std::string& err);
    bool fetch_current_track_meta(const std::string& expected_uri, std::string& artist, std::string& album, std::string& cover_url);

    // Remote Web API transport commands (for remote-only Spotify Connect mode)
    bool remote_play(std::string& err);
    bool remote_pause(std::string& err);
    bool remote_next(std::string& err);
    bool remote_prev(std::string& err);
    bool remote_seek(int64_t pos_ms, std::string& err);
    bool remote_volume(int vol, std::string& err);
    bool remote_shuffle(bool on, std::string& err);
    bool remote_repeat(const std::string& mode, std::string& err);

private:
    AppConfig& cfg_;
    std::mutex refresh_mutex_;
    uint64_t auth_generation_ = 0; // guarded by config_mutex

    bool ensure_valid_token(std::string& token_out, std::string& err, bool rejected = false);
    bool api_call(const std::string& method, const std::string& path_and_query,
                  const std::string& body, int& status_out, std::string& resp_out, std::string& err);
    bool play_payload_with_fallback(const std::string& payload, const std::string& preferred_device_name, std::string& err);
};

} // namespace sl
