#include "core/engine_registry.h"

#include "engines/sine_engine.h"
#include "engines/westcoast_engine.h"
#include "engines/fm_engine.h"
#include "engines/digital_engine.h"
#include "engines/gfunk_engine.h"
#include "engines/chorus_poly_engine.h"
#include "engines/ladder_mono_engine.h"
#include "engines/layered_pcm_engine.h"
#include "engines/padsynth_engine.h"
#include "engines/felucca/felucca_port_engine.h"
#include "engines/felucca/felucca_bridge.h"
#include "engines/fm6_engine.h"
#include "engines/physical_engine.h"
#include "engines/plaits_engine.h"
#include "engines/drum_engine.h"

namespace zero {

EngineRegistry& EngineRegistry::instance() {
    static EngineRegistry reg;
    return reg;
}

void EngineRegistry::registerEngine(const std::string& id, EngineFactory factory) {
    for (const auto& e : entries_)
        if (e.id == id) return; // first registration wins
    entries_.push_back({id, std::move(factory)});
}

bool EngineRegistry::has(const std::string& id) const {
    for (const auto& e : entries_)
        if (e.id == id) return true;
    return false;
}

std::vector<std::string> EngineRegistry::engineIds() const {
    std::vector<std::string> ids;
    ids.reserve(entries_.size());
    for (const auto& e : entries_) ids.push_back(e.id);
    return ids;
}

std::unique_ptr<SynthEngine> EngineRegistry::create(const std::string& id) const {
    for (const auto& e : entries_)
        if (e.id == id) return e.factory();
    return nullptr;
}

void EngineRegistry::registerBuiltinEngines() {
    registerEngine("sine", [] { return std::make_unique<SineEngine>(); });
    registerEngine("westcoast", [] { return std::make_unique<WestCoastEngine>(); });
    registerEngine("fm", [] { return std::make_unique<FmEngine>(); });
    registerEngine("digital", [] { return std::make_unique<DigitalEngine>(); });
    registerEngine("gfunk", [] { return std::make_unique<GfunkEngine>(); });
    registerEngine("chorus_poly", [] { return std::make_unique<ChorusPolyEngine>(); });
    registerEngine("ladder_mono", [] { return std::make_unique<LadderMonoEngine>(); });
    registerEngine("layered_pcm", [] { return std::make_unique<LayeredPcmEngine>(); });
    registerEngine("padsynth", [] { return std::make_unique<PadsynthEngine>(); });
    // Felucca-Engines (MIT) ports: the six cores behind one adapter.
    registerEngine("analog", [] {
        return std::make_unique<FeluccaPortEngine>(FE_ENGINE_ANALOG, "analog", "ANALOG (FM-1)");
    });
    registerEngine("phase", [] {
        return std::make_unique<FeluccaPortEngine>(FE_ENGINE_PHASE, "phase", "PHASE (FM-1)");
    });
    registerEngine("lofi", [] {
        return std::make_unique<FeluccaPortEngine>(FE_ENGINE_LOFI, "lofi", "LOFI (FM-1)");
    });
    registerEngine("trio", [] {
        return std::make_unique<FeluccaPortEngine>(FE_ENGINE_TRIO, "trio", "TRIO (FM-1)");
    });
    registerEngine("noise", [] {
        return std::make_unique<FeluccaPortEngine>(FE_ENGINE_NOISE, "noise", "NOISE (FM-1)");
    });
    registerEngine("wheel", [] {
        return std::make_unique<FeluccaPortEngine>(FE_ENGINE_WHEEL, "wheel", "WHEEL (FM-1)");
    });
    registerEngine("fm6", [] { return std::make_unique<Fm6Engine>(); });
    registerEngine("physical", [] { return std::make_unique<PhysicalEngine>(); });
    registerEngine("plaits", [] { return std::make_unique<PlaitsEngine>(); });
    registerEngine("drum", [] { return std::make_unique<DrumEngine>(); });
}

} // namespace zero
