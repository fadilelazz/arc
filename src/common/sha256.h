// SHA-256 (FIPS 180-4). Small and portable, so the engine and its tests share one implementation.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace arc {
class Sha256 {
public:
    void update(const void* data, size_t size);
    std::string hex(); // finishes the hash; call once

private:
    void block(const uint8_t* p);
    uint32_t h_[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t buf_[64] = {};
    size_t used_ = 0;
    uint64_t total_ = 0;
};
}
