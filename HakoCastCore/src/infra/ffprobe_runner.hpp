#pragma once
#include <functional>
#include <optional>
#include <string>

#include "models.hpp"

// 映像と再生時間を取得できないファイルは nullopt
std::optional<MediaInfo> parseFfprobeJson(const std::string& json);
std::optional<MediaInfo> runFfprobe(const std::string& ffprobePath, const std::string& file,
                                    const std::function<bool()>& cancel = nullptr);
