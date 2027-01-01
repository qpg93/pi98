#include "tools.hpp"
#include "local.hpp"

#include <algorithm>
#include <cerrno>
#include <iostream>
#include <poll.h>
#include <signal.h>
#include <sstream>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace pi98 {
namespace {

volatile sig_atomic_t interruption = 0;

void interrupt_shell(int signal)
{
    interruption = signal;
}

class SignalScope {
public:
    SignalScope() : count_(0)
    {
        interruption = 0;
        struct sigaction action;
        action.sa_handler = interrupt_shell;
        action.sa_flags = 0;
        sigemptyset(&action.sa_mask);
        for (; count_ < 3; ++count_) {
            if (sigaction(signals_[count_], &action, &saved_[count_]) != 0) {
                restore();
                throw std::runtime_error("Could not install command cancellation handlers");
            }
        }
    }
    ~SignalScope() { restore(); }
private:
    void restore()
    {
        while (count_) {
            --count_;
            sigaction(signals_[count_], &saved_[count_], 0);
        }
    }
    SignalScope(const SignalScope&);
    SignalScope& operator=(const SignalScope&);
    static const int signals_[3];
    unsigned int count_;
    struct sigaction saved_[3];
};

const int SignalScope::signals_[] = {SIGINT, SIGTERM, SIGHUP};

void start_command(int out, const std::string& command, bool git)
{
    Fd input(open("/dev/null", O_RDONLY | O_CLOEXEC));
    if (setpgid(0, 0) != 0 || input.get() < 0 || dup2(input.get(), STDIN_FILENO) < 0 ||
        dup2(out, STDOUT_FILENO) < 0 || dup2(out, STDERR_FILENO) < 0)
        _exit(126);
    if (out > STDERR_FILENO)
        close(out);
    const char* const args[] = {"bash", "--noprofile", "--norc", "-c", command.c_str(), 0};
    const char* const status[] = {"git", "--no-pager", "status", "--porcelain", 0};
    const char* const environment[] = {"PATH=/usr/local/bin:/usr/bin:/bin", "LC_ALL=C",
                                       git ? "GIT_OPTIONAL_LOCKS=0" : 0, 0};
    char* argv[sizeof(args) / sizeof(args[0]) + sizeof(status) / sizeof(status[0])];
    char* envp[sizeof(environment) / sizeof(environment[0])];
    const char* const* selected = git ? status : args;
    for (std::size_t i = 0; ; ++i) {
        argv[i] = const_cast<char*>(selected[i]);
        if (!argv[i])
            break;
    }
    for (std::size_t i = 0; i < sizeof(envp) / sizeof(envp[0]); ++i)
        envp[i] = const_cast<char*>(environment[i]);
    execve(git ? "/usr/bin/git" : "/bin/bash", argv, envp);
    _exit(127);
}

class Child {
public:
    explicit Child(pid_t pid) : pid_(pid) {}
    ~Child()
    {
        if (pid_ > 0) {
            kill(-pid_, SIGKILL);
            kill(pid_, SIGKILL);
            int status;
            while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {}
        }
    }
    void stop_group()
    {
        kill(-pid_, SIGKILL);
        kill(pid_, SIGKILL);
    }
    int reap()
    {
        int status = 0;
        pid_t child;
        do {
            child = waitpid(pid_, &status, 0);
        } while (child < 0 && errno == EINTR);
        pid_ = -1;
        if (child < 0)
            throw std::runtime_error("Could not collect the command exit status");
        return status;
    }
private:
    Child(const Child&);
    Child& operator=(const Child&);
    pid_t pid_;
};

const std::size_t local_limit = 256UL * 1024UL;
const std::size_t model_limit = 32UL * 1024UL;

// Keep a fixed head and compact the rolling tail in chunks, not on every read.
class Output {
public:
    explicit Output(bool live) : remaining_(live ? 4096 : 0) {}
    void append(const char* bytes, std::size_t count, unsigned int elapsed)
    {
        data_.append(bytes, count);
        if (data_.size() > local_limit + local_limit / 2)
            data_.erase(local_limit / 2, data_.size() - local_limit - 1);
        if (!remaining_)
            return;
        const std::size_t show = std::min(remaining_, count);
        remaining_ -= show;
        std::ostringstream out;
        for (std::size_t start = 0; start < show;) {
            std::size_t end = start;
            while (end < show && bytes[end] != '\n')
                ++end;
            out << "[bash +" << elapsed << "s] " << preview_line(std::string(bytes + start, end - start)) << '\n';
            start = end + 1;
        }
        if (!remaining_)
            out << "[bash] Live preview limit reached. Use /log after the command.\n";
        std::cerr << out.str();
    }
    bool empty() const { return data_.empty(); }
    bool truncated(std::size_t limit) const { return data_.size() > limit; }
    std::string excerpt(std::size_t limit) const
    {
        if (!truncated(limit))
            return data_;
        const std::size_t keep = limit - (sizeof(log_omission) - 1);
        return data_.substr(0, keep / 2) + log_omission + data_.substr(data_.size() - (keep - keep / 2));
    }
private:
    std::string data_;
    std::size_t remaining_;
};

std::string capture(const std::string& command, unsigned int timeout, ToolActivity& activity, bool git,
                    int control = -1)
{
    const SignalScope signals;
    const double started = clock_seconds();
    const double deadline = started + timeout;
    int ends[2];
    if (pipe(ends) != 0)
        throw std::runtime_error("Could not capture command output");
    Fd source(ends[0]), sink(ends[1]);
    if (fcntl(source.get(), F_SETFL, O_NONBLOCK) != 0)
        throw std::runtime_error("Could not configure the output pipe");
    if (interruption) {
        if (git)
            throw std::runtime_error("Git status interrupted");
        throw RequestCancelled("Command interrupted before launch; task cancelled");
    }
    struct pollfd channels[2] = { { source.get(), POLLIN, 0 }, { control, POLLIN, 0 } };
    if (control >= 0 && poll(channels + 1, 1, 0) != 0)
        throw std::runtime_error("Build cancelled before launch");
    const pid_t pid = fork();
    if (pid == 0) {
        source.reset(-1);
        start_command(sink.get(), command, git);
    }
    if (pid < 0)
        throw std::runtime_error("Could not start command");
    Child child(pid);
    setpgid(pid, pid);
    sink.reset(-1);

    const bool live = !git && activity.access.live_output;
    Output captured(live);
    Diagnostics diagnostics;
    unsigned int next_notice = 1;
    bool timed_out = false, cancelled = false;
    bool running = true;
    bool drained = false;
    while (running || !drained) {
        if (interruption)
            break;
        const double now = clock_seconds();
        if (now >= deadline) {
            timed_out = true;
            break;
        }
        const unsigned int elapsed = static_cast<unsigned int>(now - started);
        if (live && elapsed >= next_notice) {
            std::cerr << "[bash +" << elapsed << "s] Running; Ctrl-C cancels the task.\n";
            next_notice = elapsed + 5;
        }
        channels[0].fd = source.get();
        const int ready = poll(channels, 2, running ? 100 : 0);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready < 0)
            throw std::runtime_error("Could not poll command output");
        if (channels[1].revents) {
            cancelled = true; // Explicit cancellation or the client exited.
            break;
        }
        drained = ready == 0;
        if (ready > 0) {
            char data[4096];
            const ssize_t count = read(source.get(), data, sizeof(data));
            if (count == 0) {
                source.reset(-1);
                drained = true;
            } else if (count > 0) {
                if (!git)
                    diagnostics.append(data, static_cast<std::size_t>(count));
                captured.append(data, static_cast<std::size_t>(count), elapsed);
            } else if (errno != EAGAIN && errno != EINTR) {
                throw std::runtime_error("Could not read command output");
            }
        }
        if (running) {
            siginfo_t info;
            info.si_pid = 0;
            if (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOHANG | WNOWAIT) != 0) {
                if (errno == EINTR)
                    continue;
                throw std::runtime_error("Could not check command status");
            }
            if (info.si_pid) {
                running = false;
                child.stop_group();
                // Drain any bytes written just before the shell exited.
                drained = source.get() < 0;
            }
        }
    }
    if (timed_out || interruption || cancelled)
        child.stop_group();
    const int status = child.reap();
    std::ostringstream summary;
    if (cancelled)
        summary << "Build cancelled.";
    else if (interruption)
        summary << "Command interrupted.";
    else if (timed_out)
        summary << "Command timed out after " << timeout << " seconds.";
    else if (WIFEXITED(status))
        summary << "Exit status: " << WEXITSTATUS(status);
    else if (WIFSIGNALED(status))
        summary << "Command terminated by signal " << WTERMSIG(status);
    activity.failed = cancelled || interruption || timed_out || !WIFEXITED(status) || WEXITSTATUS(status) != 0;
    activity.summary = summary.str() + (captured.truncated(model_limit) ? " (output truncated)" : "");
    if (git) {
        if (activity.failed)
            throw std::runtime_error("Git status failed: " + activity.summary);
        return captured.empty() ? "clean" : "changes";
    }
    const std::string log = captured.excerpt(local_limit);
    std::size_t tail_line = 0;
    if (captured.truncated(local_limit)) {
        const std::size_t keep = local_limit - (sizeof(log_omission) - 1);
        tail_line = diagnostics.row() - std::count(log.begin() + local_limit - (keep - keep / 2), log.end(), '\n');
    }
    activity.access.add_log(summary.str() + (tail_line ? " (local log truncated)" : ""),
                            log, tail_line, diagnostics.finish());
    if (interruption)
        throw RequestCancelled("Command interrupted; task cancelled. Partial output not sent. Use /log to inspect it.");
    return summary.str() + "\n" + preview_text(captured.excerpt(model_limit));
}

