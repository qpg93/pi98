#include "pi98.hpp"
#include "context.hpp"
#include "local.hpp"
#include "stream.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <locale>
#include <iostream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace pi98 {
namespace {

class TempFile {
public:
    explicit TempFile(const std::string& text) : file_(std::tmpfile())
    {
        if (!file_)
            throw std::runtime_error("Cannot open a private temporary file");
        if (std::fwrite(text.data(), 1, text.size(), file_) != text.size() ||
            std::fflush(file_) != 0 || std::fseek(file_, 0, SEEK_SET) != 0) {
            std::fclose(file_);
            throw std::runtime_error("Cannot prepare curl input");
        }
    }

    ~TempFile() { std::fclose(file_); }
    int fd() const { return fileno(file_); }

private:
    TempFile(const TempFile&);
    TempFile& operator=(const TempFile&);
    std::FILE* file_;
};

volatile sig_atomic_t interrupted = 0;

void interrupt_request(int)
{
    interrupted = 1;
}

class Interrupt {
public:
    Interrupt()
    {
        interrupted = 0;
        struct sigaction action;
        action.sa_handler = interrupt_request;
        action.sa_flags = 0;
        sigemptyset(&action.sa_mask);
        if (sigaction(SIGINT, &action, &previous_) != 0)
            throw std::runtime_error("Could not enable request cancellation");
    }

    ~Interrupt() { sigaction(SIGINT, &previous_, 0); }
    void check() const { if (interrupted) throw RequestCancelled(); }
private:
    Interrupt(const Interrupt&);
    Interrupt& operator=(const Interrupt&);
    struct sigaction previous_;
};

class CurlChild {
public:
    explicit CurlChild(pid_t pid) : pid_(pid) {}
    ~CurlChild()
    {
        if (pid_ > 0) {
            kill(pid_, SIGKILL);
            int status;
            while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {}
        }
    }

