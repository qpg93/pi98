#ifndef PI98_HPP
#define PI98_HPP

#include <stdexcept>
#include <string>
#include <vector>

#include "../third_party/picojson/picojson.h"

namespace pi98 {

struct Model {
    std::string provider;
    std::string id;
    std::string url;
    bool remote_http;
    unsigned int connect_timeout_seconds;
    unsigned int request_timeout_seconds;
    unsigned int context_window, max_tokens;
    std::string max_tokens_field;
    double input_price, output_price;
    bool stream_usage, verbose;
    picojson::object headers;
};

struct ModelChoice {
    std::string provider;
    std::string id;
};

const unsigned int max_tool_calls = 64;

class TextSink {
public:
    virtual ~TextSink() {}
    virtual void begin(double) {}
    virtual void tick() {}
    virtual void progress(double) {}
    virtual void waiting() {}
    virtual void delta(const std::string&) {}
    virtual void thinking(const std::string&) {}
    virtual void end_message() {}
};

// Raised only during local preflight, before any transport is started.
class RequestTooLarge : public std::runtime_error {
public:
    explicit RequestTooLarge(const std::string& message) : std::runtime_error(message) {}
};

class RequestCancelled : public std::runtime_error {
public:
    explicit RequestCancelled(const char* message = "Request cancelled") : std::runtime_error(message) {}
};

picojson::value parse_json(const std::string& text, const std::string& label);
picojson::object read_settings(const std::string& dir);
std::vector<ModelChoice> configured_models(const std::string& dir);
Model load_model(const std::string& dir, const std::string& provider,
                 const std::string& id);
struct TokenUsage {
    TokenUsage() : input(-1), output(-1), total(-1), reasoning(-1) {}
    void read(const picojson::value& usage);
    double input, output, total, reasoning;
};

struct Reply {
    Reply() : input_estimate(0), history_bytes(0) {}
    double input_estimate;
    std::size_t history_bytes;
    picojson::object message;
    TokenUsage usage;
    std::string finish_reason;
};

struct TaskBudget;
void display_thinking(const picojson::value& message, TextSink& sink);
Reply complete(const Model& model, const picojson::array& messages,
               const picojson::array& tools, TextSink* stream, bool request_usage, TextSink* monitor,
               TaskBudget& task, bool summary = false);

}

#endif
