#include "ui/param_pages.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string_view>

namespace zero::ui {

// ---- values ---------------------------------------------------------------------

namespace {

std::string print(const char* format, double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), format, v);
    // "-0" and "-0.0" read as an error on a dial that is simply centred.
    if (buf[0] == '-' && std::strtod(buf, nullptr) == 0.0) return buf + 1;
    if (buf[0] == '+' && std::strtod(buf, nullptr) == 0.0) return buf + 1;
    return buf;
}

std::string upper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return s;
}

// Ranges like -24..24 or 0..127 without a fractional unit are whole numbers.
bool wholeRange(const ParameterDescriptor& d) {
    if (d.type == ParameterType::Stepped) return true;
    return d.type == ParameterType::Continuous && d.curve == ParameterCurve::Linear && d.max - d.min >= 10.0f &&
           d.min == std::floor(d.min) && d.max == std::floor(d.max) && d.unit != "Hz" && d.unit != "s" &&
           d.unit != "ms" && d.unit != "%" && d.unit != "dB" && d.unit != "ct";
}

} // namespace

ValueText formatValue(const ParameterDescriptor& d, float normalized) {
    const float real = mapNormalizedToReal(d, normalized);
    if (d.type == ParameterType::Enumerated) {
        const long i = std::lround(real - d.min);
        if (i >= 0 && static_cast<std::size_t>(i) < d.options.size()) return {upper(d.options[static_cast<std::size_t>(i)]), ""};
        return {print("%.0f", static_cast<double>(real)), ""};
    }
    if (d.type == ParameterType::Toggle) return {real - d.min >= 0.5f ? "ON" : "OFF", ""};
    const double v = static_cast<double>(real);
    const bool sign = d.min < 0.0f;
    if (d.unit == "Hz") {
        if (std::fabs(v) >= 9995.0) return {print("%.1f", v / 1000.0), "kHz"};
        if (std::fabs(v) >= 999.5) return {print("%.2f", v / 1000.0), "kHz"};
        if (std::fabs(v) >= 99.95) return {print("%.0f", v), "Hz"};
        return {print(std::fabs(v) >= 9.995 ? "%.1f" : "%.2f", v), "Hz"};
    }
    if (d.unit == "s" || d.unit == "ms") {
        const double ms = d.unit == "s" ? v * 1000.0 : v;
        if (std::fabs(ms) >= 9995.0) return {print("%.1f", ms / 1000.0), "s"};
        if (std::fabs(ms) >= 999.5) return {print("%.2f", ms / 1000.0), "s"};
        return {print(std::fabs(ms) >= 9.95 || ms == 0.0 ? "%.0f" : "%.1f", ms), "ms"};
    }
    if (d.unit == "%") return {print(sign ? "%+.0f" : "%.0f", v), "%"};
    if (d.unit == "ct" || d.unit == "cent" || d.unit == "cents") {
        const char* f = d.max - d.min >= 100.0f ? (sign ? "%+.0f" : "%.0f") : (sign ? "%+.1f" : "%.1f");
        return {print(f, v), "ct"};
    }
    if (d.unit.empty() && !wholeRange(d)) {
        // Amounts: 0..1 as 0..100, -1..1 as -100..+100. Anything else as it is.
        if (d.min == 0.0f && d.max > 0.0f && d.max <= 1.0f) return {print("%.0f", v * 100.0), "%"};
        if (d.min == -1.0f && d.max == 1.0f) return {print("%+.0f", v * 100.0), "%"};
        return {print(sign ? "%+.2f" : "%.2f", v), ""};
    }
    if (wholeRange(d)) return {print(sign ? "%+.0f" : "%.0f", v), d.unit};
    if (d.unit == "st" || d.unit == "dB") return {print(sign ? "%+.1f" : "%.1f", v), d.unit};
    return {print(sign ? "%+.2f" : "%.2f", v), d.unit};
}

int discreteSteps(const ParameterDescriptor& d) {
    switch (d.type) {
    case ParameterType::Enumerated: return static_cast<int>(d.options.size());
    case ParameterType::Toggle: return 2;
    case ParameterType::Stepped: return static_cast<int>(std::lround(d.max - d.min)) + 1;
    case ParameterType::Continuous: return wholeRange(d) ? static_cast<int>(std::lround(d.max - d.min)) + 1 : 0;
    }
    return 0;
}

