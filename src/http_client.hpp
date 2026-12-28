#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sl {

void stop_http_requests();

struct HttpResponse {
    int status_code = 0;
    std::string body;
    std::string error;
};

HttpResponse http_request(
    const std::string& method,
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& headers = {},
    const std::string& body = {},
    int timeout_ms = 12000);

bool http_download_bytes(const std::string& url, std::vector<uint8_t>& out, std::string& err, int timeout_ms = 15000);
bool http_download_file(const std::string& url, const std::wstring& dest_path, std::string& err, int timeout_ms = 60000);

} // namespace sl
