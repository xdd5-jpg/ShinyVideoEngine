#pragma once

#include "types.hpp"
#include <memory>
#include <string>
#include <vector>

namespace shiny {

class IMediaStream {
public:
    virtual ~IMediaStream() = default;
    virtual MediaInfo info() const = 0;
    virtual bool seekToFrame(int frameIndex) = 0;
    virtual bool nextFrame(FrameRGBA& outFrame) = 0;
    virtual int currentFrameIndex() const = 0;
};

// Probes file header / container without decoding all frames into RAM
bool probeMedia(const std::string& path, MediaInfo& outInfo, std::string& outError);

// Opens a progressive streaming decoder for images, animated GIFs, image sequences, or videos
std::unique_ptr<IMediaStream> openMediaStream(
    const std::string& path,
    double fallbackFps,
    std::string& outError
);

} // namespace shiny