bool isBipolar(const ParameterDescriptor& d) {
    return d.type != ParameterType::Enumerated && d.type != ParameterType::Toggle && d.min < 0.0f && d.max > 0.0f &&
           std::fabs(d.min + d.max) <= 0.01f * (d.max - d.min);
}

float stepValue(const ParameterDescriptor& d, float normalized, int detents, float speed) {
    const int steps = discreteSteps(d);
    if (steps > 1) {
        // Lists move one entry per detent; long number ranges follow the knob speed.
        int stride = 1;
        if (steps > 24) stride = std::max(1, static_cast<int>(std::lround(speed * static_cast<float>(steps) / 200.0f)));
        const float last = static_cast<float>(steps - 1);
        const float at = std::round(std::clamp(normalized, 0.0f, 1.0f) * last);
        return std::clamp(at + static_cast<float>(detents * stride), 0.0f, last) / last;
    }
    if (steps == 1) return normalized;
    return std::clamp(normalized + static_cast<float>(detents) * kFineStep * std::max(1.0f, speed), 0.0f, 1.0f);
}

float KnobSpeed::detent(int direction, std::uint64_t nowMs) {
    // A leaky counter: each detent adds one, 90 ms halve it. It settles at
    // 1.1 / 1.9 / 3.1 / 4.4 for 3 / 10 / 20 / 30 detents per second.
    if (direction != lastDirection_ || nowMs < lastMs_) level_ = 0.0f;
    else level_ *= std::exp2(-static_cast<float>(std::min<std::uint64_t>(nowMs - lastMs_, 2000)) / 90.0f);
    level_ += 1.0f;
    lastDirection_ = direction;
    lastMs_ = nowMs;
    // Single clicks move 0.5 %, a relaxed turn (10/s) about 2 % per detent, a
    // flick 5 %: the whole range is half a turn away, or 200 careful clicks.
    return std::clamp(1.0f + 4.0f * (level_ - 1.15f), 1.0f, kMax);
}

// ---- names and pages ----------------------------------------------------------------