    int wait(const Interrupt& interrupt)
    {
        for (;;) {
            interrupt.check();
            int status = 0;
            if (waitpid(pid_, &status, 0) == pid_) {
                pid_ = -1;
                interrupt.check();
                if (!WIFEXITED(status))
                    throw std::runtime_error("Could not read the model response from curl");
                return WEXITSTATUS(status);
            }
            if (errno != EINTR) {
                if (errno == ECHILD)
                    pid_ = -1;
                throw std::runtime_error("Could not collect curl status");
            }
        }
    }
private:
    CurlChild(const CurlChild&);
    CurlChild& operator=(const CurlChild&);
    pid_t pid_;
};

std::string descriptor_path(int fd)
{
    std::ostringstream path;
    path << "/proc/self/fd/" << fd;
    return path.str();
}

std::string header_option(const std::string& text)
{
    std::string result = "header = \"";
    for (std::string::size_type i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' || text[i] == '"')
            result += '\\';
        result += text[i];
    }
    return result + "\"\n";
}

// These write-out variables are available in curl 7.19.7 (CentOS 6).
const char report_marker[] = "\nPI98_CURL_REPORT ";
const char report_format[] = "\nPI98_CURL_REPORT %{http_code} %{time_connect} %{time_appconnect} %{time_starttransfer}";

struct CurlReport {
    CurlReport() : body_end(std::string::npos), tcp(0), tls(0), first_byte(0), timings(false) {}
    std::string::size_type body_end;
    std::string code;
    double tcp;
    double tls;
    double first_byte;
    bool timings;
};

CurlReport parse_curl_report(const std::string& output)
{
    CurlReport report;
    report.body_end = output.rfind(report_marker);
    if (report.body_end == std::string::npos)
        return report;
    const std::string::size_type start = report.body_end + sizeof(report_marker) - 1;
    std::istringstream fields(output.substr(start));
    fields.imbue(std::locale::classic());
    fields >> report.code;
    if (report.code.size() != 3 || report.code.find_first_not_of("0123456789") != std::string::npos) {
        report.code.clear();
        return report;
    }
    std::string extra;
    if ((fields >> report.tcp >> report.tls >> report.first_byte) &&
        report.tcp >= 0 && report.tls >= 0 && report.first_byte >= 0 && !(fields >> extra))
        report.timings = true;
    return report;
}

std::string timeout_message(const CurlReport& report, const Model& model, bool plain_http)
{
    const char* phase;
    if ((!report.code.empty() && report.code != "000") || (report.timings && report.first_byte > 0))
        phase = "after the HTTP response started";
    else if (!report.timings)
        phase = "(phase unknown: no usable curl timing data)";
    else if (report.tcp == 0 && report.tls == 0)
        phase = "during DNS or TCP connection setup (no completed connection recorded)";
    else if (!plain_http && report.tls == 0)
        phase = "before HTTPS setup completed (TCP connected)";
    else
        phase = "after connecting, before an HTTP response arrived";
    std::ostringstream message;
    message << "Model request timed out " << phase << " (curl exit 28; connect limit "
            << model.connect_timeout_seconds << "s, request limit " << model.request_timeout_seconds << "s)";
    return message.str();
}

std::string request(const pi98::Model& model, const std::string& json, EventStream* stream, TextSink* monitor)
{
    const double started = model.verbose ? clock_seconds() : 0;
    if (model.verbose)
        std::cerr << "[request] " << (stream ? "stream" : "buffered") << " | JSON bytes: " << json.size() << '\n';
    const Interrupt interrupt;
    // Legacy curl otherwise waits for 100 Continue before many tool uploads.
    std::string config = header_option("Content-Type: application/json") + header_option("Expect:");
    if (stream && !model.headers.count("accept"))
        config += header_option("Accept: text/event-stream");
    for (picojson::object::const_iterator it = model.headers.begin(); it != model.headers.end(); ++it)
        config += header_option(it->first + ": " + it->second.get<std::string>());
    TempFile headers(config);
    TempFile body(json);
    Fd config_fd(fcntl(headers.fd(), F_DUPFD, 3));
    if (config_fd.get() < 0)
        throw std::runtime_error("Cannot prepare the curl configuration descriptor");
    const std::string config_path = descriptor_path(config_fd.get());
    const bool plain_http = model.url.compare(0, 7, "http://") == 0;
    std::ostringstream connect_seconds, request_seconds;
    connect_seconds << model.connect_timeout_seconds;
    request_seconds << model.request_timeout_seconds;
    const std::string connect_limit = connect_seconds.str();
    const std::string request_limit = request_seconds.str();
    const char* args[] = {
        "curl", "-q", "--config", config_path.c_str(), "--silent", "--globoff",
        "--connect-timeout", connect_limit.c_str(), "--max-time", request_limit.c_str(), "--data-binary", "@-",
        "--write-out", report_format, "--url", model.url.c_str()
    };
    std::vector<char*> argv;
    for (unsigned int i = 0; i < sizeof(args) / sizeof(args[0]); ++i)
        argv.push_back(const_cast<char*>(args[i]));
    if (stream) {
        argv.push_back(const_cast<char*>("--no-buffer"));
        // Older curl builds can buffer --dump-header even with --no-buffer.
        argv.push_back(const_cast<char*>("--include"));
    }
    if (plain_http) {
        argv.push_back(const_cast<char*>("--noproxy"));
        argv.push_back(const_cast<char*>("*"));
    }
    argv.push_back(0);
    int output[2];
    if (pipe(output) != 0)
        throw std::runtime_error("Cannot capture curl output");
    Fd source(output[0]), sink(output[1]);
    interrupt.check();
    const pid_t pid = fork();
    if (pid == 0) {
        source.reset(-1);
        const int quiet = open("/dev/null", O_WRONLY);
        if (quiet < 0 || dup2(body.fd(), STDIN_FILENO) < 0 ||
            dup2(sink.get(), STDOUT_FILENO) < 0 || dup2(quiet, STDERR_FILENO) < 0)
            _exit(126);
        if (quiet > STDERR_FILENO)
            close(quiet);
        if (sink.get() > STDERR_FILENO)
            sink.reset(-1);
        if (body.fd() > STDERR_FILENO)
            close(body.fd());
        if (headers.fd() > STDERR_FILENO)
            close(headers.fd());
        execvp(argv[0], &argv[0]);
        _exit(127);
    }
    if (pid < 0)
        throw std::runtime_error("Cannot start curl");
    CurlChild child(pid);
    config_fd.reset(-1);
    sink.reset(-1);

    std::string result;
    std::string::size_type scanned = 0, received = 0;
    StreamHeader header = header_pending;
    char buffer[8192];
    for (;;) {
        interrupt.check();
        if (monitor)
            monitor->tick();
        struct pollfd channel = { source.get(), POLLIN, 0 };
        const int ready = poll(&channel, 1, 100);
        if (!ready) {
            if (stream)
                stream->waiting();
            continue;
        }
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready < 0)
            throw std::runtime_error("Could not poll the model response");
        const ssize_t count = read(source.get(), buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0)
            throw std::runtime_error("Could not read the model response from curl");
        if (!count)
            break;
        received += static_cast<std::size_t>(count);
        if (received > 4UL * 1024UL * 1024UL)
            throw std::runtime_error("Model response exceeds 4 MiB");
        result.append(buffer, static_cast<std::size_t>(count));
        if (stream) {
            if (header == header_pending)
                header = stream_response_header(result, !plain_http, scanned);
            if (header == header_sse) {
                interrupt.check();
                stream->feed(result.data() + scanned, result.size() - scanned);
                // The parser owns the decoded stream. Retain only enough wire
                // data for curl's trailing status and timing report.
                if (result.size() > 16384)
                    result.erase(0, result.size() - 512);
                scanned = result.size();
            }
        }
    }
    if (monitor)
        monitor->tick();
    const int exit_code = child.wait(interrupt);
    const CurlReport report = parse_curl_report(result);
    if (model.verbose) {
        if (monitor)
            monitor->end_message();
        std::ostringstream log;
        log << "[response] HTTP " << (report.code.empty() ? "?" : report.code) << " | curl " << exit_code
            << " | captured bytes: " << received << " | " << std::fixed << std::setprecision(3)
            << clock_seconds() - started << "s";
        if (report.timings)
            log << " | TCP " << report.tcp << "s | TLS " << report.tls << "s | first byte " << report.first_byte << 's';
        std::cerr << log.str() << '\n';
    }
    if (exit_code == 127)
        throw std::runtime_error("Cannot find or start curl on PATH");
    if (exit_code == 28)
        throw std::runtime_error(timeout_message(report, model, plain_http));
    if (exit_code != 0) {
        std::ostringstream error;
        error << "curl failed (exit " << exit_code << "); check network and TLS configuration";
        throw std::runtime_error(error.str());
    }
    if (report.code.empty())
        throw std::runtime_error("Missing or invalid HTTP status from curl");
    if (report.code[0] != '2')
        throw std::runtime_error("Model endpoint returned HTTP " + report.code);
    if (stream) {
        if (header != header_sse)
            throw std::runtime_error("Model endpoint did not return text/event-stream; use --no-stream for buffered replies");
        return ""; // The parser owns the message; do not replay the wire data.
    }
    return result.substr(0, report.body_end);
}

} // namespace

