#pragma once
#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// 子プロセスのライフサイクルを OS 非依存で扱うハンドル
class ProcessHandle {
public:
    ProcessHandle() = default;
    ~ProcessHandle();
    ProcessHandle(ProcessHandle&& other) noexcept;
    ProcessHandle& operator=(ProcessHandle&& other) noexcept;
    ProcessHandle(const ProcessHandle&) = delete;
    ProcessHandle& operator=(const ProcessHandle&) = delete;

    explicit operator bool() const;
    bool tryReap();     // 終了していれば回収して true（ハンドルは無効になる）
    void terminate();   // 強制終了して回収する（一時停止中でも効く）
    bool suspend();     // 一時停止
    bool resume();      // 再開

private:
    friend ProcessHandle spawnProcess(const std::vector<std::string>& args);
#ifdef _WIN32
    void* handle_ = nullptr;
    unsigned long pid_ = 0;
#else
    int pid_ = -1;
#endif
};

// シェルを介さず実行し、標準出力を返す。起動失敗・異常終了・時間切れ・中断（cancel が true を返したとき）は nullopt
std::optional<std::string> runAndCapture(const std::vector<std::string>& args, std::chrono::milliseconds timeout,
                                         const std::function<bool()>& cancel = nullptr, bool lowPriority = false);

// シェルを介さず起動だけ行う（出力は捨てる）。失敗時は空のハンドルを返す
ProcessHandle spawnProcess(const std::vector<std::string>& args);

// 前回の異常終了で残ったプロセスを終了させる。実行ファイル名が name で、引数のどれかが prefix で始まるものだけが対象
int killLeftovers(const std::string& name, const std::string& prefix);