namespace {

// Calls visit(word) for every word in capitals; drawing code uses it, so it allocates nothing.
template <typename Visit>
void eachWord(std::string_view name, Visit visit) {
    char word[32];
    std::size_t n = 0;
    auto flush = [&] { if (n > 0) visit(std::string_view(word, n)); n = 0; };
    for (char c : name) {
        if (c == ' ' || c == '_' || c == '-' || c == '.') flush();
        else if (n < sizeof(word)) word[n++] = c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
    }
    flush();
}

std::vector<std::string> words(const std::string& name) {
    std::vector<std::string> w;
    eachWord(name, [&](std::string_view s) { w.emplace_back(s); });
    return w;
}

bool anyOf(const std::string& w, std::initializer_list<const char*> list) {
    for (const char* s : list)
        if (w == s) return true;
    return false;
}

bool hasWord(const std::vector<std::string>& w, std::initializer_list<const char*> list) {
    return std::any_of(w.begin(), w.end(), [&](const std::string& s) { return anyOf(s, list); });
}

bool hasOption(const ParameterDescriptor& d, std::initializer_list<const char*> list) {
    for (const std::string& o : d.options)
        for (const std::string& w : words(o))
            if (anyOf(w, list)) return true;
    return false;
}

bool filterOptions(const ParameterDescriptor& d) {
    return hasOption(d, {"LP", "HP", "BP", "LP12", "LP24", "HP12", "HP24", "BP12", "BP24", "LOWPASS", "LADDER", "LP2",
                         "LP4", "NOTCH", "LOW", "BAND"});
}

bool slopeOptions(const ParameterDescriptor& d) {
    if (d.options.empty()) return false;
    return std::all_of(d.options.begin(), d.options.end(), [](const std::string& o) {
        const auto w = words(o);
        return w.size() == 2 && w[1] == "DB";
    });
}

ParamRole roleOf(const ParameterDescriptor& d) {
    auto w = words(d.name);
    // "ATTACK 1", "ATT OP2", "RESO 2": the number says which one, not what.
    while (w.size() > 1 && (w.back().size() == 1 || (w.back().size() == 3 && w.back().compare(0, 2, "OP") == 0)) &&
           w.back().back() >= '1' && w.back().back() <= '9')
        w.pop_back();
    const std::string last = w.empty() ? std::string() : w.back();
    if (d.type == ParameterType::Enumerated) {
        if (slopeOptions(d)) return ParamRole::FilterSlope;
        if (filterOptions(d)) return ParamRole::FilterType;
        if (hasWord(w, {"ALGORITHM", "ALGO", "TOPOLOGY"})) return ParamRole::Algorithm;
        if (hasWord(w, {"WAVE", "WAVE1", "WAVE2", "SHAPE", "WAVEFORM", "WAVE3"})) {
            for (const std::string& o : d.options)
                if (waveShapeOf(o) != WaveShape::Unknown) return ParamRole::Waveform;
        }
        return ParamRole::None;
    }
    if (d.type == ParameterType::Toggle) return ParamRole::None;
    if (d.unit == "x") return ParamRole::None; // a multiplier of other times, not a stage
    if (anyOf(last, {"ATTACK", "ATK", "ATT", "A", "RISE"})) return ParamRole::Attack;
    if (anyOf(last, {"HOLD", "HLD"})) return ParamRole::Hold;
    if (anyOf(last, {"DECAY", "DEC", "DCY", "D", "FALL"})) return ParamRole::Decay;
    if (anyOf(last, {"SUSTAIN", "SUS", "S"})) return ParamRole::Sustain;
    if (anyOf(last, {"RELEASE", "REL", "R"})) return ParamRole::Release;
    const bool highPass = hasWord(w, {"HP", "HPF"});
    if (highPass && d.unit == "Hz") return ParamRole::HpCutoff;
    if (highPass && hasWord(w, {"RESON", "RES", "RESO", "RESONANCE"})) return ParamRole::HpResonance;
    if (hasWord(w, {"CUT", "CUTOFF"}) && hasWord(w, {"OFS", "OFFSET"}) && d.unit == "st") return ParamRole::CutoffOffset;
    if (anyOf(last, {"CUTOFF", "CUT"}) || (anyOf(last, {"FREQ"}) && !hasWord(w, {"LFO", "MOD", "HAT"})))
        return ParamRole::Cutoff;
    if (hasWord(w, {"RESON", "RES", "RESO", "RESONANCE", "EMPHASIS", "PEAK"})) return ParamRole::Resonance;
    if (hasWord(w, {"PW", "WIDTH", "DUTY"})) return ParamRole::PulseWidth;
    if (hasWord(w, {"RATE", "SPEED"})) return ParamRole::Rate;
    return ParamRole::None;
}

// Page for a parameter whose engine does not name one. "OP 3" keeps operators together.
std::string fallbackGroup(const ParameterDescriptor& d) {
    const auto w = words(d.name);
    if (d.id >= 21 && d.id <= 24) return "MACRO";
    if (w.size() == 1 && w[0].size() == 6 && w[0].compare(0, 5, "MACRO") == 0) return "MACRO";
    for (const std::string& s : w)
        if (s.size() == 3 && s.compare(0, 2, "OP") == 0 && s[2] >= '1' && s[2] <= '9') return std::string("OP ") + s[2];
    if (hasWord(w, {"LFO", "VIB", "VIBRATO"})) return "LFO";
    const ParamRole r = roleOf(d);
    if (isEnvelopeRole(r)) return "ENV";
    if (isFilterRole(r) || hasWord(w, {"FILT", "FILTER", "KTRACK", "KTR", "DRIVE", "DRV", "BRIGHT", "TRK"})) return "FILTER";
    if (hasWord(w, {"VOLUME", "PAN", "GLIDE", "TRANSPOSE", "ACCENT"})) return "VOICE";
    return "TONE";
}

int fallbackOrder(const std::string& group) {
    static const char* const kOrder[] = {"TONE", "OP 1", "OP 2", "OP 3", "OP 4", "OP 5", "OP 6",
                                         "FILTER", "ENV", "LFO", "VOICE", "MACRO"};
    for (int i = 0; i < 12; ++i)
        if (group == kOrder[i]) return i;
    return 12;
}

// ---- labels ---------------------------------------------------------------------------

std::string joined(const std::vector<std::string>& w, std::size_t first, std::size_t last) {
    std::string out;
    for (std::size_t i = first; i < last; ++i) out += (out.empty() ? "" : " ") + w[i];
    return out;
}

// What stands before the first separator of a name: "K TUNE" -> "K",
// "CYC>WAVE" -> "CYC>", "F.DECAY" -> "F".
std::string prefixOf(const std::string& name) {
    const std::size_t at = name.find_first_of(" .>_");
    if (at == std::string::npos || at == 0 || at + 1 >= name.size()) return "";
    return name.substr(0, name[at] == '>' ? at + 1 : at);
}

// Drops from every name what the page title already says: "OP 6" + "OP6
// ATTACK" -> "ATTACK", "LFO 1" + "L1 RATE" -> "RATE", "OSC 2" + "SEMI 2" ->
// "SEMI", "CYCLE TO" + "CYC>WAVE" -> "WAVE", "KICK" + "K TUNE" -> "TUNE".
// Never leaves an empty or an ambiguous name.
std::vector<std::string> labelsFor(const std::string& title, const std::vector<std::string>& names) {
    const auto t = words(title);
    std::string packed;
    for (const std::string& s : t) packed += s;
    std::vector<std::string> says; // words that only repeat the title
    if (!t.empty()) says.push_back(t.front());
    says.push_back(packed);
    if (t.size() == 2 && t[1].size() == 1) {
        says.push_back(t[1]);                              // "2 WAVE", "WAVE 2", "A WAVE"
        says.push_back(t[0].substr(0, 1) + t[1]);          // "L1 RATE", "O2 SEMI"
    }
    if (t.size() == 2 && t[0] == "OP") says.push_back(packed);

    std::vector<std::string> out;
    std::string common = names.empty() ? std::string() : prefixOf(upper(names.front()));
    for (const std::string& n : names)
        if (prefixOf(upper(n)) != common) common.clear();
    // A one-letter prefix that is the title's initial: the section's own mark.
    const std::string initial = title.empty() ? std::string() : upper(title).substr(0, 1);
    for (const std::string& raw : names) {
        const std::string name = upper(raw);
        if (!common.empty() && names.size() > 1) {
            std::string rest = name.substr(common.size());
            while (!rest.empty() && (rest[0] == ' ' || rest[0] == '.' || rest[0] == '_')) rest.erase(0, 1);
            if (!rest.empty()) { out.push_back(rest); continue; }
        }
        const auto w = words(raw);
        std::size_t first = 0, last = w.size();
        auto redundant = [&](const std::string& s) { return std::find(says.begin(), says.end(), s) != says.end(); };
        if (w.size() > 1 && (redundant(w.front()) || w.front() == initial)) first = 1;
        else if (w.size() > 1 && redundant(w.back())) last = w.size() - 1;
        const std::string rest = first == 0 && last == w.size() ? name : joined(w, first, last);
        const bool number = std::all_of(rest.begin(), rest.end(), [](char c) { return c >= '0' && c <= '9'; });
        out.push_back(number ? name : rest); // "OSC 2" on the page OSC 2 is not a parameter called "2"
    }
    for (std::size_t i = 0; i < out.size(); ++i)
        for (std::size_t k = 0; k < out.size(); ++k)
            if (k != i && out[k] == out[i]) out[i] = upper(names[i]);
    return out;
}

std::string shortNameFor(const std::string& label) {
    static const struct { const char* word; const char* brief; } kBrief[] = {
        {"ATTACK", "ATK"}, {"DECAY", "DEC"}, {"SUSTAIN", "SUS"}, {"RELEASE", "REL"}, {"CUTOFF", "CUT"},
        {"RESONANCE", "RES"}, {"DRIVE", "DRV"}, {"VOLUME", "VOL"}, {"CHORUS", "CHO"}, {"PHASER", "PHA"},
        {"DETUNE", "DTN"}, {"LEVEL", "LVL"}, {"FEEDBACK", "FBK"}, {"FDBK", "FBK"}, {"SPREAD", "SPR"},
        {"BRIGHT", "BRT"}, {"TRANSPOSE", "TRN"}, {"GLIDE", "GLD"}, {"DEPTH", "DPT"}, {"KTRACK", "KTR"},
        {"SHAPE", "SHP"}, {"WAVE", "WAV"}, {"RATE", "RTE"}, {"DELAY", "DLY"}, {"REVERB", "REV"},
        {"ALGORITHM", "ALG"}, {"TOPOLOGY", "ALG"}, {"VELOCITY", "VEL"}, {"VIBRATO", "VIB"}, {"OCTAVE", "OCT"},
        {"RATIO", "RAT"}, {"RANGE", "RNG"}, {"TUNE", "TUN"}, {"MODE", "MOD"}, {"ACCENT", "ACC"}, {"NOISE", "NOI"},
    };
    auto brief = [](const std::string& s) {
        for (const auto& b : kBrief)
            if (s == b.word) return std::string(b.brief);
        return s;
    };
    const std::size_t slash = label.find('/');
    if (slash != std::string::npos && slash >= 2) return shortNameFor(label.substr(0, slash)); // "PW/SYNC" -> "PW"
    // "L1>PITCH" -> "PIT": the page is about L1 already. A longer source says more
    // than the target ("VEL>FILT" -> "VEL").
    const std::size_t arrow = label.find('>');
    if (arrow <= 2 && arrow + 1 < label.size()) return shortNameFor(label.substr(arrow + 1));
    const auto w = words(label);
    if (w.empty()) return "";
    if (w.size() == 1) {
        const std::string s = brief(w[0]);
        const char last = s.back(); // WAVE2 -> WA2
        if (s.size() > 3 && last >= '0' && last <= '9') return s.substr(0, 2) + last;
        return s.substr(0, 3);
    }
    // "ATT OP2" -> "AT2", "TYPE 1" -> "TY1".
    const char digit = w[1].back();
    if (digit >= '0' && digit <= '9' && w[1].size() <= 3) return brief(w[0]).substr(0, 2) + digit;
    // Two words: initial of the first, start of the second ("DLY TIME" -> "DTI").
    return w[0].substr(0, 1) + brief(w[1]).substr(0, 2);
}

void makeShortNamesDistinct(std::vector<ParamSlot>& slots) {
    for (std::size_t i = 1; i < slots.size(); ++i)
        for (std::size_t k = 0; k < i; ++k)
            if (slots[k].shortName == slots[i].shortName && !slots[i].label.empty()) {
                slots[i].shortName = slots[i].shortName.substr(0, 2) + slots[i].label.back();
                break;
            }
}

// ---- graphics of a page -----------------------------------------------------------------

// A role that comes back starts the next envelope or filter of the group.
void numberSets(std::vector<ParamSlot>& slots) {
    for (const bool envelopes : {true, false}) {
        std::vector<ParamRole> seen;
        std::uint8_t set = 0;
        for (ParamSlot& s : slots) {
            if (envelopes ? !isEnvelopeRole(s.role) : !isFilterRole(s.role)) continue;
            if (std::find(seen.begin(), seen.end(), s.role) != seen.end()) { ++set; seen.clear(); }
            seen.push_back(s.role);
            s.set = set;
        }
    }
    // Of everything else only the first one on a page is drawn.
    std::vector<ParamRole> seen;
    for (ParamSlot& s : slots) {
        if (s.role == ParamRole::None || isEnvelopeRole(s.role) || isFilterRole(s.role)) continue;
        if (std::find(seen.begin(), seen.end(), s.role) != seen.end()) s.role = ParamRole::None;
        else seen.push_back(s.role);
    }
}

void chooseGraph(ParamPage& page) {
    auto here = [&](ParamRole r) {
        return std::any_of(page.slots.begin(), page.slots.end(), [&](const ParamSlot& s) { return s.role == r; });
    };
    if (page.title == "MACRO" || page.title == "FX") page.graph = PageGraph::Dials; // unrelated controls
    else if (here(ParamRole::Algorithm)) page.graph = PageGraph::Algorithm;
    else if (here(ParamRole::Cutoff) &&
             (here(ParamRole::Resonance) || here(ParamRole::FilterType) || here(ParamRole::FilterSlope)))
        page.graph = PageGraph::Filter;
    else if (here(ParamRole::Attack) && (here(ParamRole::Decay) || here(ParamRole::Release))) page.graph = PageGraph::Envelope;
    else if (here(ParamRole::Decay) && (here(ParamRole::Sustain) || here(ParamRole::Release))) page.graph = PageGraph::Envelope;
    else if (here(ParamRole::Waveform) && (page.slots[0].role == ParamRole::Waveform || here(ParamRole::Rate) ||
                                           (page.slots.size() > 1 && page.slots[1].role == ParamRole::Waveform)))
        page.graph = PageGraph::Wave; // further back it is a detail, as the sub oscillator of a mixer
    else page.graph = PageGraph::Dials;
}

// Where to turn the page in a long group: pages of similar size, never inside
// an envelope and only reluctantly inside a filter. Returns the page starts.
std::vector<std::size_t> pageStarts(const std::vector<ParamSlot>& slots) {
    const std::size_t n = slots.size();
    std::vector<int> cost(n + 1, 1 << 20);
    std::vector<std::size_t> from(n + 1, 0);
    cost[0] = 0;
    for (std::size_t end = 1; end <= n; ++end)
        for (std::size_t size = 1; size <= std::min<std::size_t>(kMaxSlotsPerPage, end); ++size) {
            const std::size_t begin = end - size;
            int c = cost[begin] + 12 + (size == 1 ? 12 : size == 2 ? 3 : size == 6 ? 1 : 0);
            if (begin > 0) {
                const ParamSlot &a = slots[begin - 1], &b = slots[begin];
                if (isEnvelopeRole(a.role) && isEnvelopeRole(b.role) && a.set == b.set) c += 40;
                if (isFilterRole(a.role) && isFilterRole(b.role)) c += a.set == b.set ? 14 : 4;
            }
            if (c < cost[end]) { cost[end] = c; from[end] = begin; }
        }
    std::vector<std::size_t> starts;
    for (std::size_t end = n; end > 0; end = from[end]) starts.insert(starts.begin(), from[end]);
    return starts;
}

} // namespace

