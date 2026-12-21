// Swift から HakoCastCore を使うための唯一の入り口。
// - 文字列はすべて UTF-8。hc_ 関数が返した char* は hc_free_string で解放する。
// - どのスレッドから呼んでもよい。hc_create / hc_stop / hc_remove_folder / hc_destroy は完了まで待つため、
//   メインスレッドから直接呼ばないこと。
#ifndef HAKOCAST_CORE_API_H
#define HAKOCAST_CORE_API_H

#include <stdint.h>

#if defined(_WIN32) && defined(HAKOCAST_CORE_SHARED)
#ifdef HAKOCAST_CORE_EXPORTS
#define HC_API __declspec(dllexport)
#else
#define HC_API __declspec(dllimport)
#endif
#else
#define HC_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hc_engine hc_engine;

typedef struct {
    const char* data_dir;      // DB の保存先（なければ作る）
    const char* cache_dir;     // 画像・字幕・変換中のファイルの保存先（なければ作る）
    const char* ffmpeg_path;
    const char* ffprobe_path;
} hc_config;

// 失敗時は NULL を返し、error（NULL 可）に理由を入れる。作成すると登録フォルダのスキャンが始まる
HC_API hc_engine* hc_create(const hc_config* config, char** error);
HC_API void hc_destroy(hc_engine* engine);

// 配信を始める。戻り値は実際のポート（指定したポートが使用中なら別のポートになる）、失敗時は -1
HC_API int hc_start(hc_engine* engine, int port);
HC_API void hc_stop(hc_engine* engine);

// 追加したフォルダの ID を返す。失敗時は -1 を返し、error（NULL 可）に表示用の理由を入れる
HC_API int64_t hc_add_folder(hc_engine* engine, const char* path, char** error);
HC_API void hc_remove_folder(hc_engine* engine, int64_t folder_id);
HC_API void hc_rescan(hc_engine* engine, int64_t folder_id);  // 0 ならすべて

// トークンを再発行する。ペアリング済みの端末はすべて再ペアリングが必要になる。失敗時は -1
HC_API int hc_rotate_token(hc_engine* engine);

// TV 向けに、ペアリング用の6桁の番号を作って返す（失敗時は NULL）。番号は5分間、1回だけ使え、5回間違えると使えなくなる。
// 前の番号は使えなくなる。番号を表示する画面を閉じたら hc_close_pairing を呼ぶ
HC_API char* hc_open_pairing(hc_engine* engine);
HC_API void hc_close_pairing(hc_engine* engine);

// 現在の状態を JSON で返す（失敗時は NULL）。pairing は "closed"・"waiting"・"paired"・"locked"・"expired" のいずれか：
// {"serving":true,"port":8777,"server_id":"…","token":"…","pairing":"closed","active_sessions":1,
//  "folders":[{"id":1,"name":"…","path":"…","online":true,"scanning":false,"video_count":12}]}
HC_API char* hc_status_json(hc_engine* engine);

HC_API void hc_free_string(char* s);

#ifdef __cplusplus
}
#endif
#endif