// The supervisor drains output and enforces the deadline even while the
// parent is blocked in the editor, a model request or an approval prompt.
// Only after the command group is stopped does it send a bounded result.
void supervise(int channel, const std::string& command, unsigned int timeout)
{
    Fd quiet(open("/dev/null", O_RDWR | O_CLOEXEC));
    if (setpgid(0, 0) != 0 || quiet.get() < 0 || dup2(quiet.get(), 0) < 0 ||
        dup2(quiet.get(), 1) < 0 || dup2(quiet.get(), 2) < 0)
        _exit(126);
    std::string result;
    try {
        ToolAccess local;
        local.live_output = false;
        ToolActivity activity(local, "build");
        capture(command, timeout, activity, false, channel);
        const CommandLog& log = local.logs.back();
        // Length framing prevents command output from supplying control fields.
        std::ostringstream header;
        header << log.status << '\n' << log.tail_line << ' ' << log.diagnostics.size() << '\n';
        result = header.str() + log.diagnostics + log.text;
    } catch (const std::runtime_error& error) {
        result = preview_line(error.what()) + "\n0 0\n";
    }
    for (std::size_t offset = 0; offset < result.size();) {
        const ssize_t n = send(channel, result.data() + offset, result.size() - offset, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            _exit(1);
        offset += n;
    }
    _exit(0);
}

} // namespace

