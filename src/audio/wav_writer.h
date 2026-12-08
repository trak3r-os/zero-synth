// ZERO-OS — minimal PCM WAV writer (16-bit and 24-bit PCM, stereo).
// Writes to a preopened FILE*-like via callback to stay portable; here std::FILE*.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

namespace zero {

class WavWriter {
public:
    // Opens `path` for writing. Returns false on failure.
    bool open(const std::string& path, unsigned int sampleRate, unsigned int channels, unsigned int bitsPerSample);
    void close();

    // Interleaved samples, float in [-1,1], clamped and dither-free quantized.
    void write(const float* interleaved, unsigned int frames);

    bool isOpen() const { return file_ != nullptr; }
    unsigned long framesWritten() const { return framesWritten_; }

private:
    std::FILE* file_ = nullptr;
    unsigned int channels_ = 2;
    unsigned int bits_ = 16;
    unsigned long framesWritten_ = 0;
    std::uint32_t dataSize_ = 0;
};

} // namespace zero
