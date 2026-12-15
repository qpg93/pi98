#include "stream.hpp"
#include "local.hpp"

#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace pi98 {
namespace {

const std::size_t max_header_bytes = 64UL * 1024UL;
const std::size_t max_event_bytes = 1024UL * 1024UL;
const std::size_t max_text_bytes = 4UL * 1024UL * 1024UL;

std::string lower_ascii(std::string text)
{
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] >= 'A' && text[i] <= 'Z')
            text[i] = static_cast<char>(text[i] - 'A' + 'a');
    }
    return text;
}

bool event_stream_type(const std::string& type)
{
    const std::string media = type.substr(0, type.find(';'));
    const std::size_t first = media.find_first_not_of(" \t");
    return first != std::string::npos &&
           lower_ascii(media.substr(first, media.find_last_not_of(" \t") - first + 1)) == "text/event-stream";
}

bool header_line(const std::string& wire, std::size_t& at, std::string& line)
{
    const std::size_t end = wire.find('\n', at);
    if ((end == std::string::npos ? wire.size() : end + 1) > max_header_bytes)
        throw std::runtime_error("Streaming HTTP headers exceed 64 KiB");
    if (end == std::string::npos)
        return false;
    line = wire.substr(at, end - at);
    at = end + 1;
    if (!line.empty() && line[line.size() - 1] == '\r')
        line.erase(line.size() - 1);
    return true;
}

} // namespace

StreamHeader stream_response_header(const std::string& wire, bool allow_tunnel, std::size_t& body_start)
{
    std::size_t at = 0;
    for (;;) {
        const std::size_t prefix = std::min<std::size_t>(5, wire.size() - at);
        if (wire.compare(at, prefix, "HTTP/", prefix) != 0)
            return header_other;
        std::string line, protocol, code, reason;
        if (!header_line(wire, at, line))
            return header_pending;
        std::istringstream status(line);
        status >> protocol >> code;
        std::getline(status, reason);
        if (code.size() != 3 || code.find_first_not_of("0123456789") != std::string::npos)
            return header_other;
        std::string type;
        for (;;) {
            if (!header_line(wire, at, line))
                return header_pending;
            if (line.empty())
                break;
            const std::size_t colon = line.find(':');
            if (colon != std::string::npos && lower_ascii(line.substr(0, colon)) == "content-type")
                type = line.substr(colon + 1);
        }
        if (code[0] == '1')
            continue; // An informational response is not the model response.
        if (code[0] == '2' && event_stream_type(type)) {
            body_start = at;
            return header_sse;
        }
        // Some HTTPS proxies emit an untyped CONNECT response before the
        // origin response. Inspect at most one such additional header block.
        if (allow_tunnel && code == "200" && (type.empty() || lower_ascii(reason) == " connection established")) {
            allow_tunnel = false;
            continue;
        }
        return header_other;
    }
}

EventStream::EventStream(TextSink& sink) : sink_(sink), has_data_(false), after_cr_(false), done_(false) {}

void EventStream::feed(const char* data, std::size_t size)
{
    for (std::size_t i = 0; i < size && !done_; ++i) {
        if (after_cr_) {
            after_cr_ = false;
            if (data[i] == '\n')
                continue;
        }
        if (data[i] == '\n' || data[i] == '\r') {
            after_cr_ = data[i] == '\r';
            finish_line();
            line_.clear();
        } else {
            if (line_.size() == max_event_bytes)
                throw std::runtime_error("An SSE line exceeds 1 MiB");
            line_ += data[i];
        }
    }
}

void EventStream::finish_line()
{
    if (line_.empty()) {
        if (event_ == "error")
            throw std::runtime_error("The model endpoint returned a streaming error event");
        if (has_data_ && !data_.empty())
            dispatch();
        event_.clear();
        data_.clear();
        has_data_ = false;
        return;
    }
    if (line_[0] == ':')
        return;
    const std::size_t colon = line_.find(':');
    const std::string field = line_.substr(0, colon);
    std::size_t start = colon == std::string::npos ? line_.size() : colon + 1;
    if (start < line_.size() && line_[start] == ' ')
        ++start;
    if (field == "event") {
        event_ = line_.substr(start);
    } else if (field == "data") {
        if (data_.size() + (has_data_ ? 1 : 0) + line_.size() - start > max_event_bytes)
            throw std::runtime_error("An SSE event exceeds 1 MiB");
        if (has_data_)
            data_ += '\n';
        data_.append(line_, start, std::string::npos);
        has_data_ = true;
    }
}

void EventStream::dispatch()
{
    if (data_ == "[DONE]") {
        done_ = true;
        return;
    }
    const picojson::value frame = parse_json(data_, "model stream");
    if (!frame.is<picojson::object>())
        throw std::runtime_error("Expected a JSON object in the model stream");
    if (!frame.get("error").is<picojson::null>())
        throw std::runtime_error("The model endpoint returned a streaming error event");
    const picojson::value& choices = frame.get("choices");
    if (!choices.is<picojson::array>())
        throw std::runtime_error("Expected choices in the model stream");
    const picojson::array& results = choices.get<picojson::array>();
    if (results.empty())
        return; // Usage-only frame.
    const picojson::value& first = results.front();
    if (!first.is<picojson::object>())
        throw std::runtime_error("Invalid choice in the model stream");
    const picojson::value& reason = first.get("finish_reason");
    if (reason.is<std::string>() && (reason.get<std::string>() == "tool_calls" || reason.get<std::string>() == "function_call"))
        throw std::runtime_error("Streamed tool calls are not supported; use --tools without --stream");
    const picojson::value& delta = first.get("delta");
    if (delta.is<picojson::null>() && reason.is<std::string>())
        return;
    if (!delta.is<picojson::object>())
        throw std::runtime_error("Expected a text delta in the model stream");
    const picojson::value& calls = delta.get("tool_calls");
    if ((!calls.is<picojson::null>() && !(calls.is<picojson::array>() && calls.get<picojson::array>().empty())) ||
        !delta.get("function_call").is<picojson::null>())
        throw std::runtime_error("Streamed tool calls are not supported; use --tools without --stream");
    const picojson::value& content = delta.get("content");
    if (content.is<picojson::null>())
        return; // Role or reasoning-only frame.
    if (!content.is<std::string>())
        throw std::runtime_error("Expected text in the model stream delta");
    const std::string& text = content.get<std::string>();
    if (text.empty())
        return;
    if (text.size() > max_text_bytes - answer_.size())
        throw std::runtime_error("Streamed model text exceeds 4 MiB");
    validate_text(text, max_event_bytes);
    answer_ += text;
    sink_.delta(text);
}

const std::string& EventStream::finish() const
{
    if (!done_)
        throw std::runtime_error("Model stream ended before [DONE]; the partial reply was not saved");
    if (answer_.empty())
        throw std::runtime_error("The completed model stream contained no text");
    return answer_;
}

} // namespace pi98
