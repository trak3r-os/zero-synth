#include "audio/wav_writer.h"

#include <algorithm>
#include <cstring>

namespace zero {

static void putU32(std::FILE* f, std::uint32_t v) {
    unsigned char b[4] = {static_cast<unsigned char>(v & 0xFF), static_cast<unsigned char>((v >> 8) & 0xFF),
                          static_cast<unsigned char>((v >> 16) & 0xFF), static_cast<unsigned char>((v >> 24) & 0xFF)};
    std::fwrite(b, 1, 4, f);
}
static void putU16(std::FILE* f, std::uint16_t v) {
    unsigned char b[2] = {static_cast<unsigned char>(v & 0xFF), static_cast<unsigned char>((v >> 8) & 0xFF)};
    std::fwrite(b, 1, 2, f);
}

bool WavWriter::open(const std::string& path, unsigned int sampleRate, unsigned int channels,
                     unsigned int bitsPerSample) {
    close();
    file_ = std::fopen(path.c_str(), "wb");
    if (!file_) return false;
    channels_ = channels;
    bits_ = bitsPerSample;

    std::fwrite("RIFF", 1, 4, file_);
    putU32(file_, 36 + 0); // placeholder sizes
    std::fwrite("WAVE", 1, 4, file_);
    std::fwrite("fmt ", 1, 4, file_);
    putU32(file_, 16);
    putU16(file_, 1); // PCM
    putU16(file_, static_cast<std::uint16_t>(channels));
    putU32(file_, sampleRate);
    putU32(file_, sampleRate * channels * (bits_ / 8));
    putU16(file_, static_cast<std::uint16_t>(channels * (bits_ / 8)));
    putU16(file_, static_cast<std::uint16_t>(bits_));
    std::fwrite("data", 1, 4, file_);
    putU32(file_, 0);
    framesWritten_ = 0;
    dataSize_ = 0;
    return true;
}

void WavWriter::write(const float* interleaved, unsigned int frames) {
    if (!file_) return;
    const unsigned int bytesPerSample = bits_ / 8;
    for (unsigned int i = 0; i < frames * channels_; ++i) {
        float s = std::clamp(interleaved[i], -1.0f, 1.0f);
        if (bits_ == 16) {
            std::int16_t q = static_cast<std::int16_t>(s * 32767.0f);
            putU16(file_, static_cast<std::uint16_t>(q));
            dataSize_ += 2;
        } else { // 24-bit
            std::int32_t q = static_cast<std::int32_t>(s * 8388607.0f);
            unsigned char b[3] = {static_cast<unsigned char>(q & 0xFF), static_cast<unsigned char>((q >> 8) & 0xFF),
                                  static_cast<unsigned char>((q >> 16) & 0xFF)};
            std::fwrite(b, 1, 3, file_);
            dataSize_ += 3;
        }
    }
    framesWritten_ += frames;
    (void)bytesPerSample;
}

void WavWriter::close() {
    if (!file_) return;
    // Patch sizes.
    std::fseek(file_, 4, SEEK_SET);
    putU32(file_, 36 + dataSize_);
    std::fseek(file_, 40, SEEK_SET);
    putU32(file_, dataSize_);
    std::fclose(file_);
    file_ = nullptr;
}

} // namespace zero