std::vector<ParamPage> buildParamPages(const std::vector<ParameterDescriptor>& descriptors) {
    struct Group { std::string title; bool named; std::vector<unsigned> members; };
    std::vector<Group> groups;
    auto groupFor = [&](const std::string& title, bool named) -> Group& {
        for (Group& g : groups)
            if (g.title == title) return g;
        groups.push_back(Group{title, named, {}});
        return groups.back();
    };
    for (unsigned i = 0; i < descriptors.size(); ++i) {
        const ParameterDescriptor& d = descriptors[i];
        const bool named = !d.group.empty();
        groupFor(named ? upper(d.group) : fallbackGroup(d), named).members.push_back(i);
    }
    // A page with a single guessed parameter is not worth a turn of the knob.
    for (std::size_t g = 0; g < groups.size();) {
        Group& small = groups[g];
        if (!small.named && small.members.size() == 1 && small.title != "MACRO" && small.title != "TONE") {
            const unsigned member = small.members.front();
            groups.erase(groups.begin() + static_cast<std::ptrdiff_t>(g));
            Group& tone = groupFor("TONE", false);
            tone.members.insert(std::upper_bound(tone.members.begin(), tone.members.end(), member), member);
            continue;
        }
        ++g;
    }
    auto rank = [](const Group& g) {
        if (g.title == "FX") return 1000;
        if (g.title == "MACRO") return 999;
        return g.named ? 0 : 1 + fallbackOrder(g.title);
    };
    std::stable_sort(groups.begin(), groups.end(), [&](const Group& a, const Group& b) { return rank(a) < rank(b); });

    // An engine may leave the release of its only envelope to a macro. The
    // envelope is not complete without it, so it is shown in both places.
    int macroRelease = -1, releases = 0;
    for (unsigned i = 0; i < descriptors.size(); ++i)
        if (roleOf(descriptors[i]) == ParamRole::Release) { macroRelease = static_cast<int>(i); ++releases; }
    if (releases == 1 && descriptors[static_cast<unsigned>(macroRelease)].id >= 21 &&
        descriptors[static_cast<unsigned>(macroRelease)].id <= 24) {
        std::vector<Group*> envelopes;
        for (Group& g : groups) {
            bool attack = false, decay = false;
            for (unsigned m : g.members) {
                attack = attack || roleOf(descriptors[m]) == ParamRole::Attack;
                decay = decay || roleOf(descriptors[m]) == ParamRole::Decay;
            }
            if (attack && decay && g.title != "MACRO") envelopes.push_back(&g);
        }
        if (envelopes.size() == 1) {
            auto& members = envelopes.front()->members;
            std::size_t at = members.size();
            for (std::size_t k = 0; k < members.size(); ++k)
                if (isEnvelopeRole(roleOf(descriptors[members[k]]))) at = k + 1;
            members.insert(members.begin() + static_cast<std::ptrdiff_t>(at), static_cast<unsigned>(macroRelease));
        }
    }

    std::vector<ParamPage> pages;
    for (const Group& g : groups) {
        std::vector<std::string> names;
        for (unsigned m : g.members) names.push_back(descriptors[m].name);
        // A guessed "TONE" page says nothing about its members, so their names stay whole.
        const bool strip = g.named || g.title.compare(0, 3, "OP ") == 0 || g.title == "LFO";
        if (strip) names = labelsFor(g.title, names);
        std::vector<ParamSlot> all;
        for (std::size_t k = 0; k < g.members.size(); ++k) {
            ParamSlot s;
            s.index = g.members[k];
            s.label = upper(names[k]);
            s.shortName = shortNameFor(s.label);
            s.role = roleOf(descriptors[s.index]);
            all.push_back(std::move(s));
        }
        numberSets(all);
        std::vector<ParamSlot> related;
        for (const ParamSlot& s : all)
            if (s.role != ParamRole::None) related.push_back(s);
        std::vector<std::size_t> starts = pageStarts(all);
        for (std::size_t part = 0; part < starts.size(); ++part) {
            ParamPage page;
            page.title = g.title;
            if (starts.size() > 1) { // "FX 1", "FX 2", but "OSC 2A", "OSC 2B"
                const bool numbered = !g.title.empty() && g.title.back() >= '0' && g.title.back() <= '9';
                page.title += numbered ? std::string(1, static_cast<char>('A' + part)) : " " + std::to_string(part + 1);
            }
            const std::size_t end = part + 1 < starts.size() ? starts[part + 1] : all.size();
            page.slots.assign(all.begin() + static_cast<std::ptrdiff_t>(starts[part]),
                              all.begin() + static_cast<std::ptrdiff_t>(end));
            page.related = related;
            makeShortNamesDistinct(page.slots);
            chooseGraph(page);
            pages.push_back(std::move(page));
        }
    }
    return pages;
}

