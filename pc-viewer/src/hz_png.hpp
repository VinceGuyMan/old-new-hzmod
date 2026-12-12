#ifndef HZPC_PNG_HPP
#define HZPC_PNG_HPP

#include <cstdint>
#include <string>

namespace hzpc {

/// Writes an uncompressed valid 32-bit RGBA PNG image to `path` with zero external libraries.
bool writeRgbaPng(const std::string &path, const uint32_t *rgba, int width, int height);

} // namespace hzpc

#endif // HZPC_PNG_HPP
