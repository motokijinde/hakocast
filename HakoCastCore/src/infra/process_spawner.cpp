#include "infra/process_spawner.hpp"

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

pid_t spawnProcess(const std::vector<std::string>& args) { return spawn(args, -1); }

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
