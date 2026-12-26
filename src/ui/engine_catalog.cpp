#include "ui/engine_catalog.h"

#include <algorithm>

namespace zero::ui {

namespace {
int familyOrder(EngineCategory c) {
    switch (c) {
    case EngineCategory::VirtualAnalog: return 0;
    case EngineCategory::FM: return 1;
    case EngineCategory::Wavetable: return 2;
    case EngineCategory::Other: return 3;
    case EngineCategory::Physical: return 4;
    case EngineCategory::Sampler: return 5;
    case EngineCategory::Chiptune: return 6;
    case EngineCategory::Drums: return 7;
    case EngineCategory::Oscillator: return 8;
    case EngineCategory::Simulation: return 9;
    }
    return 10;
}

// For engines whose EngineInfo has no tagline. Must fit the 128 px text line.
struct Tagline { const char* id; const char* text; };
constexpr Tagline kTaglines[] = {
    {"sine", "Plain sine, for tests"},
    {"westcoast", "Folds, plucks, bongos"},
    {"fm", "4 operators, 3 shapes"},
    {"fm6", "6 operators, 32 maps"},
    {"digital", "Formants, wavetables"},
    {"gfunk", "Gliding mono leads"},
    {"chorus_poly", "Warm chorused pads"},
    {"ladder_mono", "Fat basses and leads"},
    {"layered_pcm", "Two layered tones"},
    {"padsynth", "Wide spectral pads"},
    {"analog", "Two osc, sync and sub"},
    {"phase", "Phase distortion"},
    {"lofi", "Chip pulses, 4-bit RAM"},
    {"trio", "Three osc, ring, sync"},
    {"noise", "From sea wind to LFSR"},
    {"wheel", "Tonewheel organ"},
    {"physical", "Bars, skins, strings"},
    {"plaits", "Strings, modal, grains"},
    {"drum", "Kick, snare and hat"},
};
} // namespace

const char* familyName(EngineCategory c) {
    switch (c) {
    case EngineCategory::VirtualAnalog: return "VIRTUAL ANALOG";
    case EngineCategory::FM: return "FM";
    case EngineCategory::Wavetable: return "WAVETABLE";
    case EngineCategory::Other: return "HYBRID";
    case EngineCategory::Physical: return "PHYSICAL MODEL";
    case EngineCategory::Sampler: return "SAMPLER";
    case EngineCategory::Chiptune: return "CHIPTUNE";
    case EngineCategory::Drums: return "DRUMS";
    case EngineCategory::Oscillator: return "OSCILLATOR";
    case EngineCategory::Simulation: return "SIMULATORS";
    }
    return "ENGINE";
}

Icon familyIcon(EngineCategory c) {
    switch (c) {
    case EngineCategory::VirtualAnalog: return Icon::Analog;
    case EngineCategory::FM: return Icon::Fm;
    case EngineCategory::Wavetable: return Icon::Wavetable;
    case EngineCategory::Other: return Icon::Hybrid;
    case EngineCategory::Physical: return Icon::Physical;
    case EngineCategory::Sampler: return Icon::Sampler;
    case EngineCategory::Chiptune: return Icon::Chip;
    case EngineCategory::Drums: return Icon::Drums;
    case EngineCategory::Oscillator: return Icon::Oscillator;
    case EngineCategory::Simulation: return Icon::Simulation;
    }
    return Icon::Hybrid;
}

std::vector<EngineCard> buildEngineCatalog(const EngineRegistry& registry) {
    std::vector<EngineCard> cards;
    for (const std::string& id : registry.engineIds()) {
        EngineCard card;
        card.id = id;
        card.name = id;
        if (const auto engine = registry.create(id)) {
            card.name = engine->info().name;
            card.tagline = engine->info().tagline;
            card.category = engine->info().category;
            card.voices = engine->info().maxVoices;
        }
        if (card.tagline.empty())
            for (const Tagline& t : kTaglines)
                if (id == t.id) card.tagline = t.text;
        if (card.tagline.empty())
            card.tagline = card.voices > 1 ? std::to_string(card.voices) + " voices" : std::string("Monophonic");
        cards.push_back(std::move(card));
    }
    std::stable_sort(cards.begin(), cards.end(), [](const EngineCard& a, const EngineCard& b) {
        return familyOrder(a.category) < familyOrder(b.category);
    });
    return cards;
}

} // namespace zero::ui
