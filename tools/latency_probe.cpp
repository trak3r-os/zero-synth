// zero-latency-probe — MIDI -> sound latency and capture-side xruns at the ALSA Loopback capture
// end of a running zero-os-daemon. A bench tool: it needs a daemon whose PCM is one Loopback
// subdevice (see scripts/latency-bench.sh) and says nothing about USB, DACs or a real host.
//
//   zero-latency-probe --dest CLIENT:PORT [--cap hw:CARD=Loopback,DEV=1,SUBDEV=3] [--count 40]
//                      [--period 64] [--thresh 0.002] [--mode latency|chord] [--seconds 20] [--notes 8]
//
// latency: per trial send note-on (t0 = just before the sequencer call), read the capture in small
//          periods, onset = first frame with |sample| > thresh, latency = (time the period was
//          returned - frames after the onset in that period) - t0. Then note-off, wait for
//          silence, next trial. Resolution is one capture period.
// chord:   hold N notes for S seconds while counting capture xruns and the peak level (the
//          daemon's own xruns are in its "audio stopped" line, not here).
// The probe is an ordinary process: capture xruns it reports can be the probe's own scheduling.
#include <alsa/asoundlib.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <time.h>
#include <vector>

static double now() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static snd_seq_t* seq = nullptr;
static int myPort = 0, dstClient = 0, dstPort = 0;

static void sendNote(bool on, int note, int vel) {
    snd_seq_event_t ev;
    snd_seq_ev_clear(&ev);
    snd_seq_ev_set_source(&ev, myPort);
    snd_seq_ev_set_dest(&ev, dstClient, dstPort);
    snd_seq_ev_set_direct(&ev);
    if (on) snd_seq_ev_set_noteon(&ev, 0, note, vel);
    else snd_seq_ev_set_noteoff(&ev, 0, note, 0);
    snd_seq_event_output_direct(seq, &ev);
}