// ---- graphics -------------------------------------------------------------------------

namespace {
WaveShape shapeOfWord(std::string_view s) {
    auto starts = [&](std::string_view p) { return s.substr(0, p.size()) == p; };
    if (starts("SIN") || s == "DSIN") return WaveShape::Sine;
    if (starts("TRI") || s == "RTRI") return WaveShape::Triangle;
    if (starts("SAW") || starts("SUPERSAW") || starts("RAMP") || s == "RSAW" || s == "SYNC") return WaveShape::Saw;
    if (starts("SQ") || starts("PUL") || starts("PLS") || starts("PWM") || starts("REC")) return WaveShape::Square;
    if (starts("NOI") || starts("NOISE")) return WaveShape::Noise;
    if (starts("S+H") || starts("S&H") || starts("SH") || starts("RND") || starts("RAND") || starts("SMPL"))
        return WaveShape::SampleHold;
    return WaveShape::Unknown;
}
} // namespace

WaveShape waveShapeOf(const std::string& label) {
    WaveShape shape = WaveShape::Unknown;
    bool first = true;
    eachWord(label, [&](std::string_view s) {
        if (first) shape = shapeOfWord(s);
        first = false;
    });
    return shape;
}

float waveShapeAt(WaveShape shape, float phase, float width) {
    phase -= std::floor(phase);
    auto hash = [](unsigned n) { // fixed pseudo-random sequence, so the picture holds still
        n = (n ^ 61u) ^ (n >> 16);
        n *= 9u;
        n ^= n >> 4;
        n *= 0x27d4eb2du;
        n ^= n >> 15;
        return static_cast<float>(n & 0xFFFFu) / 32767.5f - 1.0f;
    };
    switch (shape) {
    case WaveShape::Sine: return std::sin(phase * 6.2831853f);
    case WaveShape::Triangle: return phase < 0.25f ? phase * 4.0f : phase < 0.75f ? 2.0f - phase * 4.0f : phase * 4.0f - 4.0f;
    case WaveShape::Saw: return phase * 2.0f - 1.0f;
    case WaveShape::Square: return phase < std::clamp(width, 0.04f, 0.96f) ? 1.0f : -1.0f;
    case WaveShape::Noise: return hash(static_cast<unsigned>(phase * 48.0f) + 7u);
    case WaveShape::SampleHold: return hash(static_cast<unsigned>(phase * 5.0f) + 3u);
    case WaveShape::Unknown: break;
    }
    return 0.0f;
}

