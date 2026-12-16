#include "tools.hpp"
#include "local.hpp"

#include <cerrno>
#include <poll.h>
#include <signal.h>
#include <sstream>
#include <stdexcept>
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

std::string capture(const std::string& command, unsigned int timeout, ToolActivity& activity, bool git)
{
    const SignalScope signals;
    const double deadline = clock_seconds() + timeout;
    int ends[2];
    if (pipe(ends) != 0)
        throw std::runtime_error("Could not capture command output");
    Fd source(ends[0]), sink(ends[1]);
    if (fcntl(source.get(), F_SETFL, O_NONBLOCK) != 0)
        throw std::runtime_error("Could not configure the output pipe");
    if (interruption) {
        if (git)
            throw std::runtime_error("Git status interrupted");
        activity.failed = true;
        activity.summary = "Command interrupted before launch.";
        return activity.summary;
    }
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

    std::string captured;
    const std::size_t limit = 32UL * 1024UL;
    bool truncated = false;
    bool timed_out = false;
    bool running = true;
    bool drained = false;
    while (running || !drained) {
        if (interruption)
            break;
        if (clock_seconds() >= deadline) {
            timed_out = true;
            break;
        }
        struct pollfd channel;
        channel.fd = source.get();
        channel.events = POLLIN;
        channel.revents = 0;
        const int ready = poll(&channel, 1, running ? 100 : 0);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready < 0)
            throw std::runtime_error("Could not poll command output");
        drained = ready == 0;
        if (ready > 0) {
            char data[4096];
            const ssize_t count = read(source.get(), data, sizeof(data));
            if (count == 0) {
                source.reset(-1);
                drained = true;
            } else if (count > 0) {
                const std::size_t bytes = static_cast<std::size_t>(count);
                const std::size_t room = limit - captured.size();
                captured.append(data, bytes > room ? room : bytes);
                truncated = truncated || bytes > room;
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
    if (timed_out || interruption)
        child.stop_group();
    const int status = child.reap();
    std::ostringstream summary;
    if (interruption)
        summary << "Command interrupted.";
    else if (timed_out)
        summary << "Command timed out after " << timeout << " seconds.";
    else if (WIFEXITED(status))
        summary << "Exit status: " << WEXITSTATUS(status);
    else if (WIFSIGNALED(status))
        summary << "Command terminated by signal " << WTERMSIG(status);
    activity.failed = interruption || timed_out || !WIFEXITED(status) || WEXITSTATUS(status) != 0;
    activity.summary = summary.str() + (truncated ? " (output truncated)" : "");
    if (git) {
        if (activity.failed)
            throw std::runtime_error("Git status failed: " + activity.summary);
        return captured.empty() ? "clean" : "changes";
    }
    summary << "\n" << preview_text(captured);
    if (truncated)
        summary << "\n[Output truncated after 32 KiB of command output.]";
    return summary.str();
}

} // namespace

std::string shell_tool(const std::string& command, unsigned int timeout, ToolActivity& activity)
{
    if (command.empty() || command.size() > 4096)
        throw std::runtime_error("Expected a nonempty command of at most 4096 bytes");
    validate_text(command, 4096);
    std::ostringstream notice;
    notice << "Run this command in the workspace (not sandboxed, " << timeout << " second limit)\n"
           << "and send its captured output to the model?\n--- command ---\n"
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
                 "Git can run repository helpers (not sandboxed, 5 second limit). Nothing is sent to the model.", 0))
        return "not checked";
    ToolAccess settings;
    ToolActivity activity(settings, "git");
    return capture("", 5, activity, true);
}

} // namespace pi98
