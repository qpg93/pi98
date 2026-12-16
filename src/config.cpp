#include "pi98.hpp"

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace pi98 {
namespace {

using picojson::array;
using picojson::object;
using picojson::value;

const value* member(const object& obj, const std::string& key)
{
    object::const_iterator i = obj.find(key);
    return i == obj.end() ? 0 : &i->second;
}

const object& require_object(const value& node, const char* label)
{
    if (!node.is<object>())
        throw std::runtime_error(std::string(label) + " must be a JSON object");
    return node.get<object>();
}

std::string text_field(const object& obj, const char* key)
{
    const value* field = member(obj, key);
    if (!field)
        return "";
    if (!field->is<std::string>())
        throw std::runtime_error(std::string(key) + " must be a string");
    return field->get<std::string>();
}

unsigned int timeout_field(const object& obj, const char* key, unsigned int fallback, unsigned int maximum)
{
    const value* field = member(obj, key);
    if (!field)
        return fallback;
    if (field->is<double>()) {
        const double number = field->get<double>();
        if (number >= 1 && number <= maximum && number == static_cast<unsigned int>(number))
            return static_cast<unsigned int>(number);
    }
    std::ostringstream error;
    error << "Provider " << key << " must be an integer from 1 to " << maximum;
    throw std::runtime_error(error.str());
}

double unit_price(const object& model, const char* name)
{
    const value* cost = member(model, "cost");
    const value* rate = cost && cost->is<object>() ? member(cost->get<object>(), name) : 0;
    if (!rate || !rate->is<double>())
        return -1;
    const double n = rate->get<double>();
    return n >= 0 && n <= 1e9 ? n : -1;
}

unsigned int token_limit(const object& model, const char* name)
{
    const value* entry = member(model, name);
    if (!entry)
        return 0;
    const double n = entry->is<double>() ? entry->get<double>() : 0;
    if (!(n >= 1 && n <= 2147483647.0 && n == static_cast<unsigned int>(n)))
        throw std::runtime_error(std::string("Model ") + name + " must be a positive integer up to 2147483647");
    return static_cast<unsigned int>(n);
}

std::string output_field(const object& config, const std::string& fallback)
{
    const value* compat = member(config, "compat");
    const value* field = compat && compat->is<object>() ? member(compat->get<object>(), "maxTokensField") : 0;
    if (!field)
        return fallback;
    if (!field->is<std::string>() || (field->get<std::string>() != "max_tokens" &&
        field->get<std::string>() != "max_completion_tokens"))
        throw std::runtime_error("compat.maxTokensField must be max_tokens or max_completion_tokens");
    return field->get<std::string>();
}

bool stream_usage(const object& config, bool fallback)
{
    const value* compat = member(config, "compat");
    if (!compat || !compat->is<object>())
        return fallback;
    const value* field = member(compat->get<object>(), "supportsUsageInStreaming");
    if (!field)
        return fallback;
    if (!field->is<bool>())
        throw std::runtime_error("compat.supportsUsageInStreaming must be a boolean");
    return field->get<bool>();
}

object read_config(const std::string& dir, const char* name, bool optional)
{
    errno = 0;
    std::ifstream input((dir + "/" + name).c_str(), std::ios::binary);
    if (!input) {
        if (optional && errno == ENOENT)
            return object();
        throw std::runtime_error(std::string("Cannot open ") + name + " in the agent directory");
    }
    std::string text;
    char buffer[4096];
    while (input.read(buffer, sizeof(buffer)) || input.gcount()) {
        text.append(buffer, static_cast<std::string::size_type>(input.gcount()));
        if (text.size() > 1024UL * 1024UL)
            throw std::runtime_error(std::string(name) + " exceeds 1 MiB");
    }
    if (input.bad() || !input.eof())
        throw std::runtime_error(std::string("Cannot read ") + name);
    return require_object(parse_json(text, name), name);
}

object read_providers(const std::string& dir)
{
    const object configuration = read_config(dir, "models.json", false);
    const value* providers = member(configuration, "providers");
    if (!providers)
        throw std::runtime_error("models.json must contain a providers object");
    return require_object(*providers, "providers");
}

bool ascii_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool ascii_digit(char c)
{
    return c >= '0' && c <= '9';
}

std::string resolve_secret(const std::string& text)
{
    if (text.empty())
        return text;
    if (text[0] == '!')
        throw std::runtime_error("Credential commands are not supported; use an environment variable");
    if (text[0] != '$')
        return text;
    if (text.size() > 1 && (text[1] == '$' || text[1] == '!'))
        return text.substr(1);
    std::string name = text.substr(1);
    if (name.size() >= 2 && name[0] == '{' && name[name.size() - 1] == '}')
        name = name.substr(1, name.size() - 2);
    if (name.empty() || !(ascii_letter(name[0]) || name[0] == '_'))
        throw std::runtime_error("Invalid credential environment variable reference");
    for (std::string::size_type i = 1; i < name.size(); ++i) {
        if (!(ascii_letter(name[i]) || ascii_digit(name[i]) || name[i] == '_'))
            throw std::runtime_error("Invalid credential environment variable reference");
    }
    const char* secret = std::getenv(name.c_str());
    if (!secret || !*secret)
        throw std::runtime_error("A configured credential environment variable is empty or unset");
    return secret;
}

void validate_header_value(const std::string& text)
{
    // Leave room for curl config quoting on old versions of curl.
    if (text.size() > 1800)
        throw std::runtime_error("A configured HTTP header is too long");
    for (std::string::size_type i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 32 || c == 127)
            throw std::runtime_error("A configured HTTP header contains a control character");
    }
}

void add_headers(object& headers, const object& cfg)
{
    const value* field = member(cfg, "headers");
    if (!field)
        return;
    const object& src = require_object(*field, "headers");
    for (object::const_iterator i = src.begin(); i != src.end(); ++i) {
        std::string name = i->first;
        if (name.empty() || name.size() > 128 || !i->second.is<std::string>())
            throw std::runtime_error("Invalid configured HTTP header");
        for (std::string::size_type n = 0; n < name.size(); ++n) {
            const char c = name[n];
            if (!(ascii_letter(c) || ascii_digit(c) || c == '-' || c == '_'))
                throw std::runtime_error("Unsupported character in HTTP header name");
            if (c >= 'A' && c <= 'Z')
                name[n] = static_cast<char>(c - 'A' + 'a');
        }
        if (name == "host" || name == "proxy-authorization" || name == "transfer-encoding" ||
            name == "content-length" || name == "connection" || name == "expect" || name == "content-type")
            throw std::runtime_error("Overriding HTTP routing or body framing headers is not supported");
        headers[name] = i->second;
    }
}

bool loopback_host(const std::string& host)
{
    const char* const names[] = {"127.0.0.1", "localhost", "[::1]"};
    for (unsigned int i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        const std::string name = names[i];
        if (host == name)
            return true;
        if (host.compare(0, name.size() + 1, name + ':') == 0 && host.size() > name.size() + 1 &&
            host.find_first_not_of("0123456789", name.size() + 1) == std::string::npos)
            return true;
    }
    return false;
}

std::string endpoint(std::string base, bool allow_insecure_http, bool& remote_http)
{
    const bool https = base.compare(0, 8, "https://") == 0;
    if (!https && base.compare(0, 7, "http://") != 0)
        throw std::runtime_error("baseUrl must use https:// or http://");
    for (std::string::size_type i = 0; i < base.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(base[i]);
        if (c <= 32 || c == 127 || c == '\\' || c == '?' || c == '#')
            throw std::runtime_error("baseUrl must not contain spaces, control characters, query strings, or fragments");
    }
    const std::string::size_type start = https ? 8 : 7;
    const std::string host = base.substr(start, base.find('/', start) - start);
    if (host.empty() || host.find_first_of("@%") != std::string::npos)
        throw std::runtime_error("baseUrl must contain a host without embedded credentials");
    remote_http = !https && !loopback_host(host);
    if (remote_http && !allow_insecure_http)
        throw std::runtime_error("Use HTTPS for a non-loopback baseUrl, or set allowInsecureHttp: true on the provider to opt in");
    while (base.size() > start && base[base.size() - 1] == '/')
        base.erase(base.size() - 1);
    return base + "/chat/completions";
}

} // namespace