float stageLength(const ParameterDescriptor& d, float normalized) {
    const float n = std::clamp(normalized, 0.0f, 1.0f);
    const bool time = d.unit == "s" || d.unit == "ms";
    if (!time) return d.unit.empty() && d.max >= 90.0f ? 1.0f - n : n;
    // Half a millisecond is the shortest stage worth telling apart.
    const float unit = d.unit == "s" ? 1000.0f : 1.0f;
    const float lo = std::max(0.5f, d.min * unit), hi = std::max(lo * 1.01f, d.max * unit);
    const float ms = std::clamp(mapNormalizedToReal(d, n) * unit, lo, hi);
    return std::log(ms / lo) / std::log(hi / lo);
}

FilterShape filterShapeOf(const std::string& label, FilterShape fallback) {
    FilterShape f = fallback;
    int number = 0;
    bool known = false;
    eachWord(label, [&](std::string_view w) {
        if (w.compare(0, 2, "HP") == 0 || w.compare(0, 4, "HIGH") == 0) { f.kind = FilterKind::HighPass; known = true; }
        else if (w.compare(0, 2, "BP") == 0 || w.compare(0, 4, "BAND") == 0) { f.kind = FilterKind::BandPass; known = true; }
        else if (w.compare(0, 3, "NOT") == 0 || w == "BR" || w == "NT") { f.kind = FilterKind::Notch; known = true; }
        else if (w.compare(0, 2, "LP") == 0 || w.compare(0, 3, "LOW") == 0) { f.kind = FilterKind::LowPass; known = true; }
        else if (w == "LADDER" || w == "ACID" || w == "DIODE") { f = {FilterKind::LowPass, 4}; known = true; }
        for (char c : w)
            if (c >= '0' && c <= '9') number = number * 10 + (c - '0');
    });
    if (known && f.kind != FilterKind::LowPass) f.poles = 2;
    if (number == 6 || number == 12 || number == 18 || number == 24) f.poles = number / 6;
    else if (number == 1 || number == 2 || number == 4) f.poles = number;
    return f;
}

