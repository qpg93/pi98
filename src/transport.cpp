#include "pi98.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <fcntl.h>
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

std::string request(const pi98::Model& model, const std::string& json)
{
    if (json.size() > 1024UL * 1024UL)
        throw std::runtime_error("The conversation exceeds the 1 MiB request limit; start a new chat");
    std::string config = header_option("Content-Type: application/json");
    for (picojson::object::const_iterator it = model.headers.begin(); it != model.headers.end(); ++it)
        config += header_option(it->first + ": " + it->second.get<std::string>());
    TempFile headers(config);
    TempFile body(json);
    const int config_fd = fcntl(headers.fd(), F_DUPFD, 3);
    if (config_fd < 0)
        throw std::runtime_error("Cannot prepare the curl configuration descriptor");
    std::ostringstream path;
    path << "/proc/self/fd/" << config_fd;
    const std::string config_path = path.str();
    const bool plain_http = model.url.compare(0, 7, "http://") == 0;
    std::ostringstream connect_seconds, request_seconds;
    connect_seconds << model.connect_timeout_seconds;
    request_seconds << model.request_timeout_seconds;
    const std::string connect_limit = connect_seconds.str();
    const std::string request_limit = request_seconds.str();
    int output[2];
    if (pipe(output) != 0) {
        close(config_fd);
        throw std::runtime_error("Cannot capture curl output");
    }
    const pid_t child = fork();
    if (child == 0) {
        close(output[0]);
        const int quiet = open("/dev/null", O_WRONLY);
        if (quiet < 0 || dup2(body.fd(), STDIN_FILENO) < 0 ||
            dup2(output[1], STDOUT_FILENO) < 0 || dup2(quiet, STDERR_FILENO) < 0)
            _exit(126);
        if (quiet > STDERR_FILENO)
            close(quiet);
        if (output[1] > STDERR_FILENO)
            close(output[1]);
        if (body.fd() > STDERR_FILENO)
            close(body.fd());
        if (headers.fd() > STDERR_FILENO)
            close(headers.fd());
        const char* args[] = {
            "curl", "-q", "--config", config_path.c_str(), "--silent", "--globoff",
            "--connect-timeout", connect_limit.c_str(), "--max-time", request_limit.c_str(), "--data-binary", "@-",
            "--write-out", report_format, "--url", model.url.c_str(),
            plain_http ? "--noproxy" : 0, plain_http ? "*" : 0, 0
        };
        char* argv[sizeof(args) / sizeof(args[0])];
        for (unsigned int i = 0; i < sizeof(args) / sizeof(args[0]); ++i)
            argv[i] = const_cast<char*>(args[i]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(config_fd);
    close(output[1]);
    if (child < 0) {
        close(output[0]);
        throw std::runtime_error("Cannot start curl");
    }
    std::string result;
    char buffer[8192];
    bool read_error = false;
    bool too_large = false;
    for (;;) {
        const ssize_t count = read(output[0], buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0) {
            read_error = count < 0;
            break;
        }
        result.append(buffer, static_cast<std::string::size_type>(count));
        if (result.size() > 4UL * 1024UL * 1024UL) {
            too_large = true;
            break;
        }
    }
    close(output[0]);
    if (too_large || read_error)
        kill(child, SIGKILL);
    int status = 0;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (too_large)
        throw std::runtime_error("Model response exceeds 4 MiB");
    if (read_error || waited < 0 || !WIFEXITED(status))
        throw std::runtime_error("Could not read the model response from curl");
    const int exit_code = WEXITSTATUS(status);
    if (exit_code == 127)
        throw std::runtime_error("Cannot find or start curl on PATH");
    if (exit_code == 28)
        throw std::runtime_error(timeout_message(parse_curl_report(result), model, plain_http));
    if (exit_code != 0) {
        std::ostringstream error;
        error << "curl failed (exit " << exit_code << "); check network and TLS configuration";
        throw std::runtime_error(error.str());
    }
    const CurlReport report = parse_curl_report(result);
    if (report.code.empty())
        throw std::runtime_error("Missing or invalid HTTP status from curl");
    if (report.code[0] != '2')
        throw std::runtime_error("Model endpoint returned HTTP " + report.code);
    return result.substr(0, report.body_end);
}

} // namespace

picojson::object complete(const Model& model, const picojson::array& messages,
                          const picojson::array& tools)
{
    picojson::object payload;
    payload["model"] = picojson::value(model.id);
    payload["messages"] = picojson::value(messages);
    payload["stream"] = picojson::value(false);
    if (!tools.empty())
        payload["tools"] = picojson::value(tools);
    const picojson::value response = parse_json(request(model, picojson::value(payload).serialize()), "model response");
    if (response.is<picojson::object>()) {
        const picojson::value& choices = response.get("choices");
        if (choices.is<picojson::array>() && !choices.get<picojson::array>().empty()) {
            const picojson::value& first = choices.get<picojson::array>().front();
            if (!first.is<picojson::object>())
                throw std::runtime_error("Invalid choice in the model response");
            const picojson::value& message = first.get("message");
            if (message.is<picojson::object>())
                return message.get<picojson::object>();
        }
    }
    throw std::runtime_error("Expected text at choices[0].message.content in the model response");
}

} // namespace pi98
