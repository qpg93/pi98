#include "tools.hpp"
#include "local.hpp"

#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <iostream>
#include <regex.h>
#include <signal.h>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace pi98 {
namespace {

const std::size_t max_entries = 10000;
const std::size_t max_file = 1024UL * 1024UL;
const std::size_t max_scan = 16 * max_file;
const std::size_t max_output = 32UL * 1024UL;

volatile sig_atomic_t interrupted = 0;

void interrupt_search(int) { interrupted = 1; }

class SearchInterrupt {
public:
    SearchInterrupt()
    {
        interrupted = 0;
        struct sigaction action;
        action.sa_handler = interrupt_search;
        action.sa_flags = 0;
        sigemptyset(&action.sa_mask);
        if (sigaction(SIGINT, &action, &previous_) != 0)
            throw std::runtime_error("Cannot install search interruption handler");
    }
    ~SearchInterrupt()
    {
        sigaction(SIGINT, &previous_, 0);
        interrupted = 0;
    }
private:
    SearchInterrupt(const SearchInterrupt&);
    SearchInterrupt& operator=(const SearchInterrupt&);
    struct sigaction previous_;
};

void check_cancelled()
{
    if (interrupted)
        throw RequestCancelled("Search interrupted; task cancelled. Partial results not sent.");
}

std::size_t next_char(const std::string& text, std::size_t at)
{
    ++at;
    while (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xc0) == 0x80)
        ++at;
    return at;
}

// Only '*' and '?' have special meaning. Avoid shell expansion and recursive
// glob backtracking. Both names and patterns have already passed UTF-8 checks.
bool matches(const std::string& pattern, const std::string& name)
{
    std::size_t p = 0, n = 0, star = std::string::npos, retry = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = ++p;
            retry = n;
        } else if (p < pattern.size() && pattern[p] == '?') {
            ++p;
            n = next_char(name, n);
        } else if (p < pattern.size() && pattern[p] == name[n]) {
            ++p;
            ++n;
        } else if (star != std::string::npos) {
            p = star;
            retry = next_char(name, retry);
            n = retry;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*')
        ++p;
    return p == pattern.size();
}

std::string lower_ascii(std::string text)
{
    for (std::size_t i = 0; i < text.size(); ++i)
        if (text[i] >= 'A' && text[i] <= 'Z')
            text[i] += 'a' - 'A';
    return text;
}

bool subsequence(const std::string& query, const std::string& name)
{
    std::size_t at = 0;
    for (std::size_t i = 0; i < query.size();) {
        const std::size_t end = next_char(query, i);
        at = name.find(query.data() + i, at, end - i);
        if (at == std::string::npos)
            return false;
        at += end - i;
        i = end;
    }
    return true;
}

class Directory {
public:
    explicit Directory(Fd& fd) : dir_(fdopendir(fd.get()))
    {
        if (!dir_)
            throw std::runtime_error("Cannot list directory");
        fd.release();
    }
    ~Directory() { closedir(dir_); }
    DIR* get() const { return dir_; }
private:
    Directory(const Directory&);
    Directory& operator=(const Directory&);
    DIR* dir_;
};

std::size_t number(const picojson::value& value, std::size_t maximum)
{
    const double n = value.is<double>() ? value.get<double>() : 0;
    if (!(n >= 1 && n <= maximum && n == static_cast<std::size_t>(n)))
        throw std::runtime_error("Invalid search limit or offset");
    return static_cast<std::size_t>(n);
}

std::string pattern(const picojson::object& args, const char* key, bool basename)
{
    const std::string text = argument(args, key);
    validate_text(text, 256);
    if (text.empty() || text.find_first_of("\r\n") != std::string::npos || (basename && text.find('/') != std::string::npos))
        throw std::runtime_error("Expected a nonempty single-line pattern; globs match basenames only");
    return text;
}

