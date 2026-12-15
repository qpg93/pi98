#ifndef PI98_STREAM_HPP
#define PI98_STREAM_HPP

#include "pi98.hpp"

namespace pi98 {

enum StreamHeader { header_pending, header_sse, header_other };
StreamHeader stream_response_header(const std::string& wire, bool allow_tunnel, std::size_t& body_start);

class EventStream {
public:
    explicit EventStream(TextSink& sink);
    void feed(const char* data, std::size_t size);
    const std::string& finish() const;
private:
    void finish_line();
    void dispatch();
    TextSink& sink_;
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