picojson::value parse_json(const std::string& text, const std::string& label)
{
    value result;
    std::string::const_iterator pos = text.begin();
    const std::string error = picojson::parse(result, pos, text.end());
    while (pos != text.end() && (*pos == ' ' || *pos == '\t' || *pos == '\r' || *pos == '\n'))
        ++pos;
    if (!error.empty() || pos != text.end())
        throw std::runtime_error("Invalid JSON in " + label);
    return result;
}

picojson::object read_settings(const std::string& dir)
{
    return read_config(dir, "settings.json", true);
}

std::vector<ModelChoice> configured_models(const std::string& dir)
{
    const object providers = read_providers(dir);
    std::vector<ModelChoice> found;
    for (object::const_iterator provider = providers.begin(); provider != providers.end(); ++provider) {
        if (provider->first.empty() || !provider->second.is<object>())
            continue;
        const value* declared = member(provider->second.get<object>(), "models");
        if (!declared || !declared->is<array>())
            continue;
        const array& models = declared->get<array>();
        for (array::const_iterator model = models.begin(); model != models.end(); ++model) {
            const value* id = model->is<object>() ? member(model->get<object>(), "id") : 0;
            if (id && id->is<std::string>() && !id->get<std::string>().empty()) {
                ModelChoice choice;
                choice.provider = provider->first;
                choice.id = id->get<std::string>();
                found.push_back(choice);
            }
        }
    }
    return found;
}