struct Query {
    explicit Query(const std::string& name) : tool(name), limit(200), offset(1), context(0), regex(false), fold(false) {}
    void parse(const picojson::object& args)
    {
        if (tool != "ls")
            needle = pattern(args, "pattern", tool == "find");
        for (picojson::object::const_iterator i = args.begin(); i != args.end(); ++i) {
            const std::string& key = i->first;
            if (key == "path" || (key == "pattern" && tool != "ls"))
                continue;
            if (key == "limit")
                limit = number(i->second, 500);
            else if (key == "offset")
                offset = number(i->second, read_range_max);
            else if (key == "include")
                include = pattern(args, "include", true);
            else if (key == "excludeDir")
                exclude = pattern(args, "excludeDir", true);
            else if (tool == "grep" && key == "context")
                context = number(i->second, 10);
            else if (tool == "grep" && (key == "regex" || key == "ignoreCase") && i->second.is<bool>())
                (key == "regex" ? regex : fold) = i->second.get<bool>();
            else
                throw std::runtime_error("Unexpected search argument; check the tool schema");
        }
    }
    std::string tool, needle, include, exclude;
    std::size_t limit, offset, context;
    bool regex, fold;
};

class Expression {
public:
    explicit Expression(const Query& query) : active_(query.regex)
    {
        if (!active_)
            return;
        // Avoid interval expansion and non-regular backreferences in libc.
        const std::string& p = query.needle;
        for (std::size_t i = 0; i < p.size(); ++i) {
            if (p[i] == '{' || (p[i] == '\\' && i + 1 < p.size() && p[i + 1] >= '0' && p[i + 1] <= '9'))
                throw std::runtime_error("Regex intervals and backreferences are not supported");
        }
        if (regcomp(&compiled_, p.c_str(), REG_EXTENDED | REG_NOSUB | (query.fold ? REG_ICASE : 0)) != 0)
            throw std::runtime_error("Invalid extended regular expression");
    }
    ~Expression() { if (active_) regfree(&compiled_); }
    bool test(const std::string& line) const
    {
        const int code = regexec(&compiled_, line.c_str(), 0, 0, 0);
        if (code && code != REG_NOMATCH)
            throw std::runtime_error("Cannot evaluate regular expression");
        return code == 0;
    }
private:
    Expression(const Expression&);
    Expression& operator=(const Expression&);
    bool active_;
    regex_t compiled_;
};

class Search {
public:
    Search(const Query& query, const Project& project) : q_(query), project_(project), expression_(query),
        needle_(query.fold ? lower_ascii(query.needle) : query.needle), entries_(0), scanned_(0),
        seen_(0), count_(0), skipped_(0), stopped_(false), next_(0), cache_(0) {}

