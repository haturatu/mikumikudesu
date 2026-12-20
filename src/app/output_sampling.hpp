#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace dayo::app {
inline float halton(std::uint32_t index, std::uint32_t base) noexcept {
    float result = 0.0F;
    float fraction = 1.0F / static_cast<float>(base);
    while (index != 0) {
        result += static_cast<float>(index % base) * fraction;
        index /= base;
        fraction /= static_cast<float>(base);
    }
    return result;
}

inline std::uint64_t videoOutputFrameCount(std::uint64_t firstFrame, std::uint64_t lastFrame, double sourceFps,
                                           double outputFps) {
    const auto intervals = static_cast<double>(lastFrame - firstFrame) * outputFps / sourceFps;
    if (!std::isfinite(intervals) || intervals > static_cast<double>(std::numeric_limits<std::uint64_t>::max() - 1U)) {
        throw std::invalid_argument("video frame range produces too many output frames");
    }
    return static_cast<std::uint64_t>(std::ceil(std::max(intervals, 0.0) - 1e-9)) + 1U;
}

inline float videoSourceFrame(std::uint64_t outputFrame, std::uint64_t firstFrame, std::uint64_t lastFrame,
                              double sourceFps, double outputFps) noexcept {
    const auto value = static_cast<double>(firstFrame) + static_cast<double>(outputFrame) * sourceFps / outputFps;
    return static_cast<float>(std::min(static_cast<double>(lastFrame), value));
}

} // namespace dayo::app