void BackgroundBuild::stop()
{
    if (pid_ < 0)
        return;
    close(channel_); // The supervisor observes EOF and kills the command group.
    int status;
    while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {}
    pid_ = channel_ = -1;
}

void BackgroundBuild::collect(ToolAccess& access, bool cancel)
{
    if (pid_ < 0)
        return;
    struct pollfd channel = { channel_, POLLIN, 0 };
    if (cancel) {
        if (shutdown(channel_, SHUT_WR) < 0 && errno != ENOTCONN) {
            stop();
            throw std::runtime_error("Build stopped without collecting partial output");
        }
    } else if (poll(&channel, 1, 0) <= 0) {
        return;
    }
    std::string result;
    char data[8192];
    for (;;) {
        const ssize_t n = read(channel_, data, sizeof(data));
        if (n < 0 && errno == EINTR)
            continue;
        if (n == 0)
            break;
        if (n < 0 || result.size() + n > local_limit + diagnostic_limit + 1024) {
            stop();
            throw std::runtime_error("Could not collect build output");
        }
        result.append(data, n);
    }
    stop();
    const std::size_t split = result.find('\n');
    if (split == std::string::npos)
        throw std::runtime_error("Build supervisor exited without a result");
    const std::size_t end = result.find('\n', split + 1);
    std::size_t tail_line, size;
    std::istringstream header(result.substr(split + 1, end - split - 1));
    if (end == std::string::npos || !(header >> tail_line >> size) || !header.eof() || size > diagnostic_limit ||
        size > result.size() - end - 1 || result.size() - end - 1 - size > local_limit ||
        (tail_line && result.size() - end - 1 - size != local_limit))
        throw std::runtime_error("Incomplete build log");
    access.add_log("Background: " + preview_line(result.substr(0, split)), result.substr(end + 1 + size),
                   tail_line, result.substr(end + 1, size));
    access.project.status.clear();
    std::cout << "Build log #" << access.log_id << " | " << access.logs.back().status << '\n';
}

