// core_api.h が C としてコンパイルできることの確認も兼ねる
#include "core_api.h"

#include <stddef.h>

hc_engine* open_engine(const char* data, const char* cache, char** error) {
    hc_config c = {data, cache, "ffmpeg", "ffprobe"};
    return hc_create(&c, error);
}
