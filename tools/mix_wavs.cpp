// ZERO-OS — mix two 16-bit WAV files into one (equal gain, clamped).
// Used to combine separately rendered parts (one engine at a time) into a
// single demo groove. Usage: zero-mix-wav <in1.wav> <in2.wav> <out.wav>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct WavData {
    unsigned int sampleRate = 0;
    unsigned int channels = 0;
    unsigned int bits = 0;
    std::vector<int16_t> samples;
};

bool readWav(const std::string& path, WavData& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<char> d;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) d.insert(d.end(), buf, buf + n);
    std::fclose(f);
    if (d.size() < 44 || std::memcmp(d.data(), "RIFF", 4) != 0 ||
        std::memcmp(d.data() + 8, "WAVE", 4) != 0)
        return false;
    size_t pos = 12;
    const char* fmt = nullptr;
    uint32_t fmtSize = 0;
    const char* data = nullptr;
    uint32_t dataSize = 0;
    while (pos + 8 <= d.size()) {
        uint32_t sz;
        std::memcpy(&sz, d.data() + pos + 4, 4);
        if (!std::memcmp(d.data() + pos, "fmt ", 4)) {
            fmt = d.data() + pos + 8;
            fmtSize = sz;
        } else if (!std::memcmp(d.data() + pos, "data", 4)) {
            data = d.data() + pos + 8;
            dataSize = sz;
        }
        pos += 8 + sz + (sz & 1);
    }
    if (!fmt || !data || fmtSize < 16) return false;
    uint16_t audioFormat, channels, bits;
    uint32_t rate;
    std::memcpy(&audioFormat, fmt, 2);
    std::memcpy(&channels, fmt + 2, 2);
    std::memcpy(&rate, fmt + 4, 4);
    std::memcpy(&bits, fmt + 14, 2);
    if (audioFormat != 1 || bits != 16 || channels < 1) return false;
    out.sampleRate = rate;
    out.channels = channels;
    out.bits = bits;
    out.samples.assign(dataSize / 2, 0);
    std::memcpy(out.samples.data(), data, dataSize - (dataSize % 2));
    return true;
}

bool writeWav(const std::string& path, const WavData& w) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    uint32_t dataSize = static_cast<uint32_t>(w.samples.size() * 2);
    uint32_t riffSize = 36 + dataSize;
    uint16_t fmt = 1, ch = static_cast<uint16_t>(w.channels), bits = 16;
    uint32_t rate = w.sampleRate;
    uint32_t byteRate = rate * ch * 2;
    uint16_t blockAlign = ch * 2;
    std::fwrite("RIFF", 1, 4, f);
    std::fwrite(&riffSize, 4, 1, f);
    std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f);
    uint32_t fmtSize = 16;
    std::fwrite(&fmtSize, 4, 1, f);
    std::fwrite(&fmt, 2, 1, f);
    std::fwrite(&ch, 2, 1, f);
    std::fwrite(&rate, 4, 1, f);
    std::fwrite(&byteRate, 4, 1, f);
    std::fwrite(&blockAlign, 2, 1, f);
    std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f);
    std::fwrite(&dataSize, 4, 1, f);
    std::fwrite(w.samples.data(), 2, w.samples.size(), f);
    std::fclose(f);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr, "usage: zero-mix-wav <in1.wav> <in2.wav> <out.wav>\n");
        return 1;
    }
    WavData a, b;
    if (!readWav(argv[1], a) || !readWav(argv[2], b)) {
        std::fprintf(stderr, "cannot read input WAVs (need 16-bit PCM)\n");
        return 1;
    }
    if (a.sampleRate != b.sampleRate || a.channels != b.channels) {
        std::fprintf(stderr, "sample rate / channel mismatch\n");
        return 1;
    }
    WavData out;
    out.sampleRate = a.sampleRate;
    out.channels = a.channels;
    out.bits = 16;
    size_t n = std::max(a.samples.size(), b.samples.size());
    out.samples.resize(n);
    float peak = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        // 0.7 per input: two full-scale parts sum to <= 1.4 * 0.7 = 0.98,
        // below full scale without relying on the clamp.
        float s = 0.7f * ((i < a.samples.size() ? a.samples[i] : 0) / 32768.0f +
                          (i < b.samples.size() ? b.samples[i] : 0) / 32768.0f);
        s = std::clamp(s, -1.0f, 1.0f);
        peak = std::max(peak, std::fabs(s));
        out.samples[i] = static_cast<int16_t>(s * 32767.0f);
    }
    if (!writeWav(argv[3], out)) {
        std::fprintf(stderr, "cannot write %s\n", argv[3]);
        return 1;
    }
    std::printf("mixed %s + %s -> %s (%zu frames, peak %.4f)\n", argv[1], argv[2], argv[3],
                n / a.channels, peak);
    return 0;
}
