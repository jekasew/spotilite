#pragma once

#include "utf8.hpp"
#include <bcrypt.h>
#include <wincrypt.h>
#include <cstdint>
#include <string>
#include <vector>

namespace sl {

inline std::vector<uint8_t> random_bytes(size_t n) {
    std::vector<uint8_t> buf(n);
    if (n > 0) {
        BCryptGenRandom(nullptr, buf.data(), static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    }
    return buf;
}

inline std::string random_url_token(size_t byte_len) {
    auto b = random_bytes(byte_len);
    return base64_encode(b.data(), b.size(), true, false);
}

inline std::vector<uint8_t> sha256_bytes(const std::string& input) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::vector<uint8_t> digest(32);
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
            BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
                           static_cast<ULONG>(input.size()), 0);
            BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0);
            BCryptDestroyHash(hash);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return digest;
}

inline std::string dpapi_encrypt_b64(const std::string& plaintext) {
    if (plaintext.empty()) return {};
    DATA_BLOB in_blob{};
    DATA_BLOB out_blob{};
    in_blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plaintext.data()));
    in_blob.cbData = static_cast<DWORD>(plaintext.size());
    if (!CryptProtectData(&in_blob, L"SpotiLiteSecret", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
        return {};
    }
    std::string encoded = base64_encode(out_blob.pbData, out_blob.cbData, false, true);
    LocalFree(out_blob.pbData);
    return encoded;
}

inline std::string dpapi_decrypt_b64(const std::string& encoded) {
    if (encoded.empty()) return {};
    auto cipher = base64_decode(encoded);
    if (cipher.empty()) return {};
    DATA_BLOB in_blob{};
    DATA_BLOB out_blob{};
    in_blob.pbData = cipher.data();
    in_blob.cbData = static_cast<DWORD>(cipher.size());
    if (!CryptUnprotectData(&in_blob, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
        return {};
    }
    std::string out(reinterpret_cast<const char*>(out_blob.pbData), out_blob.cbData);
    SecureZeroMemory(out_blob.pbData, out_blob.cbData);
    LocalFree(out_blob.pbData);
    return out;
}

} // namespace sl
