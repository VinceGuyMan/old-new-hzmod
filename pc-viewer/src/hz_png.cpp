#include "hz_png.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <vector>

namespace hzpc {

namespace {

uint32_t crc32Update(uint32_t crc, const uint8_t *buf, size_t len) {
    static const auto table = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[n] = c;
        }
        return t;
    }();
    uint32_t c = crc ^ 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c = table[(c ^ buf[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

uint32_t adler32Update(uint32_t adler, const uint8_t *buf, size_t len) {
    uint32_t s1 = adler & 0xFFFFu;
    uint32_t s2 = (adler >> 16) & 0xFFFFu;
    for (size_t i = 0; i < len; ++i) {
        s1 = (s1 + buf[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    return (s2 << 16) | s1;
}

void appendU32BE(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void appendChunk(std::vector<uint8_t> &png, const char type[4], const uint8_t *data, size_t len) {
    appendU32BE(png, static_cast<uint32_t>(len));
    const size_t typeStart = png.size();
    png.insert(png.end(), type, type + 4);
    if (len > 0) {
        png.insert(png.end(), data, data + len);
    }
    const uint32_t crc = crc32Update(0u, png.data() + typeStart, 4u + len);
    appendU32BE(png, crc);
}

} // namespace

bool writeRgbaPng(const std::string &path, const uint32_t *rgba, int width, int height) {
    if (!rgba || width <= 0 || height <= 0) {
        return false;
    }

    std::vector<uint8_t> rawRows;
    const size_t rowStride = 1u + static_cast<size_t>(width) * 4u;
    rawRows.resize(rowStride * static_cast<size_t>(height));
    for (int y = 0; y < height; ++y) {
        uint8_t *dst = rawRows.data() + static_cast<size_t>(y) * rowStride;
        dst[0] = 0; // Filter type None
        std::memcpy(dst + 1, rgba + static_cast<size_t>(y) * width, static_cast<size_t>(width) * 4u);
    }

    // Stored zlib container wrapping uncompressed DEFLATE blocks (max 65535 B per block)
    std::vector<uint8_t> zlib;
    zlib.push_back(0x78u);
    zlib.push_back(0x01u);

    size_t offset = 0;
    const size_t total = rawRows.size();
    while (offset < total) {
        const size_t chunk = std::min<size_t>(65535u, total - offset);
        const bool last = (offset + chunk == total);
        zlib.push_back(last ? 0x01u : 0x00u);
        const uint16_t len16 = static_cast<uint16_t>(chunk);
        const uint16_t nlen16 = static_cast<uint16_t>(~len16);
        zlib.push_back(static_cast<uint8_t>(len16 & 0xFFu));
        zlib.push_back(static_cast<uint8_t>(len16 >> 8));
        zlib.push_back(static_cast<uint8_t>(nlen16 & 0xFFu));
        zlib.push_back(static_cast<uint8_t>(nlen16 >> 8));
        zlib.insert(zlib.end(), rawRows.data() + offset, rawRows.data() + offset + chunk);
        offset += chunk;
    }
    const uint32_t adler = adler32Update(1u, rawRows.data(), rawRows.size());
    appendU32BE(zlib, adler);

    static const uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    std::vector<uint8_t> png(kSig, kSig + 8);

    std::vector<uint8_t> ihdr;
    appendU32BE(ihdr, static_cast<uint32_t>(width));
    appendU32BE(ihdr, static_cast<uint32_t>(height));
    ihdr.push_back(8u); // bit depth
    ihdr.push_back(6u); // color type RGBA
    ihdr.push_back(0u); // compression
    ihdr.push_back(0u); // filter
    ihdr.push_back(0u); // interlace
    appendChunk(png, "IHDR", ihdr.data(), ihdr.size());
    appendChunk(png, "IDAT", zlib.data(), zlib.size());
    appendChunk(png, "IEND", nullptr, 0);

    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        return false;
    }
    f.write(reinterpret_cast<const char *>(png.data()), static_cast<std::streamsize>(png.size()));
    return f.good();
}

} // namespace hzpc