void BackgroundBuild::command(ToolAccess& access, const std::string& arg)
{
    if (arg.empty() || arg == "cancel") {
        if (pid_ < 0)
            std::cout << "No active background build.\n";
        else if (arg == "cancel")
            collect(access, true);
        else
            std::cout << "Background build running. Use /build cancel to stop it.\n";
        return;
    }
    if (access.read_only)
        throw std::runtime_error("Background builds blocked by read-only mode");
    if (pid_ >= 0)
        throw std::runtime_error("A background build is already running");
    if (arg.compare(0, 6, "start ") != 0 || arg.find_first_not_of(" \t", 6) == std::string::npos)
        throw std::runtime_error("Usage: /build [start COMMAND|cancel]");
    const std::string command = arg.substr(6);
    validate_text(command, 4096);
    std::ostringstream notice;
    notice << "Run this background Bash command (not sandboxed, " << access.bash_timeout
           << " second limit)?\nLocal log only, up to 256 KiB plus 50 diagnostic previews. No automatic model request.\n--- command ---\n"
           << preview_text(command) << "\n--- end command ---";
    if (!approve(notice.str()))
        return;
    int ends[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends) != 0)
        throw std::runtime_error("Cannot create the build control channel");
    Fd parent(ends[0]), worker(ends[1]);
    if (fcntl(parent.get(), F_SETFD, FD_CLOEXEC) || fcntl(worker.get(), F_SETFD, FD_CLOEXEC))
        throw std::runtime_error("Cannot protect the build control channel");
    const pid_t pid = fork();
    if (pid == 0) {
        parent.reset(-1);
        supervise(worker.get(), command, access.bash_timeout);
        _exit(1);
    }
    if (pid < 0)
        throw std::runtime_error("Cannot start the build supervisor");
    setpgid(pid, pid);
    pid_ = pid;
    channel_ = parent.release();
    access.project.status.clear();
    std::cout << "Background build started. Use /build to check or /build cancel to stop.\n";
}

std::string shell_tool(const std::string& command, unsigned int timeout, ToolActivity& activity)
{
    if (command.empty() || command.size() > 4096)
        throw std::runtime_error("Expected a nonempty command of at most 4096 bytes");
    validate_text(command, 4096);
    std::ostringstream notice;
    notice << "Run this command in the workspace (not sandboxed, " << timeout << " second limit)\n"
           << "and send up to 32 KiB of output (head and tail) to the model?\n"
           << "Local log: up to 256 KiB plus 50 diagnostic previews in memory. Live preview: "
           << (activity.access.live_output ? "first 4 KiB" : "off") << ".\n--- command ---\n"
           << preview_text(command) << "\n--- end command ---";
    if (!activity.confirm(notice.str()))
        return "Denied by user; command did not run.";
    return capture(command, timeout, activity, false);
}

std::string git_status()
{
    if (branch_label().empty())
        throw std::runtime_error("No readable .git/HEAD at the workspace root");
    if (access("/usr/bin/git", X_OK) != 0)
        throw std::runtime_error("Git is unavailable; branch display only");
    if (!approve("Run /usr/bin/git --no-pager status --porcelain locally?\n"
                 "Git can run repository helpers (not sandboxed, 5 second limit). Nothing is sent to the model."))
        return "not checked";
    ToolAccess settings;
    ToolActivity activity(settings, "git");
    return capture("", 5, activity, true);
}

} // namespace pi98