Reply complete(const Model& model, const picojson::array& messages,
               const picojson::array& tools, TextSink* stream, bool request_usage, TextSink* monitor,
               TaskBudget& task, bool summary)
{
    // Serialize variable fields with picojson directly into the wire buffer.
    // Reuse the same bytes for the meter, output budget and history limit.
    std::string body = "{\"messages\":";
    const std::size_t start = body.size();
    append_json(body, messages);
    const std::size_t history_bytes = body.size() - start;
    body += ",\"model\":";
    picojson::value(model.id).serialize(std::back_inserter(body));
    body += stream ? ",\"stream\":true" : ",\"stream\":false";
    if (stream && request_usage && model.stream_usage)
        body += ",\"stream_options\":{\"include_usage\":true}";
    if (!tools.empty()) {
        body += ",\"tools\":";
        append_json(body, tools);
    }
    body += '}';
    // The input window and the optional output field are independent. Check
    // the same serialized request for chat, tools, summaries and one-shot use.
    unsigned int cap = model.max_tokens;
    const std::string field = cap ? picojson::value(model.max_tokens_field).serialize() + ":" : "";
    std::string output = cap ? field + picojson::value(static_cast<double>(cap)).serialize() + "," : "";
    const double input = estimate_tokens(body) + estimate_tokens(output);
    // Never invent a provider output field. Tighten an explicit cap when the
    // task has less room; begin() below rejects even a one-token shortfall.
    const double room = task.max_tokens - task.used - input;
    if (cap && room >= 1 && room < cap)
        cap = static_cast<unsigned int>(room);
    if (model.context_window) {
        unsigned int reserve = std::max(1U, std::min(1024U, model.context_window / 10));
        if (cap)
            reserve = std::min(reserve, cap);
        const double available = model.context_window - input;
        if (available < reserve) {
            std::ostringstream error;
            error << "Estimated input fills contextWindow: " << meter(input, model.context_window, true)
                  << " of " << model.context_window << " tokens; need " << reserve
                  << " for output. Request not sent. Shorten the prompt, use @path#L1-L20 or compact history.";
            throw RequestTooLarge(error.str());
        }
        if (available < cap)
            cap = static_cast<unsigned int>(available);
    }
    if (cap)
        body.insert(1, field + picojson::value(static_cast<double>(cap)).serialize() + ",");
    if (body.size() > 1024UL * 1024UL)
        throw RequestTooLarge("The conversation exceeds the 1 MiB request limit; start a new chat");
    task.begin(input, summary);
    if (monitor)
        monitor->begin(input);
    if (stream) {
        EventStream events(*stream, !tools.empty());
        request(model, body, &events, monitor);
        Reply reply = events.finish();
        reply.input_estimate = input;
        reply.history_bytes = history_bytes;
        task.finish(reply);
        return reply;
    }
    const picojson::value response = parse_json(request(model, body, 0, monitor), "model response");
    if (response.is<picojson::object>()) {
        const picojson::value& choices = response.get("choices");
        if (choices.is<picojson::array>() && !choices.get<picojson::array>().empty()) {
            const picojson::value& first = choices.get<picojson::array>().front();
            if (!first.is<picojson::object>())
                throw std::runtime_error("Invalid choice in the model response");
            const picojson::value& message = first.get("message");
            if (message.is<picojson::object>()) {
                Reply reply;
                reply.input_estimate = input;
                reply.history_bytes = history_bytes;
                reply.message = message.get<picojson::object>();
                reply.usage.read(response.get("usage"));
                if (first.get("finish_reason").is<std::string>())
                    reply.finish_reason = first.get("finish_reason").get<std::string>();
                task.finish(reply);
                return reply;
            }
        }
    }
    throw std::runtime_error("Expected text at choices[0].message.content in the model response");
}

} // namespace pi98
