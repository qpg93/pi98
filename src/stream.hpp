#ifndef PI98_STREAM_HPP
#define PI98_STREAM_HPP

#include "pi98.hpp"

namespace pi98 {

enum StreamHeader { header_pending, header_sse, header_other };
StreamHeader stream_response_header(const std::string& wire, bool allow_tunnel, std::size_t& body_start);

class EventStream {
public:
    EventStream(TextSink& sink, bool tools);
    void waiting() { if (answer_.empty() && !done_) sink_.waiting(); }
    void feed(const char* data, std::size_t size);
    Reply finish() const;
private:
    void finish_line();
    void dispatch();
    void append_calls(const picojson::array& calls);
    struct PendingCall {
        std::string id, type, name, arguments;
    };
    TextSink& sink_;
    bool tools_;
    std::vector<PendingCall> calls_;
    std::string reason_;
    TokenUsage usage_;
    std::string line_;
    std::string event_;
    std::string data_;
    std::string answer_;
    bool has_data_;
    bool after_cr_;
    bool done_;
};

} // namespace pi98

#endif
