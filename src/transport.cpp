#include "pi98.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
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
    const bool loopback = model.url.compare(0, 7, "http://") == 0;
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
            "--connect-timeout", "10", "--max-time", "90", "--data-binary", "@-",
            "--write-out", "\n%{http_code}", "--url", model.url.c_str(),
            loopback ? "--noproxy" : 0, loopback ? "*" : 0, 0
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
    if (WEXITSTATUS(status) == 127)
        throw std::runtime_error("Cannot find or start curl on PATH");
    if (WEXITSTATUS(status) != 0) {
        std::ostringstream error;
        error << "curl failed (exit " << WEXITSTATUS(status) << "); check network and TLS configuration";
        throw std::runtime_error(error.str());
    }
    if (result.size() < 4)
        throw std::runtime_error("Missing HTTP status from curl");
    const std::string footer = result.substr(result.size() - 4);
    if (footer[0] != '\n' || footer.find_first_not_of("0123456789", 1) != std::string::npos)
        throw std::runtime_error("Invalid HTTP status from curl");
    if (footer[1] != '2')
        throw std::runtime_error("Model endpoint returned HTTP " + footer.substr(1));
    return result.substr(0, result.size() - 4);
}

} // namespace

std::string complete(const Model& model, const picojson::array& messages)
{
    picojson::object payload;
    payload["model"] = picojson::value(model.id);
    payload["messages"] = picojson::value(messages);
    payload["stream"] = picojson::value(false);
    const picojson::value response = parse_json(request(model, picojson::value(payload).serialize()), "model response");
    if (response.is<picojson::object>()) {
        const picojson::value& choices = response.get("choices");
        if (choices.is<picojson::array>() && !choices.get<picojson::array>().empty()) {
            const picojson::value& first = choices.get<picojson::array>().front();
            if (!first.is<picojson::object>())
                throw std::runtime_error("Invalid choice in the model response");
            const picojson::value& message = first.get("message");
            if (message.is<picojson::object>()) {
                const picojson::value& content = message.get("content");
                if (content.is<std::string>() && !content.get<std::string>().empty())
                    return content.get<std::string>();
            }
        }
    }
    throw std::runtime_error("Expected text at choices[0].message.content in the model response");
}

} // namespace pi98
