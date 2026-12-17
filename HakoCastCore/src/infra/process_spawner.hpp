#pragma once
#include <sys/types.h>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// シェルを介さず実行し、標準出力を返す。起動失敗・異常終了・時間切れ・中断（cancel が true を返したとき）は nullopt
std::optional<std::string> runAndCapture(const std::vector<std::string>& args, std::chrono::milliseconds timeout,
                                         const std::function<bool()>& cancel = nullptr, bool lowPriority = false);

// シェルを介さず起動だけ行う（出力は捨てる）。失敗時は -1。呼び出し側が waitpid で回収する
pid_t spawnProcess(const std::vector<std::string>& args);

// 前回の異常終了で残ったプロセスを終了させる。実行ファイル名が name で、引数のどれかが prefix で始まるものだけが対象
int killLeftovers(const std::string& name, const std::string& prefix);
