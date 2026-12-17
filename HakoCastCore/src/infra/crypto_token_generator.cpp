#include "infra/crypto_token_generator.hpp"

#include <Security/Security.h>
#include <uuid/uuid.h>

#include <stdexcept>
#include <vector>

std::string randomHex(size_t bytes) {
    std::vector<unsigned char> b(bytes);
    if (SecRandomCopyBytes(kSecRandomDefault, b.size(), b.data()) != errSecSuccess)
        throw std::runtime_error("乱数を生成できません");
    std::string s;
    for (auto c : b) {
        s += "0123456789abcdef"[c >> 4];
        s += "0123456789abcdef"[c & 15];
    }
    return s;
}
std::string randomUuid() {
    uuid_t u;
    uuid_generate_random(u);
    uuid_string_t s;
    uuid_unparse_upper(u, s);
    return s;
}
