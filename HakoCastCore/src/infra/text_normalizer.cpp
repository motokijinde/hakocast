#include "infra/text_normalizer.hpp"

#ifdef _WIN32
#include <windows.h>

std::string normalizeForSearch(const std::string& utf8) {
    if (utf8.empty()) return {};
    int wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (wlen <= 0) return utf8;  // UTF-8 として不正
    std::wstring wide(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), wide.data(), wlen);

    int nlen = NormalizeString(NormalizationC, wide.data(), wlen, nullptr, 0);
    std::wstring norm;
    if (nlen > 0) {
        norm.resize(static_cast<size_t>(nlen));
        int actual = NormalizeString(NormalizationC, wide.data(), wlen, norm.data(), nlen);
        if (actual > 0) norm.resize(static_cast<size_t>(actual));
        else norm = wide;
    } else {
        norm = wide;
    }

    int llen = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, norm.data(), static_cast<int>(norm.size()), nullptr, 0,
                             nullptr, nullptr, 0);
    std::wstring lower = norm;
    if (llen > 0) {
        lower.resize(static_cast<size_t>(llen));
        LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, norm.data(), static_cast<int>(norm.size()), lower.data(), llen,
                      nullptr, nullptr, 0);
    }

    int olen = WideCharToMultiByte(CP_UTF8, 0, lower.data(), static_cast<int>(lower.size()), nullptr, 0, nullptr, nullptr);
    if (olen <= 0) return utf8;
    std::string out(static_cast<size_t>(olen), '\0');
    WideCharToMultiByte(CP_UTF8, 0, lower.data(), static_cast<int>(lower.size()), out.data(), olen, nullptr, nullptr);
    return out;
}
#else
#include <CoreFoundation/CoreFoundation.h>

std::string normalizeForSearch(const std::string& utf8) {
    CFStringRef src = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(utf8.data()), (CFIndex)utf8.size(),
                                              kCFStringEncodingUTF8, false);
    if (!src) return utf8;  // UTF-8 として不正
    CFMutableStringRef m = CFStringCreateMutableCopy(nullptr, 0, src);
    CFRelease(src);
    CFStringNormalize(m, kCFStringNormalizationFormC);
    CFStringLowercase(m, nullptr);
    CFIndex len = CFStringGetLength(m), bytes = 0;
    CFStringGetBytes(m, {0, len}, kCFStringEncodingUTF8, 0, false, nullptr, 0, &bytes);
    std::string out((size_t)bytes, '\0');
    CFStringGetBytes(m, {0, len}, kCFStringEncodingUTF8, 0, false, reinterpret_cast<UInt8*>(out.data()), bytes, nullptr);
    CFRelease(m);
    return out;
}
#endif
