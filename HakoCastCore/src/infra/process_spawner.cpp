#include "infra/process_spawner.hpp"

#ifdef _WIN32
#include <windows.h>

#include <algorithm>
#include <mutex>
#include <thread>

namespace {
std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// Windows の CommandLineToArgvW 規則に従って 1 引数をエスケープする
std::wstring quoteArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    size_t bs = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++bs;
        } else if (c == L'"') {
            out.append(bs * 2 + 1, L'\\');
            out.push_back(L'"');
            bs = 0;
        } else {
            out.append(bs, L'\\');
            bs = 0;
            out.push_back(c);
        }
    }
    out.append(bs * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::wstring buildCommandLine(const std::vector<std::string>& args) {
    std::wstring cmd;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) cmd.push_back(L' ');
        cmd += quoteArg(utf8ToWide(args[i]));
    }
    return cmd;
}

// 親プロセスが異常終了した際に子プロセスを OS 側で確実に終了させる Job Object
HANDLE childJob() {
    static HANDLE job = [] {
        HANDLE h = CreateJobObjectW(nullptr, nullptr);
        if (!h) return static_cast<HANDLE>(nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(h, JobObjectExtendedLimitInformation, &info, sizeof info);
        return h;
    }();
    return job;
}

using NtProcessFn = LONG(NTAPI*)(HANDLE);
NtProcessFn loadNtFn(const char* name) {
    HMODULE mod = GetModuleHandleW(L"ntdll.dll");
    return mod ? reinterpret_cast<NtProcessFn>(GetProcAddress(mod, name)) : nullptr;
}

HANDLE openNul(DWORD access) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    return CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

bool spawnWin(const std::vector<std::string>& args, HANDLE stdoutHandle, bool lowPriority, PROCESS_INFORMATION& pi,
              HANDLE extraJob = nullptr) {
    if (args.empty()) return false;
    HANDLE nulIn = openNul(GENERIC_READ);
    HANDLE nulOut = stdoutHandle ? nullptr : openNul(GENERIC_WRITE);
    HANDLE nulErr = openNul(GENERIC_WRITE);
    if (nulIn == INVALID_HANDLE_VALUE || nulErr == INVALID_HANDLE_VALUE || (!stdoutHandle && nulOut == INVALID_HANDLE_VALUE)) {
        if (nulIn != INVALID_HANDLE_VALUE) CloseHandle(nulIn);
        if (nulOut && nulOut != INVALID_HANDLE_VALUE) CloseHandle(nulOut);
        if (nulErr != INVALID_HANDLE_VALUE) CloseHandle(nulErr);
        return false;
    }

    HANDLE inheritList[3] = {nulIn, stdoutHandle ? stdoutHandle : nulOut, nulErr};
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<char> attrBuf(attrSize);
    auto* attrList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    bool hasAttr = InitializeProcThreadAttributeList(attrList, 1, 0, &attrSize) &&
                   UpdateProcThreadAttribute(attrList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inheritList, sizeof inheritList,
                                             nullptr, nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = hasAttr ? sizeof(STARTUPINFOEXW) : sizeof(STARTUPINFOW);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = inheritList[0];
    si.StartupInfo.hStdOutput = inheritList[1];
    si.StartupInfo.hStdError = inheritList[2];
    if (hasAttr) si.lpAttributeList = attrList;

    std::wstring cmd = buildCommandLine(args);
    DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED | (lowPriority ? BELOW_NORMAL_PRIORITY_CLASS : 0) |
                  (hasAttr ? EXTENDED_STARTUPINFO_PRESENT : 0);
    pi = {};
    BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &si.StartupInfo, &pi);

    if (hasAttr) DeleteProcThreadAttributeList(attrList);
    CloseHandle(nulIn);
    if (nulOut) CloseHandle(nulOut);
    CloseHandle(nulErr);

    if (!ok) return false;
    if (HANDLE job = childJob()) AssignProcessToJobObject(job, pi.hProcess);
    if (extraJob) AssignProcessToJobObject(extraJob, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    pi.hThread = nullptr;
    return true;
}
}  // namespace

ProcessHandle::~ProcessHandle() { terminate(); }

ProcessHandle::ProcessHandle(ProcessHandle&& other) noexcept : handle_(other.handle_), pid_(other.pid_) {
    other.handle_ = nullptr;
    other.pid_ = 0;
}

ProcessHandle& ProcessHandle::operator=(ProcessHandle&& other) noexcept {
    if (this != &other) {
        terminate();
        handle_ = other.handle_;
        pid_ = other.pid_;
        other.handle_ = nullptr;
        other.pid_ = 0;
    }
    return *this;
}

ProcessHandle::operator bool() const { return handle_ != nullptr; }

bool ProcessHandle::tryReap() {
    if (!handle_) return false;
    if (WaitForSingleObject(static_cast<HANDLE>(handle_), 0) == WAIT_OBJECT_0) {
        CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
        pid_ = 0;
        return true;
    }
    return false;
}

void ProcessHandle::terminate() {
    if (!handle_) return;
    TerminateProcess(static_cast<HANDLE>(handle_), 1);
    WaitForSingleObject(static_cast<HANDLE>(handle_), 5000);
    CloseHandle(static_cast<HANDLE>(handle_));
    handle_ = nullptr;
    pid_ = 0;
}

bool ProcessHandle::suspend() {
    static auto fn = loadNtFn("NtSuspendProcess");
    return handle_ && fn && fn(static_cast<HANDLE>(handle_)) == 0;
}

bool ProcessHandle::resume() {
    static auto fn = loadNtFn("NtResumeProcess");
    return handle_ && fn && fn(static_cast<HANDLE>(handle_)) == 0;
}

ProcessHandle spawnProcess(const std::vector<std::string>& args) {
    PROCESS_INFORMATION pi{};
    if (!spawnWin(args, nullptr, false, pi)) return {};
    ProcessHandle h;
    h.handle_ = pi.hProcess;
    h.pid_ = pi.dwProcessId;
    return h;
}

std::optional<std::string> runAndCapture(const std::vector<std::string>& args, std::chrono::milliseconds timeout,
                                         const std::function<bool()>& cancel, bool lowPriority) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) return std::nullopt;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    // タイムアウト・中断時に孫プロセス（cmd.exe 配下など）も含めて即座に終了させるための Job Object
    HANDLE callJob = CreateJobObjectW(nullptr, nullptr);
    if (callJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(callJob, JobObjectExtendedLimitInformation, &info, sizeof info);
    }

    PROCESS_INFORMATION pi{};
    bool ok = spawnWin(args, writePipe, lowPriority, pi, callJob);
    CloseHandle(writePipe);
    if (!ok) {
        if (callJob) CloseHandle(callJob);
        CloseHandle(readPipe);
        return std::nullopt;
    }

    std::string out;
    std::thread reader([&] {
        char buf[16384];
        DWORD n = 0;
        while (ReadFile(readPipe, buf, sizeof buf, &n, nullptr) && n > 0) out.append(buf, n);
    });

    bool timedOut = false;
    auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (left <= 0 || (cancel && cancel())) {
            timedOut = true;
            if (callJob) TerminateJobObject(callJob, 1);
            TerminateProcess(pi.hProcess, 1);
            break;
        }
        DWORD slice = static_cast<DWORD>(std::min<long long>(left, 100));
        if (WaitForSingleObject(pi.hProcess, slice) == WAIT_OBJECT_0) break;
    }

    WaitForSingleObject(pi.hProcess, 5000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    if (callJob) CloseHandle(callJob);
    if (reader.joinable()) reader.join();
    CloseHandle(readPipe);

    if (timedOut || exitCode != 0) return std::nullopt;
    return out;
}

