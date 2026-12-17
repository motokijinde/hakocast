#pragma once
#include <httplib.h>

#include "repository/history_repository.hpp"
#include "service/library_service.hpp"
#include "service/media_asset_generator.hpp"
#include "service/stream_session_manager.hpp"

class ApiController {
public:
    ApiController(FolderRepository& f, VideoRepository& v, HistoryRepository& h, LibraryService& l, StreamSessionManager& s,
                  MediaAssetGenerator& a, LibraryService::Now now)
        : folders_(f), videos_(v), history_(h), library_(l), sessions_(s), assets_(a), now_(std::move(now)) {}
    void registerRoutes(httplib::Server& s);

private:
    std::optional<VideoDetail> findPlayable(const httplib::Request& req, httplib::Response& res);
    void sendImage(const httplib::Request& req, httplib::Response& res, AssetKind kind);
    void createSession(const httplib::Request& req, httplib::Response& res);
    FolderRepository& folders_;
    VideoRepository& videos_;
    HistoryRepository& history_;
    LibraryService& library_;
    StreamSessionManager& sessions_;
    MediaAssetGenerator& assets_;
    LibraryService::Now now_;
};

void sendError(httplib::Response& res, int status, const char* code, const char* message);
