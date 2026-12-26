#include "core/engine_registry.h"

#include "engines/fx_rack_engine.h"
#include "engines/sine_engine.h"
#include "engines/westcoast_engine.h"
#include "engines/fm_engine.h"
#include "engines/digital_engine.h"
#include "engines/gfunk_engine.h"
#include "engines/beatbox_engine.h"
#include "engines/chorus_poly_engine.h"
#include "engines/ladder_mono_engine.h"
#include "engines/layered_pcm_engine.h"
#include "engines/oracle_engine.h"
#include "engines/padsynth_engine.h"
#include "engines/felucca/felucca_port_engine.h"
#include "engines/felucca/felucca_bridge.h"
#include "engines/fm6_engine.h"
#include "engines/physical_engine.h"
#include "engines/plaits_engine.h"
#include "engines/drum_engine.h"
#include "engines/soline_engine.h"
#include "engines/viper_engine.h"
#include "engines/critter_engine.h"
#include "engines/elements_engine.h"
#include "engines/hypersaw_engine.h"
#include "engines/acid_engine.h"
#include "engines/jove_engine.h"
#include "engines/mutant_engine.h"
#include "engines/wavescan_engine.h"
#include "engines/motor_engine.h"
#include "engines/rotor_engine.h"
#include "engines/dubsiren_engine.h"
#include "engines/gizmo_engine.h"
#include "engines/brown_engine.h"
#include "engines/tract_engine.h"

namespace zero {

namespace {
// Every built-in engine ships inside the shared effects rack (ids 101..109).
template <typename Engine, typename... Args>
std::unique_ptr<SynthEngine> withFx(Args&&... args) {
    return std::make_unique<FxRackEngine>(std::make_unique<Engine>(std::forward<Args>(args)...));
}
} // namespace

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
    registerEngine("sine", [] { return withFx<SineEngine>(); });
    registerEngine("westcoast", [] { return withFx<WestCoastEngine>(); });
    registerEngine("fm", [] { return withFx<FmEngine>(); });
    registerEngine("digital", [] { return withFx<DigitalEngine>(); });
    registerEngine("gfunk", [] { return withFx<GfunkEngine>(); });
    registerEngine("chorus_poly", [] { return withFx<ChorusPolyEngine>(); });
    registerEngine("ladder_mono", [] { return withFx<LadderMonoEngine>(); });
    registerEngine("oracle", [] { return withFx<OracleEngine>(); });
    registerEngine("layered_pcm", [] { return withFx<LayeredPcmEngine>(); });
    registerEngine("padsynth", [] { return withFx<PadsynthEngine>(); });
    // Felucca-Engines (MIT) ports: the six cores behind one adapter.
    registerEngine("analog", [] {
        return withFx<FeluccaPortEngine>(FE_ENGINE_ANALOG, "analog", "ANALOG (FM-1)");
    });
    registerEngine("phase", [] {
        return withFx<FeluccaPortEngine>(FE_ENGINE_PHASE, "phase", "PHASE (FM-1)");
    });
    registerEngine("lofi", [] {
        return withFx<FeluccaPortEngine>(FE_ENGINE_LOFI, "lofi", "LOFI (FM-1)");
    });
    registerEngine("trio", [] {
        return withFx<FeluccaPortEngine>(FE_ENGINE_TRIO, "trio", "TRIO (FM-1)");
    });
    registerEngine("noise", [] {
        return withFx<FeluccaPortEngine>(FE_ENGINE_NOISE, "noise", "NOISE (FM-1)");
    });
    registerEngine("wheel", [] {
        return withFx<FeluccaPortEngine>(FE_ENGINE_WHEEL, "wheel", "WHEEL (FM-1)");
    });
    registerEngine("fm6", [] { return withFx<Fm6Engine>(); });
    registerEngine("physical", [] { return withFx<PhysicalEngine>(); });
    registerEngine("plaits", [] { return withFx<PlaitsEngine>(); });
    registerEngine("drum", [] { return withFx<DrumEngine>(); });
    registerEngine("beatbox", [] { return withFx<BeatboxEngine>(); });
    registerEngine("soline", [] { return withFx<SolineEngine>(); });
    registerEngine("viper", [] { return withFx<ViperEngine>(); });
    registerEngine("hypersaw", [] { return withFx<HypersawEngine>(); });
    registerEngine("jove", [] { return withFx<JoveEngine>(); });
    registerEngine("acid", [] { return withFx<AcidEngine>(); });
    registerEngine("mutant", [] { return withFx<MutantEngine>(); });
    registerEngine("wavescan", [] { return withFx<WavescanEngine>(); });
    registerEngine("motor", [] { return withFx<MotorEngine>(); });
    registerEngine("rotor", [] { return withFx<RotorEngine>(); });
    registerEngine("critter", [] { return withFx<CritterEngine>(); });
    registerEngine("elements", [] { return withFx<ElementsEngine>(); });
    registerEngine("dubsiren", [] { return withFx<DubsirenEngine>(); });
    registerEngine("gizmo", [] { return withFx<GizmoEngine>(); });
    registerEngine("brown", [] { return withFx<BrownEngine>(); });
    registerEngine("tract", [] { return withFx<TractEngine>(); });
}

} // namespace zero
