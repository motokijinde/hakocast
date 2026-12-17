#pragma once
#include <httplib.h>

#include "service/stream_session_manager.hpp"

// /stream/{session_id}/* 。推測できない session_id だけで認可する（AirPlay の受信機はヘッダーを付けられないため）
class HlsController {
public:
    explicit HlsController(StreamSessionManager& sessions) : sessions_(sessions) {}
    void registerRoutes(httplib::Server& s);

private:
    StreamSessionManager& sessions_;
};

std::string masterPlaylist(const StreamSession& s);
