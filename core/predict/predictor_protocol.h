#pragma once

#include <cstdint>

// Wire format between Inline and the InlinePredictor helper. Both ends are always built together.
namespace predictor_protocol {

constexpr uint32_t kRequestMagic = 0x494E4C50;  // 'INLP'
constexpr uint32_t kResponseMagic = 0x494E4C52; // 'INLR'
constexpr uint32_t kMaxContextBytes = 8192;     // 1,500 characters can take up to three bytes each
constexpr uint32_t kMaxPartialBytes = 256;
constexpr uint32_t kMaxReplyBytes = 1024;
enum Op : uint8_t { kPredict = 1, kWarmup = 2, kShutdown = 3 };

#pragma pack(push, 1)
struct RequestHeader {
    uint32_t magic = kRequestMagic;
    uint8_t op = kPredict;
    uint8_t maxWords = 3;
    uint16_t reserved = 0;
    uint64_t generation = 0;
    uint32_t contextLen = 0;
    uint32_t partialLen = 0;
};
struct ResponseHeader {
    uint32_t magic = kResponseMagic;
    uint64_t generation = 0;
    int64_t latencyUs = 0;
    float confidence = 0.0f;
    uint32_t textLen = 0;
};
#pragma pack(pop)

} // namespace predictor_protocol
