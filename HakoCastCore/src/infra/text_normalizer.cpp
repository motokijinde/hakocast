#include "infra/text_normalizer.hpp"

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
