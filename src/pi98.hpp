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
    picojson::object headers;
};

struct ModelChoice {
    std::string provider;
    std::string id;
};

class TextSink {
public:
    virtual ~TextSink() {}
    virtual void delta(const std::string& text) = 0;
};

class RequestCancelled : public std::runtime_error {
public:
    RequestCancelled() : std::runtime_error("Request cancelled") {}
};

picojson::value parse_json(const std::string& text, const std::string& label);
picojson::object read_settings(const std::string& dir);
std::vector<ModelChoice> configured_models(const std::string& dir);
Model load_model(const std::string& dir, const std::string& provider,
                 const std::string& id);
picojson::object complete(const Model& model, const picojson::array& messages,
                          const picojson::array& tools);
std::string complete_stream(const Model& model, const picojson::array& messages, TextSink& sink);

}

#endif