    void run(const std::string& path, bool file = false, ReadCache* cache = 0)
    {
        if (cache && q_.tool == "grep") {
            cache_ = cache;
            // Filters and traversal are always reevaluated; only the line
            // matcher affects the number of hits in any individual file.
            const std::string key = std::string(q_.regex ? "R" : "L") + (q_.fold ? "i" : "s") + q_.needle;
            if (cache->grep_query != key) {
                cache->grep_query = key;
                cache->grep_counts.clear();
            }
        }
        if (path != ".") {
            for (std::size_t at = 0; at < path.size();) {
                const std::size_t slash = path.find('/', at);
                if (slash == std::string::npos)
                    break;
                if (excluded(path.substr(at, slash - at)))
                    return;
                at = slash + 1;
            }
        }
        const std::size_t slash = path.rfind('/');
        const std::string name = path.substr(slash + 1);
        Fd root(open_local(path, O_RDONLY | O_DIRECTORY));
        if (root.get() >= 0) {
            if (file)
                throw std::runtime_error("Search target changed from file to directory");
            if (path == "." || !excluded(name))
                walk(root, path, 0);
            return;
        }
        if (file && q_.tool == "grep" && path != ".") {
            Fd parent(open_local(slash == std::string::npos ? "." : path.substr(0, slash), O_RDONLY | O_DIRECTORY));
            struct stat info;
            if (parent.get() >= 0 && fstatat(parent.get(), name.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0 &&
                S_ISREG(info.st_mode) && info.st_nlink == 1) {
                if (included(name))
                    grep_file(parent.get(), name, path, info);
                return;
            }
        }
        throw std::runtime_error("Search path unavailable, linked or not a directory");
    }

    std::string result(ToolActivity& activity) const
    {
        std::ostringstream summary;
        summary << count_ << (q_.tool == "ls" ? " entries" : " matches");
        if (skipped_)
            summary << ", " << skipped_ << " skipped (unreadable, non-text or over scan limits)";
        if (next_)
            summary << ", truncated; next offset: " << next_;
        else if (stopped_)
            summary << ", truncated: narrow the search or use read";
        activity.summary = summary.str();
        return output_ + "[" + activity.summary + "]";
    }

    std::vector<std::string> suggestions() const
    {
        return skipped_ || stopped_ ? std::vector<std::string>() : suggestions_;
    }

private:
    bool excluded(const std::string& name) const
    {
        return project_.ignores(name, true) || (!q_.exclude.empty() && matches(q_.exclude, name));
    }
    bool included(const std::string& name) const
    {
        return !project_.ignores(name, false) && (q_.include.empty() || matches(q_.include, name));
    }
    void add(const std::string& row)
    {
        if (++seen_ < q_.offset)
            return;
        if (count_ == q_.limit || row.size() + 1 > max_output - output_.size()) {
            stopped_ = true;
            if (count_)
                next_ = seen_;
            return;
        }
        output_ += row + '\n';
        ++count_;
    }

    // One block counts as one match for both limit and offset. Adjacent
    // lines are never taken from another file or charged as extra matches.
    std::string block(const std::string& path, const std::string& text, std::size_t line,
                      std::size_t at, std::size_t length, std::size_t hit) const
    {
        std::ostringstream row;
        row << path << ':' << line << ':';
        if (!q_.regex && length + path.size() + 64 >= max_output) {
            std::size_t first = hit - at > 384 ? hit - 384 : at;
            std::size_t end = std::min(at + length, first + 1024);
            while ((static_cast<unsigned char>(text[first]) & 0xc0) == 0x80)
                ++first;
            while (end < at + length && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80)
                --end;
            row << "[long line truncated] " << (first > at ? "..." : "") << text.substr(first, end - first)
                << (end < at + length ? "..." : "");
        } else {
            row << text.substr(at, length);
        }
        if (!q_.context)
            return row.str();
        std::size_t start = at, n = line;
        while (start && line - n < q_.context) {
            start = start == 1 ? 0 : text.rfind('\n', start - 2) + 1;
            --n;
        }
        std::ostringstream out;
        for (; start < text.size() && n <= line + q_.context; ++n) {
            const std::size_t end = text.find('\n', start);
            const std::size_t size = (end == std::string::npos ? text.size() : end) - start;
            if (n == line)
                out << row.str();
            else
                out << "  " << n << "- " << (size > 1024 ? "[long context line omitted]" : text.substr(start, size));
            if (end == std::string::npos || end + 1 == text.size() || n == line + q_.context)
                break;
            out << '\n';
            start = end + 1;
        }
        const std::string result = out.str();
        return result.size() < max_output ? result : row.str() + "\n[Context omitted: block too large]";
    }

    void grep_file(int dir, const std::string& name, const std::string& path, const struct stat& info)
    {
        if (info.st_size < 0 || info.st_size > static_cast<off_t>(max_file)) {
            ++skipped_;
            return;
        }
        const std::size_t bytes = static_cast<std::size_t>(info.st_size);
        if (bytes > max_scan - scanned_) {
            stopped_ = true;
            return;
        }
        scanned_ += bytes;
        Fd fd(openat(dir, name.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
        struct stat current;
        if (fd.get() < 0 || fstat(fd.get(), &current) != 0 || current.st_dev != info.st_dev ||
            current.st_ino != info.st_ino || current.st_size != info.st_size) {
            ++skipped_;
            return;
        }
        // Always charge the logical scan budget and open the current path.
        // Skip only entire, unchanged files preceding the requested page.
        if (cache_ && seen_ < q_.offset) {
            const std::map<std::string, MatchCount>::const_iterator item = cache_->grep_counts.find(path);
            if (item != cache_->grep_counts.end() && item->second.hits < q_.offset - seen_ &&
                same_read_version(item->second.version, current)) {
                seen_ += item->second.hits;
                return;
            }
        }
        const std::size_t before = seen_, skipped = skipped_;
        std::string text;
        try {
            text = read_text(fd.get(), bytes, true);
        } catch (const std::runtime_error&) {
            ++skipped_;
            return;
        }
        const std::string folded = q_.fold && !q_.regex ? lower_ascii(text) : "";
        const std::string& haystack = q_.fold && !q_.regex ? folded : text;
        std::size_t line = 1;
        for (std::size_t at = 0; !stopped_ && at < text.size(); ++line) {
            check_cancelled();
            std::size_t hit = at;
            if (!q_.regex) {
                hit = haystack.find(needle_, at);
                if (hit == std::string::npos)
                    break;
                line += std::count(text.begin() + at, text.begin() + hit, '\n');
                at = text.rfind('\n', hit) + 1;
            }
            const std::size_t end = text.find('\n', at);
            const std::size_t length = (end == std::string::npos ? text.size() : end) - at;
            if (q_.regex && length >= max_output) {
                ++skipped_;
            } else if (!q_.regex || expression_.test(text.substr(at, length))) {
                if (seen_ + 1 < q_.offset)
                    ++seen_;
                else
                    add(block(path, text, line, at, length, hit));
            }
            if (end == std::string::npos)
                break;
            at = end + 1;
        }
        if (cache_ && !stopped_ && skipped == skipped_ &&
            (cache_->grep_counts.size() < 512 || cache_->grep_counts.count(path))) {
            struct stat after;
            if (!fstat(fd.get(), &after) && same_read_version(current, after)) {
                MatchCount& count = cache_->grep_counts[path];
                count.version = current;
                count.hits = seen_ - before;
            }
        }
    }

    void walk(Fd& fd, const std::string& path, unsigned int depth)
    {
        Directory directory(fd);
        const int dir = dirfd(directory.get());
        std::vector<std::string> names;
        for (;;) {
            check_cancelled();
            errno = 0;
            const struct dirent* entry = readdir(directory.get());
            if (!entry) {
                if (errno)
                    ++skipped_;
                break;
            }
            const std::string name(entry->d_name);
            if (name == "." || name == "..")
                continue;
            if (entries_ == max_entries) {
                ++skipped_;
                break;
            }
            ++entries_;
            if (name[0] == '.')
                continue;
#ifdef DT_REG
            // A known nonmatching regular file cannot contain descendants.
            // Unknown types, directories and all candidates still use fstatat.
            if (q_.tool == "complete" && entry->d_type == DT_REG && !subsequence(needle_, lower_ascii(name))) {
                try {
                    relative_path(path == "." ? name : path + '/' + name);
                } catch (const std::runtime_error&) {
                    ++skipped_;
                }
                continue;
            }
#endif
            names.push_back(name);
        }
        std::sort(names.begin(), names.end());
        for (std::size_t i = 0; i < names.size() && !stopped_; ++i) {
            check_cancelled();
            const std::string& name = names[i];
            const std::string child = path == "." ? name : path + '/' + name;
            try {
                relative_path(child);
            } catch (const std::runtime_error&) {
                ++skipped_;
                continue;
            }
            struct stat info;
            if (fstatat(dir, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
                ++skipped_;
                continue;
            }
            if (S_ISDIR(info.st_mode)) {
                if (excluded(name))
                    continue;
                if (q_.tool == "ls") {
                    add(child + '/');
                } else if (depth >= 16 || entries_ == max_entries) {
                    ++skipped_;
                } else {
                    Fd sub(openat(dir, name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
                    if (sub.get() < 0)
                        ++skipped_;
                    else
                        walk(sub, child, depth + 1);
                }
            } else if (S_ISREG(info.st_mode) && info.st_nlink == 1 && included(name)) {
                if (q_.tool == "grep") {
                    grep_file(dir, name, child, info);
                } else if (q_.tool == "complete") {
                    if (child.find('"') == std::string::npos &&
                        subsequence(needle_, lower_ascii(name)) && suggestions_.size() < 8)
                        suggestions_.push_back(child);
                } else if (q_.tool == "ls" || matches(needle_, name)) {
                    add(child);
                }
            }
        }
    }

    const Query& q_;
    const Project& project_;
    Expression expression_;
    std::string needle_, output_;
    std::vector<std::string> suggestions_;
    std::size_t entries_, scanned_, seen_, count_, skipped_;
    bool stopped_;
    std::size_t next_;
    ReadCache* cache_;
};

} // namespace

bool Project::ignores(const std::string& name, bool directory) const
{
    for (std::size_t i = 0; i < ignore_rules.size(); ++i) {
        const std::string& rule = ignore_rules[i];
        if (rule[rule.size() - 1] == '/') {
            if (directory && matches(rule.substr(0, rule.size() - 1), name))
                return true;
        } else if (matches(rule, name)) {
            return true;
        }
    }
    return false;
}

bool Project::ignores_directory(const std::string& path) const
{
    for (std::size_t at = 0; path != "." && at < path.size();) {
        const std::size_t slash = path.find('/', at);
        if (ignores(path.substr(at, slash - at), true))
            return true;
        if (slash == std::string::npos)
            break;
        at = slash + 1;
    }
    return false;
}

std::vector<std::string> fuzzy_files(const Project& project, const std::string& path, const std::string& query)
{
    Query q("complete");
    q.needle = query;
    q.fold = true;
    Search search(q, project);
    search.run(path);
    return search.suggestions();
}

std::string search_tool(const std::string& name, const picojson::object& args, ToolActivity& activity)
{
    Query query(name);
    query.parse(args);
    std::string path = args.count("path") ? argument(args, "path") : ".";
    if (path.size() > 1 && path[path.size() - 1] == '/')
        path.erase(path.size() - 1);
    if (path != ".") {
        path = relative_path(path);
        if (path[0] == '.' || path.find("/.") != std::string::npos)
            throw std::runtime_error("Search excludes hidden paths");
    }
    Search search(query, activity.access.project);
    activity.subject = path;
    std::ostringstream notice;
    notice << name << " " << preview_line(path);
    if (name != "ls")
        notice << " recursively for " << preview_line(query.needle);
    if (query.regex) notice << " (extended regex)";
    if (query.fold) notice << " (ignore case)";
    if (!query.include.empty()) notice << " include " << preview_line(query.include);
    if (!query.exclude.empty()) notice << " exclude directories " << preview_line(query.exclude);
    if (!activity.access.project.ignore_rules.empty()) notice << " (.pi98ignore active)";
    notice << ": send up to " << query.limit << (name == "grep" ? " matching lines" : " paths")
           << " starting at result " << query.offset;
    if (query.context)
        notice << " plus up to " << query.context << " surrounding line" << (query.context == 1 ? "" : "s")
               << " on each side per match";
    notice << " to the model (non-hidden only).";
    const bool file = name == "grep" && path != "." && read_target_file(path);
    if (!activity.confirm(notice.str(), path, file))
        return "Denied by user; no search results were sent.";
    const SearchInterrupt signals;
    std::cerr << "[running] " << name << " | Ctrl-C cancels the task.\n";
    try {
        search.run(path, file, activity.cache);
    } catch (const std::runtime_error&) {
        // An interrupted directory open can fail before the next loop check.
        // Never turn that cancellation into a tool error and run later calls.
        check_cancelled();
        throw;
    }
    const std::string result = search.result(activity);
    check_cancelled();
    return result;
}

} // namespace pi98