int killLeftovers(const std::string&, const std::string&) {
    // Windows では Job Object（JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE）により異常終了時に子プロセスが自動終了される
    return 0;
}
#else
#include <fcntl.h>
#include <poll.h>
#include <pthread/spawn.h>
#include <signal.h>
#include <spawn.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>

extern char** environ;

namespace {
pid_t spawn(const std::vector<std::string>& args, int outFd, bool lowPriority = false) {
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    if (outFd >= 0) posix_spawn_file_actions_adddup2(&fa, outFd, 1);
    else posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    sigset_t none;
    sigemptyset(&none);
    posix_spawnattr_setsigmask(&at, &none);
    // DB やソケットを子に渡さない
    posix_spawnattr_setflags(&at, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK);
    if (lowPriority) posix_spawnattr_set_qos_class_np(&at, QOS_CLASS_UTILITY);
    pid_t pid = -1;
    int rc = posix_spawnp(&pid, argv[0], &fa, &at, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    return rc == 0 ? pid : -1;
}
}  // namespace

ProcessHandle::~ProcessHandle() { terminate(); }

ProcessHandle::ProcessHandle(ProcessHandle&& other) noexcept : pid_(other.pid_) { other.pid_ = -1; }

ProcessHandle& ProcessHandle::operator=(ProcessHandle&& other) noexcept {
    if (this != &other) {
        terminate();
        pid_ = other.pid_;
        other.pid_ = -1;
    }
    return *this;
}

ProcessHandle::operator bool() const { return pid_ > 0; }

bool ProcessHandle::tryReap() {
    if (pid_ <= 0) return false;
    if (waitpid(pid_, nullptr, WNOHANG) == pid_) {
        pid_ = -1;
        return true;
    }
    return false;
}

void ProcessHandle::terminate() {
    if (pid_ <= 0) return;
    kill(pid_, SIGKILL);  // 一時停止中でも効く
    while (waitpid(pid_, nullptr, 0) < 0 && errno == EINTR) {}
    pid_ = -1;
}

bool ProcessHandle::suspend() { return pid_ > 0 && kill(pid_, SIGSTOP) == 0; }

bool ProcessHandle::resume() { return pid_ > 0 && kill(pid_, SIGCONT) == 0; }

ProcessHandle spawnProcess(const std::vector<std::string>& args) {
    ProcessHandle h;
    h.pid_ = spawn(args, -1);
    return h;
}

std::optional<std::string> runAndCapture(const std::vector<std::string>& args, std::chrono::milliseconds timeout,
                                         const std::function<bool()>& cancel, bool lowPriority) {
    int p[2];
    if (pipe(p) != 0) return std::nullopt;
    pid_t pid = spawn(args, p[1], lowPriority);
    close(p[1]);
    if (pid < 0) {
        close(p[0]);
        return std::nullopt;
    }

    std::string out;
    bool eof = false;
    auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!eof) {
        auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        pollfd f{p[0], POLLIN, 0};
        if (left <= 0 || (cancel && cancel())) break;
        int n = poll(&f, 1, (int)std::min<long long>(left, 200));
        if (n == 0 || (n < 0 && errno == EINTR)) continue;
        if (n < 0) break;
        char buf[16384];
        ssize_t r = read(p[0], buf, sizeof buf);
        if (r > 0) out.append(buf, (size_t)r);
        else if (r == 0) eof = true;
        else if (errno != EINTR) break;
    }
    close(p[0]);
    if (!eof) kill(pid, SIGKILL);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (!eof || !WIFEXITED(status) || WEXITSTATUS(status) != 0) return std::nullopt;
    return out;
}