Model load_model(const std::string& dir, const std::string& provider, const std::string& id)
{
    const object settings = read_settings(dir);
    const object providers = read_providers(dir);
    Model result;
    result.verbose = false;
    const std::string default_provider = text_field(settings, "defaultProvider");
    result.provider = provider.empty() ? default_provider : provider;
    if (result.provider.empty() && providers.size() == 1)
        result.provider = providers.begin()->first;
    if (result.provider.empty())
        throw std::runtime_error("Select a provider with --provider or settings.json defaultProvider");
    const value* configured_provider = member(providers, result.provider);
    if (!configured_provider)
        throw std::runtime_error("Provider not defined in models.json; Pi's built-in model catalog is not supported");
    const object& p = require_object(*configured_provider, "Selected provider");
    const value* model_list = member(p, "models");
    if (!model_list || !model_list->is<array>() || model_list->get<array>().empty())
        throw std::runtime_error("Add explicit models to the selected provider in models.json");
    const array& models = model_list->get<array>();
    result.id = id;
    if (result.id.empty() && (default_provider.empty() || result.provider == default_provider))
        result.id = text_field(settings, "defaultModel");
    if (result.id.empty() && models.size() == 1)
        result.id = text_field(require_object(models.front(), "Model entry"), "id");
    if (result.id.empty())
        throw std::runtime_error("Select a model with --model or settings.json defaultModel");
    const object* m = 0;
    for (array::const_iterator it = models.begin(); it != models.end(); ++it) {
        const object& candidate = require_object(*it, "Model entry");
        if (text_field(candidate, "id") == result.id) {
            if (m)
                throw std::runtime_error("Duplicate model ID in the selected provider");
            m = &candidate;
        }
    }
    if (!m)
        throw std::runtime_error("Selected model not found in the provider's models list");
    const std::string model_api = text_field(*m, "api");
    if ((model_api.empty() ? text_field(p, "api") : model_api) != "openai-completions")
        throw std::runtime_error("Unsupported API; Pi98 currently requires openai-completions");
    const value* allow_insecure_http = member(p, "allowInsecureHttp");
    if (allow_insecure_http && !allow_insecure_http->is<bool>())
        throw std::runtime_error("Provider allowInsecureHttp must be a boolean");
    const std::string model_url = text_field(*m, "baseUrl");
    result.url = endpoint(model_url.empty() ? text_field(p, "baseUrl") : model_url,
                          allow_insecure_http && allow_insecure_http->get<bool>(), result.remote_http);
    result.input_price = unit_price(*m, "input");
    result.output_price = unit_price(*m, "output");
    result.context_window = token_limit(*m, "contextWindow");
    result.max_tokens = token_limit(*m, "maxTokens");
    result.max_tokens_field = output_field(*m, output_field(p, "max_tokens"));
    result.stream_usage = stream_usage(*m, stream_usage(p, true));
    result.connect_timeout_seconds = timeout_field(p, "connectTimeoutSeconds", 30, 120);
    result.request_timeout_seconds = timeout_field(p, "requestTimeoutSeconds", 120, 600);
    if (result.request_timeout_seconds < result.connect_timeout_seconds)
        throw std::runtime_error("Provider requestTimeoutSeconds must not be shorter than connectTimeoutSeconds");
    add_headers(result.headers, p);
    add_headers(result.headers, *m);
    for (object::iterator it = result.headers.begin(); it != result.headers.end(); ++it) {
        const std::string resolved = resolve_secret(it->second.get<std::string>());
        validate_header_value(resolved);
        it->second = value(resolved);
    }
    if (!member(result.headers, "authorization")) {
        const std::string key = resolve_secret(text_field(p, "apiKey"));
        if (!key.empty()) {
            validate_header_value("Bearer " + key);
            result.headers["authorization"] = value("Bearer " + key);
        }
    }
    return result;
}

} // namespace pi98
