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

EventStream::EventStream(TextSink& sink, bool tools) :
    sink_(sink), tools_(tools), has_data_(false), after_cr_(false), done_(false) {}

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

static void append_field(std::string& field, const picojson::value& part, std::size_t limit)
{
    if (part.is<picojson::null>())
        return;
    if (!part.is<std::string>() || part.get<std::string>().size() > limit - field.size())
        throw std::runtime_error("Invalid or oversized streamed tool field");
    field += part.get<std::string>();
}

void EventStream::append_calls(const picojson::array& calls)
{
    if (!tools_ && !calls.empty())
        throw std::runtime_error("The model requested tools, but tools are disabled");
    for (picojson::array::const_iterator it = calls.begin(); it != calls.end(); ++it) {
        if (!it->is<picojson::object>() || !it->get("index").is<double>())
            throw std::runtime_error("Missing streamed tool index");
        const double index = it->get("index").get<double>();
        if (!(index >= 0 && index < max_tool_calls && index == static_cast<unsigned int>(index)))
            throw std::runtime_error("Invalid streamed tool index");
        const std::size_t slot = static_cast<std::size_t>(index);
        if (calls_.size() <= slot)
            calls_.resize(slot + 1);
        PendingCall& call = calls_[slot];
        append_field(call.id, it->get("id"), 256);
        append_field(call.type, it->get("type"), 16);
        const picojson::value& function = it->get("function");
        if (function.is<picojson::null>())
            continue;
        if (!function.is<picojson::object>())
            throw std::runtime_error("Invalid streamed function");
        append_field(call.name, function.get("name"), 128);
        append_field(call.arguments, function.get("arguments"), 6 * text_limit + 4096);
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
    usage_.read(frame.get("usage"));
    if (frame.get("usage").is<picojson::object>() && usage_.total >= 0)
        sink_.progress(usage_.total);
    const picojson::value& choices = frame.get("choices");
    if (!choices.is<picojson::array>())
        throw std::runtime_error("Expected choices in the model stream");
    const picojson::array& results = choices.get<picojson::array>();
    if (results.empty())
        return; // Usage-only frame.
    const picojson::value& first = results.front();
    if (results.size() != 1 || !first.is<picojson::object>() || !reason_.empty())
        throw std::runtime_error("Invalid or unexpected choice in the model stream");
    const picojson::value& choice = first.get("index");
    if (!choice.is<picojson::null>() && (!choice.is<double>() || choice.get<double>() != 0))
        throw std::runtime_error("Unexpected choice index in the model stream");
    const picojson::value& reason = first.get("finish_reason");
    if (!reason.is<picojson::null>()) {
        if (!reason.is<std::string>() || reason.get<std::string>().empty())
            throw std::runtime_error("Invalid stream finish reason");
        reason_ = reason.get<std::string>();
        if (reason_ == "function_call")
            throw std::runtime_error("Legacy function calls are not supported");
    }
    const picojson::value& delta = first.get("delta");
    if (delta.is<picojson::null>() && reason.is<std::string>())
        return;
    if (!delta.is<picojson::object>())
        throw std::runtime_error("Expected a text delta in the model stream");
    const picojson::value& calls = delta.get("tool_calls");
    if (!delta.get("function_call").is<picojson::null>() ||
        (!calls.is<picojson::null>() && !calls.is<picojson::array>()))
        throw std::runtime_error("Invalid or unsupported streamed function call");
    if (calls.is<picojson::array>())
        append_calls(calls.get<picojson::array>());
    display_thinking(delta, sink_);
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

Reply EventStream::finish() const
{
    if (!done_)
        throw std::runtime_error("Model stream ended before [DONE]; the partial reply was not saved");
    if ((reason_ == "tool_calls") != !calls_.empty())
        throw std::runtime_error("Incomplete streamed tool batch");
    picojson::array batch;
    for (std::size_t i = 0; i < calls_.size(); ++i) {
        const PendingCall& call = calls_[i];
        if (call.id.empty() || call.type != "function" || call.name.empty() ||
            !parse_json(call.arguments, "streamed tool arguments").is<picojson::object>())
            throw std::runtime_error("Incomplete streamed tool call");
        picojson::object function, entry;
        function["name"] = picojson::value(call.name);
        function["arguments"] = picojson::value(call.arguments);
        entry["id"] = picojson::value(call.id);
        entry["type"] = picojson::value(call.type);
        entry["function"] = picojson::value(function);
        batch.push_back(picojson::value(entry));
    }
    Reply reply;
    reply.usage = usage_;
    reply.finish_reason = reason_;
    if (!answer_.empty())
        reply.message["content"] = picojson::value(answer_);
    if (!batch.empty())
        reply.message["tool_calls"] = picojson::value(batch);
    if (reply.message.empty())
        throw std::runtime_error("The completed model stream contained no text");
    return reply;
}

} // namespace pi98
