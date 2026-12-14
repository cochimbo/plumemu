#pragma once

// Passwords and tokens in settings.ini are not left as plain text where the system has a
// store for them: on Windows they are encrypted with DPAPI, so only the same user on the
// same machine can read them back ("dpapi:" and base64). Elsewhere they stay as they are
// (the file is made readable by its owner only). A value without the prefix is plain text
// from an older version, and is encrypted the next time the settings are saved.

#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincrypt.h>
#ifdef _MSC_VER
#pragma comment(lib, "crypt32.lib")
#endif
#endif

namespace plum {

namespace secret_detail {
inline const char* kPrefix = "dpapi:";
inline std::string b64(const unsigned char* d, size_t n) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < n; i += 3) {
        const unsigned v = d[i] << 16 | (i + 1 < n ? d[i + 1] : 0) << 8 | (i + 2 < n ? d[i + 2] : 0);
        out += t[v >> 18 & 63];
        out += t[v >> 12 & 63];
        out += i + 1 < n ? t[v >> 6 & 63] : '=';
        out += i + 2 < n ? t[v & 63] : '=';
    }
    return out;
}
inline std::string unb64(const std::string& s) {
    std::string out;
    unsigned acc = 0;
    int bits = 0;
    for (char c : s) {
        int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
              : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) continue;
        acc = acc << 6 | static_cast<unsigned>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>(acc >> bits & 255);
        }
    }
    return out;
}
}  // namespace secret_detail

// What to write in the file for `plain`.
inline std::string protectSecret(const std::string& plain) {
#ifdef _WIN32
    if (plain.empty()) return plain;
    DATA_BLOB in{static_cast<DWORD>(plain.size()), reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()))};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"plumemu", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return plain;
    const std::string text = secret_detail::kPrefix + secret_detail::b64(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return text;
#else
    return plain;
#endif
}

// The password for what was read from the file. An undecryptable value gives "".
inline std::string unprotectSecret(const std::string& stored) {
    const std::string prefix = secret_detail::kPrefix;
    if (stored.compare(0, prefix.size(), prefix) != 0) return stored;
#ifdef _WIN32
    std::string raw = secret_detail::unb64(stored.substr(prefix.size()));
    DATA_BLOB in{static_cast<DWORD>(raw.size()), reinterpret_cast<BYTE*>(raw.data())};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    std::string plain(reinterpret_cast<char*>(out.pbData), out.cbData);
    LocalFree(out.pbData);
    return plain;
#else
    return {};
#endif
}

}  // namespace plum