int main(int argc, char** argv) {
    std::string capDev = "hw:CARD=Loopback,DEV=1,SUBDEV=3", mode = "latency";
    int count = 40, notes = 8;
    snd_pcm_uframes_t period = 64;
    double thresh = 0.002, seconds = 20.0, warmup = 1.0;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--cap") capDev = next();
        else if (a == "--dest") { std::string d = next(); std::sscanf(d.c_str(), "%d:%d", &dstClient, &dstPort); }
        else if (a == "--count") count = std::atoi(next().c_str());
        else if (a == "--period") period = std::atoi(next().c_str());
        else if (a == "--thresh") thresh = std::atof(next().c_str());
        else if (a == "--mode") mode = next();
        else if (a == "--seconds") seconds = std::atof(next().c_str());
        else if (a == "--warmup") warmup = std::atof(next().c_str());
        else if (a == "--notes") notes = std::atoi(next().c_str());
    }
    if (dstClient == 0) {
        std::fprintf(stderr, "usage: %s --dest CLIENT:PORT [--cap PCM] [--mode latency|chord] ...\n"
                             "(CLIENT:PORT of the daemon: see `aconnect -l`)\n", argv[0]);
        return 2;
    }

    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_OUTPUT, 0) < 0) { std::fprintf(stderr, "seq open failed\n"); return 1; }
    snd_seq_set_client_name(seq, "latency-probe");
    myPort = snd_seq_create_simple_port(seq, "probe", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ, SND_SEQ_PORT_TYPE_MIDI_GENERIC);
    // Kernel rawmidi ports (the USB MIDI gadget seen from the host) only take events after a subscription.
    if (snd_seq_connect_to(seq, myPort, dstClient, dstPort) < 0) std::fprintf(stderr, "note: could not subscribe to %d:%d (sending unsubscribed)\n", dstClient, dstPort);

    snd_pcm_t* pcm = nullptr;
    if (snd_pcm_open(&pcm, capDev.c_str(), SND_PCM_STREAM_CAPTURE, 0) < 0) { std::fprintf(stderr, "pcm open %s failed\n", capDev.c_str()); return 1; }
    snd_pcm_hw_params_t* hw;
    snd_pcm_hw_params_alloca(&hw);
    snd_pcm_hw_params_any(pcm, hw);
    snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE);
    snd_pcm_hw_params_set_channels(pcm, hw, 2);
    unsigned rate = 44100;
    snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, nullptr);
    snd_pcm_uframes_t buf = period * 8;
    snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, nullptr);
    snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buf);
    if (snd_pcm_hw_params(pcm, hw) < 0) { std::fprintf(stderr, "hw_params failed\n"); return 1; }
    std::printf("capture %s rate=%u period=%lu buffer=%lu\n", capDev.c_str(), rate, (unsigned long)period, (unsigned long)buf);
    snd_pcm_start(pcm);

    std::vector<short> data(period * 2);
    long capXruns = 0;
    auto readChunk = [&](double& tRet) -> bool {
        snd_pcm_sframes_t n = snd_pcm_readi(pcm, data.data(), period);
        tRet = now();
        if (n == -EPIPE) { ++capXruns; snd_pcm_prepare(pcm); snd_pcm_start(pcm); return false; }
        return n == (snd_pcm_sframes_t)period;
    };
    auto onsetIn = [&](const std::vector<short>& d) -> int {
        for (size_t i = 0; i < d.size(); i += 2) {
            const double m = std::max(std::fabs(d[i]), std::fabs(d[i + 1])) / 32768.0;
            if (m > thresh) return (int)(i / 2);
        }
        return -1;
    };

    if (mode == "chord") {
        double tr, peak = 0;
        for (double t = now(); now() - t < warmup;) readChunk(tr); // see --warmup
        double t0 = now();
        for (int k = 0; k < notes; ++k) sendNote(true, 48 + 3 * k, 100);
        long chunks = 0;
        while (now() - t0 < seconds) {
            if (!readChunk(tr)) continue;
            ++chunks;
            for (short s : data) peak = std::max(peak, std::fabs(s) / 32768.0);
        }
        for (int k = 0; k < notes; ++k) sendNote(false, 48 + 3 * k, 0);
        std::printf("chord: %d notes for %.0f s, %ld chunks read, capture xruns=%ld, peak=%.3f\n", notes, seconds, chunks, capXruns, peak);
        return 0;
    }

    // latency mode
    std::vector<double> lat;
    int misses = 0;
    double tr;
    // settle: read silence first (--warmup S; a USB gadget needs the capture open before the synth starts)
    for (double t = now(); now() - t < warmup;) readChunk(tr);
    for (int trial = 0; trial < count; ++trial) {
        const int note = 60;
        const double t0 = now();
        sendNote(true, note, 100);
        bool got = false;
        while (now() - t0 < 1.0) {
            if (!readChunk(tr)) continue;
            int k = onsetIn(data);
            if (k >= 0) {
                lat.push_back((tr - (double)(period - k - 1) / rate - t0) * 1000.0);
                got = true;
                break;
            }
        }
        if (!got) ++misses;
        sendNote(false, note, 0);
        // wait for the release tail to fall silent (0.4 s of quiet), then a short gap
        double quietSince = now();
        const double tEnd = now() + 3.0;
        while (now() < tEnd) {
            if (!readChunk(tr)) continue;
            if (onsetIn(data) >= 0) quietSince = tr;
            if (tr - quietSince > 0.4) break;
        }
    }
    std::sort(lat.begin(), lat.end());
    if (lat.empty()) { std::printf("no onsets detected (%d misses)\n", misses); return 1; }
    auto pct = [&](double p) { return lat[std::min(lat.size() - 1, (size_t)(p * lat.size()))]; };
    std::printf("latency over %zu notes (misses=%d, capture xruns=%ld): min %.1f  median %.1f  p95 %.1f  max %.1f ms (period %lu = %.2f ms granularity)\n",
                lat.size(), misses, capXruns, lat.front(), pct(0.5), pct(0.95), lat.back(), (unsigned long)period, 1000.0 * period / rate);
    return 0;
}
