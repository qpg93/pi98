#include "tools.hpp"
#include "local.hpp"

#include <algorithm>
#include <sstream>

namespace pi98 {
namespace {

const std::size_t preview_limit = 16UL * 1024UL;

struct Lines {
    explicit Lines(const std::string& source) : text(source), offsets(1, 0)
    {
        for (std::size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\n')
                offsets.push_back(i + 1);
        if (offsets.back() != text.size())
            offsets.push_back(text.size());
    }
    int size() const { return static_cast<int>(offsets.size()) - 1; }
    bool equal(int i, const Lines& other, int j) const
    {
        const std::size_t bytes = offsets[i + 1] - offsets[i];
        return bytes == other.offsets[j + 1] - other.offsets[j] &&
               text.compare(offsets[i], bytes, other.text, other.offsets[j], bytes) == 0;
    }
    const std::string& text;
    std::vector<std::size_t> offsets;
};

struct Block {
    Block(int a, int b, int c, int d) : first(a), last(b), start(c), end(d) {}
    int first, last, start, end; // Half-open ranges in the old and new files.
};

typedef std::vector<Block> Blocks;

// Bounded Myers line diff. Cap both trace memory and work on repetitive
// input. On exhaustion show the entire changed interval, never a partial diff.
Blocks differences(const Lines& a, const Lines& b)
{
    int first = 0, n = a.size(), m = b.size();
    while (first < n && first < m && a.equal(first, b, first))
        ++first;
    while (first < n && first < m && a.equal(n - 1, b, m - 1)) {
        --n;
        --m;
    }
    const Blocks fallback(1, Block(first, n, first, m));
    if (first == n || first == m)
        return fallback;
    const int depth = 384, center = depth + 1;
    int work = 4 * (a.size() + b.size()) + 65536;
    std::vector<int> reach(2 * center + 1, first);
    std::vector<std::vector<int> > trace;
    for (int d = 1; d <= depth; ++d) {
        trace.push_back(reach);
        for (int k = -d; k <= d; k += 2) {
            const int slot = center + k;
            int x = k == -d || (k != d && reach[slot - 1] < reach[slot + 1]) ?
                    reach[slot + 1] : reach[slot - 1] + 1;
            int y = x - k;
            while (x < n && y < m && a.equal(x, b, y)) {
                if (!--work)
                    return fallback;
                ++x;
                ++y;
            }
            reach[slot] = x;
            if (x != n || y != m)
                continue;
            Blocks blocks;
            for (int step = d; step > 0; --step) {
                const std::vector<int>& prev = trace[step - 1];
                const int diagonal = x - y;
                const int i = center + diagonal;
                const bool insert = diagonal == -step || (diagonal != step && prev[i - 1] < prev[i + 1]);
                x = prev[i + (insert ? 1 : -1)];
                y = x - diagonal + (insert ? -1 : 1);
                const int last = x + !insert, end = y + insert;
                if (!blocks.empty() && blocks.back().first == last && blocks.back().start == end) {
                    blocks.back().first = x;
                    blocks.back().start = y;
                } else {
                    blocks.push_back(Block(x, last, y, end));
                }
            }
            std::reverse(blocks.begin(), blocks.end());
            return blocks;
        }
    }
    return fallback;
}

void rows(std::string& out, const Lines& lines, int from, int to, char mark, bool color)
{
    for (int i = from; i < to && out.size() <= preview_limit; ++i) {
        const std::size_t end = lines.offsets[i + 1];
        const bool terminated = lines.text[end - 1] == '\n';
        if (color && mark != ' ')
            out += mark == '+' ? "\033[32m" : "\033[31m";
        out += mark;
        out += ' ';
        out += preview_line(lines.text.substr(lines.offsets[i], end - lines.offsets[i] - terminated));
        if (color && mark != ' ')
            out += "\033[0m";
        out += '\n';
        if (!terminated)
            out += "\\ No newline at end of file\n";
    }
}

std::string unified(const Lines& a, const Lines& b, const Blocks& changes, bool color)
{
    std::string out;
    const int context = 2;
    for (std::size_t i = 0; i < changes.size() && out.size() <= preview_limit;) {
        const Block& first = changes[i];
        std::size_t j = i + 1;
        while (j < changes.size() && changes[j].first - changes[j - 1].last <= 2 * context)
            ++j;
        const Block& last = changes[j - 1];
        const int before = std::min(first.first, context), after = std::min(a.size() - last.last, context);
        const int old_count = last.last - first.first + before + after;
        const int new_count = last.end - first.start + before + after;
        std::ostringstream header;
        header << "@@ -" << first.first - before + (old_count != 0) << ',' << old_count
               << " +" << first.start - before + (new_count != 0) << ',' << new_count << " @@\n";
        out += header.str();
        int at = first.first - before;
        for (; i < j; ++i) {
            const Block& block = changes[i];
            rows(out, a, at, block.first, ' ', false);
            rows(out, a, block.first, block.last, '-', color);
            rows(out, b, block.start, block.end, '+', color);
            at = block.last;
        }
        rows(out, a, at, at + after, ' ', false);
    }
    return out;
}

} // namespace

std::string change_preview(const std::string& old_text, const std::string& new_text, bool color)
{
    const Lines a(old_text), b(new_text);
    const Blocks blocks = differences(a, b);
    std::string out = unified(a, b, blocks, color);
    if (out.size() > preview_limit) {
        out.clear();
        for (std::size_t i = 0; i < blocks.size(); ++i) {
            const Block& block = blocks[i];
            std::size_t x = a.offsets[block.first], y = b.offsets[block.start];
            std::size_t n = a.offsets[block.last], m = b.offsets[block.end];
            while (x < n && y < m && old_text[x] == new_text[y]) { ++x; ++y; }
            while (x < n && y < m && old_text[n - 1] == new_text[m - 1]) { --n; --m; }
            std::ostringstream header;
            header << "Change at byte offset " << x << " (remove " << n - x << ", add " << m - y << "):\n";
            out += header.str() + "--- removed bytes ---\n" + preview_text(old_text.substr(x, n - x)) +
                   "\n--- added bytes ---\n" + preview_text(new_text.substr(y, m - y)) + "\n";
            if (out.size() > preview_limit)
                throw std::runtime_error("Change is too large to show in an approval preview");
        }
    }
    return out + "--- end preview ---";
}

} // namespace pi98