int killLeftovers(const std::string& name, const std::string& prefix) {
    int mib[] = {CTL_KERN, KERN_PROC, KERN_PROC_UID, (int)getuid()};
    size_t size = 0;
    if (sysctl(mib, 4, nullptr, &size, nullptr, 0) != 0) return 0;
    std::vector<kinfo_proc> procs(size / sizeof(kinfo_proc) + 16);
    size = procs.size() * sizeof(kinfo_proc);
    if (sysctl(mib, 4, procs.data(), &size, nullptr, 0) != 0) return 0;
    procs.resize(size / sizeof(kinfo_proc));
    int killed = 0;
    std::vector<char> b(1 << 20);
    for (auto& p : procs) {
        // カーネルが持つ名前は先頭の一部だけなので、その長さで比べて先に絞り込む
        if (name.compare(0, MAXCOMLEN, p.kp_proc.p_comm) != 0) continue;
        pid_t pid = p.kp_proc.p_pid;
        int am[] = {CTL_KERN, KERN_PROCARGS2, pid};
        size_t n = b.size();
        if (pid == getpid() || sysctl(am, 3, b.data(), &n, nullptr, 0) != 0 || n <= sizeof(int)) continue;
        // 形式: argc, 実行ファイルのパス, 0 の詰め物, argv[0], argv[1], …（それぞれ 0 終端）, 環境変数
        int argc;
        memcpy(&argc, b.data(), sizeof argc);
        const char *c = b.data() + sizeof argc, *end = b.data() + n;
        auto next = [&] {
            std::string s(c, strnlen(c, (size_t)(end - c)));
            c = std::min(end, c + s.size() + 1);
            return s;
        };
        if (std::filesystem::path(next()).filename() != name) continue;
        while (c < end && *c == 0) ++c;
        bool match = false;
        for (int i = 0; i < argc && c < end; ++i) match |= next().starts_with(prefix);
        if (match && kill(pid, SIGKILL) == 0) ++killed;
    }
    return killed;
}
#endif
