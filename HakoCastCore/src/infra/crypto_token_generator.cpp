#include "infra/crypto_token_generator.hpp"

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <objbase.h>
#else
#include <Security/Security.h>
#include <uuid/uuid.h>
#endif

#include <cstdio>
#include <stdexcept>
#include <vector>

std::string randomHex(size_t bytes) {
    std::vector<unsigned char> b(bytes);
#ifdef _WIN32
    if (BCryptGenRandom(nullptr, b.data(), static_cast<ULONG>(b.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw std::runtime_error("乱数を生成できません");
#else
    if (SecRandomCopyBytes(kSecRandomDefault, b.size(), b.data()) != errSecSuccess)
        throw std::runtime_error("乱数を生成できません");
#endif
    std::string s;
    s.reserve(bytes * 2);
    for (auto c : b) {
        s += "0123456789abcdef"[c >> 4];
        s += "0123456789abcdef"[c & 15];
    }
    return s;
}

std::string randomUuid() {
#ifdef _WIN32
    GUID g{};
    if (FAILED(CoCreateGuid(&g))) throw std::runtime_error("UUID を生成できません");
    char s[37];
    std::snprintf(s, sizeof s, "%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
                  g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                  g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return s;
#else
    uuid_t u;
    uuid_generate_random(u);
    uuid_string_t s;
    uuid_unparse_upper(u, s);
    return s;
#endif
}