float filterResponseDb(FilterShape shape, float freqHz, float cutoffHz, float resonance) {
    // A state-variable pair with the resonance, plus damped real poles. The
    // peak is drawn 0 dB (off) to about 18 dB high (full), roughly evenly
    // spread over the knob so that every setting can be told apart.
    const float r = std::clamp(resonance, 0.0f, 1.0f);
    const float k = 1.41f * std::exp2(-3.6f * r);
    const float w = freqHz / std::max(1.0f, cutoffHz), w2 = w * w;
    const float low = 1.0f / (1.0f + w2), high = w2 * low; // one real pole, as power
    if (shape.poles <= 1 && shape.kind != FilterKind::BandPass && shape.kind != FilterKind::Notch)
        return 10.0f * std::log10(std::max(1.0e-8f, shape.kind == FilterKind::HighPass ? high : low));
    const float den = std::max(1.0e-8f, (1.0f - w2) * (1.0f - w2) + k * k * w2);
    float power = 0.0f;
    switch (shape.kind) {
    case FilterKind::LowPass:
        power = 1.0f / den;
        for (int i = 2; i < shape.poles; ++i) power /= 1.0f + 0.5f * w2;
        break;
    case FilterKind::HighPass:
        power = w2 * w2 / den;
        for (int i = 2; i < shape.poles; ++i) power *= w2 / (w2 + 0.5f);
        break;
    case FilterKind::BandPass: {
        // Unity at the centre, with a gain of its own so that resonance shows.
        const float q = k * k * w2 / den;
        power = (shape.poles > 2 ? q * q : q) * (1.0f + 6.0f * r * r);
        break;
    }
    case FilterKind::Notch: power = (1.0f - w2) * (1.0f - w2) / den; break;
    }
    return 10.0f * std::log10(std::max(1.0e-8f, power));
}

float cutoffAxisHz(const ParameterDescriptor& d, float x) {
    if (d.unit != "Hz" || d.max <= d.min) return 20.0f * std::exp2(9.8f * x);
    if (d.curve == ParameterCurve::Exponential && d.min > 0.0f) return d.min * std::pow(d.max / d.min, x);
    return std::max(1.0f, d.min + x * (d.max - d.min));
}

} // namespace zero::ui
