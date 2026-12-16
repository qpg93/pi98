#include "sessions.hpp"

#include <iomanip>
#include <limits.h>
#include <sstream>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

namespace pi98 {
namespace {

uint32_t rotate(uint32_t n, unsigned int bits)
{
    return (n >> bits) | (n << (32 - bits));
}

// One-shot SHA-256 (FIPS 180-4). Keep resolved headers in memory, never in
// filenames, process arguments or files. The digest only partitions sessions.
std::string sha256(std::string data)
{
    static const uint32_t k[] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
    };
    uint32_t h[] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    const uint64_t bits = static_cast<uint64_t>(data.size()) * 8;
    data += static_cast<char>(0x80);
    while (data.size() % 64 != 56)
        data += '\0';
    for (int shift = 56; shift >= 0; shift -= 8)
        data += static_cast<char>((bits >> shift) & 255);
    for (std::size_t block = 0; block < data.size(); block += 64) {
        uint32_t words[64];
        for (int i = 0; i < 16; ++i) {
            words[i] = 0;
            for (int b = 0; b < 4; ++b)
                words[i] = (words[i] << 8) | static_cast<unsigned char>(data[block + i * 4 + b]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t a = words[i - 15], b = words[i - 2];
            words[i] = words[i - 16] + (rotate(a, 7) ^ rotate(a, 18) ^ (a >> 3)) +
                       words[i - 7] + (rotate(b, 17) ^ rotate(b, 19) ^ (b >> 10));
        }
        uint32_t v[8];
        for (int i = 0; i < 8; ++i)
            v[i] = h[i];
        for (int i = 0; i < 64; ++i) {
            const uint32_t a = v[0], e = v[4];
            const uint32_t t = v[7] + (rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25)) +
                               ((e & v[5]) ^ (~e & v[6])) + k[i] + words[i];
            const uint32_t u = (rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22)) +
                               ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
            for (int j = 7; j > 0; --j)
                v[j] = v[j - 1];
            v[4] += t;
            v[0] = t + u;
        }
        for (int i = 0; i < 8; ++i)
            h[i] += v[i];
    }
    std::ostringstream result;
    result << std::hex << std::setfill('0');
    for (int i = 0; i < 8; ++i)
        result << std::setw(8) << h[i];
    return result.str();
}

} // namespace

std::string session_scope(const Model& model)
{
    char cwd[PATH_MAX];
    struct stat info;
    if (!getcwd(cwd, sizeof(cwd)) || stat(".", &info) != 0)
        throw std::runtime_error("Cannot identify the workspace for sessions");
    std::ostringstream scope;
    scope << info.st_dev << ':' << info.st_ino << '\0' << cwd << '\0' << model.provider << '\0' << model.url;
    for (picojson::object::const_iterator it = model.headers.begin(); it != model.headers.end(); ++it)
        scope << '\0' << it->first << '\0' << it->second.get<std::string>();
    return sha256(scope.str());
}

} // namespace pi98
