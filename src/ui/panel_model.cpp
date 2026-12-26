#include "ui/panel_model.h"

#include "ui/user_presets.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>

namespace zero::ui {

namespace {
// Panel worker polls (20 ms each).
constexpr unsigned kMirrorHoldPolls = 15; // three mirror passes of the largest engine
constexpr unsigned kQuietPolls = 15;
constexpr unsigned kExactPolls = 12;
constexpr std::uint64_t kLampMs = 120, kToastMs = 1600, kOverlayMs = 1300;
constexpr std::uint64_t kSettleMs = 250; // rest before a slow job starts, so that no animation stutters
constexpr unsigned kFilesPerSlice = 4;   // presets read between two frames
constexpr float kUnclockedSpeed = 4.0f; // 0.02 per step for hosts without a clock

std::string readText(const std::string& path) {
    std::ifstream f(path);
    if (!f) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string bar(float v, int width = 10) {
    int fill = std::clamp(static_cast<int>(std::lround(v * width)), 0, width);
    return "[" + std::string(fill, '#') + std::string(width - fill, '-') + "]";
}

// First visible row of a 6-row list viewport such that the cursor stays
// visible (pages scroll only past the sixth row).
int listTop(int cursor, size_t size) {
    const int kRows = 6;
    int top = std::clamp(cursor - (kRows - 1), 0, std::max(0, static_cast<int>(size) - kRows));
    return top;
}

// Performance row: label left, value right-aligned ending at column 14
// (15 chars), matching the handoff's reference frame.
std::string perfRow(const char* label, const std::string& value) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%-9s%6s", label, value.c_str());
    return buf;
}

std::string formatMs(float ms) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.4gms", static_cast<double>(ms));
    return buf;
}

std::string formatDbfs(float dbfs, bool hasSignal) {
    if (!hasSignal) return "--";
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.4g", static_cast<double>(dbfs));
    std::string s = std::string(buf) + "dBFS";
    if (s.size() > 6) s = std::string(buf) + "dB"; // keep the row within 16 cols
    return s;
}

// Every unit and every boot rolls other sounds.
std::uint32_t clockSeed() {
    const auto ticks = std::chrono::system_clock::now().time_since_epoch().count() ^
                       std::chrono::steady_clock::now().time_since_epoch().count();
    return static_cast<std::uint32_t>(ticks) ^ static_cast<std::uint32_t>(ticks >> 32);
}
} // namespace

const std::string PanelModel::kNothing;

PanelModel::PanelModel(EngineRegistry& registry, const std::string& presetsRoot,
                       double sampleRate, unsigned int maxBlockSize)
    : registry_(registry), presetsRoot_(presetsRoot), sampleRate_(sampleRate),
      maxBlockSize_(maxBlockSize), cards_(buildEngineCatalog(registry)), roller_(clockSeed()) {
    for (const EngineCard& c : cards_) engineIds_.push_back(c.id);
    const auto ids = registry_.engineIds();
    if (!ids.empty()) selectEngine(ids.front());
}

// ---- engine -------------------------------------------------------------------------

bool PanelModel::selectEngine(const std::string& id) {
    auto e = registry_.create(id);
    if (!e) return false;
    if (!e->initialize(sampleRate_, maxBlockSize_)) return false;
    SynthEngine* fresh = e.get();
    adopt(fresh);
    ownedEngine_ = std::move(e); // the previous one goes only after nothing points at it
    return true;
}

void PanelModel::adoptExternalEngine(SynthEngine* e) {
    if (!e) return;
    adopt(e);
    ownedEngine_.reset();
}

void PanelModel::adopt(SynthEngine* e) {
    // Greet an engine that comes from elsewhere (LINK, program change). One that was chosen here has
    // had its greeting already.
    const bool greet = clocked_ && engine_ && e->info().id != engineInfo_.id && e->info().id != pendingEngineId_;
    roller_.release(); // it bred for the previous engine
    history_.clear();
    sectionsTried_ = landed_ = pageRolled_ = false;
    randomCursor_ = 0;
    engine_ = e;
    engineInfo_ = e->info();
    if (greet) showCard(engineInfo_.id);
    descriptors_ = e->parameterDescriptors();
    pages_ = buildParamPages(descriptors_);
    macroIndex_.clear();
    for (unsigned i = 0; i < descriptors_.size(); ++i)
        if (descriptors_[i].id >= 21 && descriptors_[i].id <= 24) macroIndex_.push_back(i);
    std::sort(macroIndex_.begin(), macroIndex_.end(),
              [&](unsigned a, unsigned b) { return descriptors_[a].id < descriptors_[b].id; });
    values_.clear();
    for (const ParameterDescriptor& d : descriptors_) values_.push_back(mapRealToNormalized(d, d.defaultValue));
    clearPending();
    mirrorPass_ = 0;
    mirrorHoldPolls_ = 0;
    quietPolls_ = kQuietPolls;
    if (mirror_) readMirror(values_);

    pendingEngineId_.clear();
    presetName_ = "(factory)";
    presetPath_.clear();
    category_.clear();
    edited_ = rolled_ = false;
    previewDirty_ = previewed_ = cursorToCurrent_ = false;
    entry_ = Entry{};
    editing_ = false;
    settingsEditing_ = false;
    macroOverlay_ = -1;
    soundPage_ = 0;
    goHome();
    refreshPresetList();
    adopted_.store(e, std::memory_order_release); // last: from here on the previous engine is out of reach
}

bool PanelModel::applyPostedEngine() {
    bool changed = false;
    if (engineRequestFailed_.exchange(false, std::memory_order_acquire) && !pendingEngineId_.empty()) {
        pendingEngineId_.clear(); // the host kept the engine that is playing
        cardId_.clear();
        showToast("ENGINE FAILED", true);
        changed = true;
    }
    SynthEngine* e = postedEngine_.exchange(nullptr, std::memory_order_acquire);
    if (!e) return changed;
    adoptExternalEngine(e);
    return true;
}

const EngineCard* PanelModel::cardFor(const std::string& id) const {
    for (const EngineCard& c : cards_)
        if (c.id == id) return &c;
    return nullptr;
}

void PanelModel::setParamMirror(const ParamMirror* mirror) {
    mirror_ = mirror;
    mirrorPass_ = 0;
    if (mirror_ && engine_) readMirror(values_);
}

// ---- presets ------------------------------------------------------------------------

void PanelModel::refreshPresetList() {
    if (engine_) presetList_.begin(engineInfo_.id, presetsRoot_, userRoot_);
}

const std::vector<PresetEntry>& PanelModel::presets() const {
    while (!presetList_.step(64)) {}
    return presetList_.entries();
}

std::vector<std::string> PanelModel::presetNames() const {
    std::vector<std::string> out;
    for (const PresetEntry& e : presets()) out.push_back(e.file);
    return out;
}

std::vector<std::string> PanelModel::presetPaths() const {
    std::vector<std::string> out;
    for (const PresetEntry& e : presets()) out.push_back(e.path);
    return out;
}

void PanelModel::setUserPresetRoot(const std::string& root) {
    userRoot_ = root;
    refreshPresetList();
}

bool PanelModel::currentPresetIsUser() const {
    return !userRoot_.empty() && presetPath_.size() > userRoot_.size() + 1 &&
           presetPath_.compare(0, userRoot_.size(), userRoot_) == 0 && presetPath_[userRoot_.size()] == '/';
}

// The one way a whole sound reaches the engine: validated and resolved here,
// applied here (no host) or by the audio thread (command sink).
bool PanelModel::sendPreset(const Preset& preset, const std::string& text) {
    auto patch = std::make_shared<PatchValues>();
    std::string err;
    if (!buildPatchValues(preset, descriptors_, *patch, err)) {
        std::fprintf(stderr, "[zero-os] panel: preset '%s' not loaded: %s\n", preset.name.c_str(), err.c_str());
        return false;
    }
    clearPending();
    if (commandSink_) {
        for (unsigned i = 0; i < patch->count; ++i)
            for (std::size_t k = 0; k < descriptors_.size(); ++k)
                if (descriptors_[k].id == patch->id[i]) { values_[k] = patch->value[i]; break; }
        mirrorHoldPolls_ = kMirrorHoldPolls;
        quietPolls_ = kMirrorHoldPolls + kQuietPolls;
        PanelCommand cmd;
        cmd.type = PanelCommand::Type::LoadPreset;
        cmd.presetText = text;
        cmd.patch = std::move(patch);
        commandSink_(cmd);
    } else {
        patch->applyTo(*engine_);
    }
    return true;
}

bool PanelModel::loadPreset(unsigned int index) {
    if (!engine_ || index >= presets().size()) return false;
    const std::string path = presets()[index].path, text = readText(path);
    Preset p;
    std::string err;
    if (!presetFromJson(text, p, err)) return false;
    // Same rule as the daemon and the renderer: never apply a preset of
    // another engine, whose parameter ids mean different things.
    if (p.engineId != engineInfo_.id) return false;
    if (!sendPreset(p, text)) return false;
    presetName_ = p.name;
    presetPath_ = path;
    category_ = p.category;
    edited_ = rolled_ = false;
    return true;
}

void PanelModel::settlePreview() {
    if (!previewDirty_) return;
    previewDirty_ = false;
    if (screen_ == PanelScreen::Preset && cursor_ >= 0 && static_cast<size_t>(cursor_) < presets().size() &&
        presets()[static_cast<std::size_t>(cursor_)].path != presetPath_)
        previewed_ = loadPreset(static_cast<unsigned int>(cursor_)) || previewed_;
}

void PanelModel::pollPreview() {
    if (!previewDirty_) return;
    if (++previewIdlePolls_ >= kPreviewSettlePolls) settlePreview();
}

// Everything the engine plays right now, as a preset. False while the values
// are not known yet: rather no file than a wrong one.
bool PanelModel::captureSound(const std::string& name, Preset& out) const {
    if (!engine_ || (mirror_ && !mirror_->covers(engine_))) return false;
    out = Preset{};
    out.name = name;
    out.engineId = engineInfo_.id;
    out.category = category_;
    for (unsigned i = 0; i < descriptors_.size(); ++i) {
        const float v = paramValue(i);
        if (!(v >= 0.0f && v <= 1.0f)) return false;
        out.parameters[descriptors_[i].id] = v;
    }
    return true;
}

bool PanelModel::restoreEntrySound() {
    if (entry_.captured && sendPreset(entry_.sound, presetToJson(entry_.sound))) {
        presetName_ = entry_.name;
        presetPath_ = entry_.path;
        category_ = entry_.sound.category;
        edited_ = entry_.edited;
        rolled_ = entry_.rolled;
        return true;
    }
    const int listed = presetList_.find(entry_.path);
    return listed >= 0 && loadPreset(static_cast<unsigned int>(listed));
}

SaveRows PanelModel::saveRows() const {
    SaveRows rows;
    rows.count = currentPresetIsUser() ? 3 : 1;
    return rows;
}

// Where "save as new" would write, and under which name.
void PanelModel::findSaveTarget() {
    UserPresetFile next;
    saveTarget_.clear();
    savePath_.clear();
    if (!nextUserPreset(userRoot_, engineInfo_.id, next)) return;
    saveTarget_ = rolled_ ? presetName_ : next.name; // a rolled sound has a name of its own already
    savePath_ = next.path;
}

bool PanelModel::saveTo(const std::string& path, const std::string& name) {
    Preset p;
    if (path.empty()) {
        showToast(userRoot_.empty() ? "NO STORAGE" : "ALL 99 USED", true);
        return false;
    }
    if (!captureSound(name, p)) {
        showToast("NOT READY", true); // the live values have not reached the panel yet
        return false;
    }
    std::string err;
    if (!writePresetFile(path, p, err)) {
        std::fprintf(stderr, "[zero-os] panel: preset not saved: %s\n", err.c_str());
        showToast("SAVE FAILED", true);
        return false;
    }
    if (presetList_.ready()) {
        const std::size_t slash = path.rfind('/') + 1;
        presetList_.put({path.substr(slash, path.size() - slash - 5), path, name, PresetList::kUser});
    }
    presetName_ = name;
    presetPath_ = path;
    edited_ = rolled_ = false;
    showToast("SAVED " + name);
    return true;
}

void PanelModel::deleteCurrent() {
    std::string err;
    const std::string name = presetName_;
    if (!deleteUserPreset(userRoot_, presetPath_, err)) {
        std::fprintf(stderr, "[zero-os] panel: preset not deleted: %s\n", err.c_str());
        showToast("DELETE FAILED", true);
        return;
    }
    presetList_.remove(presetPath_);
    presetPath_.clear(); // the sound keeps playing, it just has no file any more
    presetName_ = "(unsaved)";
    edited_ = false;
    goHome();
    showToast("DELETED " + name);
}

// ---- random -------------------------------------------------------------------------

RandomChoice PanelModel::randomChoice(int index) const {
    const int sections = static_cast<int>(roller_.sections().size());
    if (index < 3) return static_cast<RandomChoice>(std::max(0, index));
    if (index < 3 + sections) return RandomChoice::Section;
    return index == 3 + sections ? RandomChoice::Undo : RandomChoice::Save;
}

const char* PanelModel::randomChoiceName(int index) const {
    switch (randomChoice(index)) {
    case RandomChoice::New: return "NEW";
    case RandomChoice::Mutate: return "MUTATE";
    case RandomChoice::Wild: return "WILD";
    case RandomChoice::Section: return roller_.sections()[static_cast<std::size_t>(index - 3)].c_str();
    case RandomChoice::Undo: return "UNDO";
    case RandomChoice::Save: return "SAVE";
    }
    return "";
}

bool PanelModel::startRoll(SoundRoller::Mode mode, const std::string& section) {
    if (!engine_ || !pendingEngineId_.empty() || roller_.busy()) return false;
    if (!captureSound(presetName_, beforeRoll_.sound)) {
        showToast("NOT READY", true);
        return false;
    }
    beforeRoll_.name = presetName_;
    beforeRoll_.path = presetPath_;
    beforeRoll_.edited = edited_;
    beforeRoll_.rolled = rolled_;
    roller_.setSource(engineInfo_.id, presetPaths());
    roller_.start(mode, beforeRoll_.sound.parameters, section);
    rollStart_ = now_;
    dieFace_ = 1 + (dieFace_ + 1 + static_cast<int>(clockSeed() % 4u)) % 6; // never the same face twice
    return true;
}

void PanelModel::finishRoll(bool ok) {
    Preset next;
    next.name = roller_.name();
    next.engineId = engineInfo_.id;
    for (const auto& write : roller_.result()) next.parameters[write.first] = write.second;
    if (!ok || !sendPreset(next, presetToJson(next))) {
        showToast("ROLL FAILED", true);
        return;
    }
    history_.push(std::move(beforeRoll_));
    beforeRoll_ = SoundMemory{};
    landed_ = true;
    landedAt_ = now_;
    if (roller_.mode() == SoundRoller::Mode::Section) {
        edited_ = true; // still the same sound, with another filter, envelope...
        if (screen_ == PanelScreen::Sound) {
            showToast(roller_.section() + " ROLLED");
            pageRolled_ = true;
        }
        return;
    }
    presetName_ = roller_.name();
    presetPath_.clear();
    category_.clear();
    edited_ = false;
    rolled_ = true;
}

void PanelModel::undoRoll() {
    SoundMemory last;
    if (!history_.pop(last)) {
        showToast("NOTHING TO UNDO", true);
        return;
    }
    if (!sendPreset(last.sound, presetToJson(last.sound))) return;
    presetName_ = last.name;
    presetPath_ = last.path;
    category_ = last.sound.category;
    edited_ = last.edited;
    rolled_ = last.rolled;
    landed_ = false;
    if (screen_ != PanelScreen::Random) showToast("UNDONE"); // there the name says it
}

// The randomizer's section behind the visible SOUND page.
const std::string& PanelModel::pageSection() const {
    if (soundPage_ >= static_cast<int>(pages_.size())) return kNothing;
    const ParamPage& page = pages_[static_cast<std::size_t>(soundPage_)];
    for (const ParamSlot& s : page.slots) {
        const std::string& group = descriptors_[s.index].group;
        for (const std::string& name : roller_.sections())
            if (name == group || (group.empty() && name == (isEnvelopeRole(s.role) ? "ENV" : "TONE"))) return name;
    }
    return kNothing;
}

void PanelModel::rollPage() {
    if (!roller_.busy()) {
        roller_.setSource(engineInfo_.id, presetPaths());
        if (!sectionsTried_) sectionsTried_ = roller_.prepare(registry_, sampleRate_);
    }
    const std::string section = pageSection();
    if (section.empty()) showToast("NOT THIS PAGE", true); // macros only mirror other parameters
    else startRoll(SoundRoller::Mode::Section, section);
}

void PanelModel::handleRandom(PanelAction action) {
    switch (action) {
    case PanelAction::Up:
    case PanelAction::Down: moveCursor(action == PanelAction::Down ? 1 : -1, randomChoiceCount()); break;
    case PanelAction::Select:
    case PanelAction::Right:
        if (roller_.busy()) break; // the die is in the air already
        switch (randomChoice(cursor_)) {
        case RandomChoice::New: startRoll(SoundRoller::Mode::New, ""); break;
        case RandomChoice::Mutate: startRoll(SoundRoller::Mode::Mutate, ""); break;
        case RandomChoice::Wild: startRoll(SoundRoller::Mode::Wild, ""); break;
        case RandomChoice::Section: startRoll(SoundRoller::Mode::Section, randomChoiceName(cursor_)); break;
        case RandomChoice::Undo: undoRoll(); break;
        case RandomChoice::Save:
            findSaveTarget();
            saveTo(savePath_, saveTarget_);
            break;
        }
        break;
    default:
        if (roller_.busy()) { // keep the sound that is playing
            roller_.cancel();
            break;
        }
        goHome();
        break;
    }
    randomCursor_ = screen_ == PanelScreen::Random ? cursor_ : randomCursor_;
}

bool PanelModel::work(float budgetMs) {
    if (!presetList_.ready()) {
        if (!presetList_.step(kFilesPerSlice)) return screen_ == PanelScreen::Preset;
        if (screen_ == PanelScreen::Preset && cursorToCurrent_) cursor_ = std::max(0, presetList_.find(presetPath_));
        cursorToCurrent_ = false;
        return screen_ == PanelScreen::Preset;
    }
    if (roller_.busy()) {
        const auto progress = roller_.step(registry_, sampleRate_, budgetMs);
        if (progress == SoundRoller::Progress::Working) return false; // the tumbling die redraws itself
        finishRoll(progress == SoundRoller::Progress::Done);
        return true;
    }
    if (wantsSections() && (!clocked_ || restMs() >= kSettleMs)) {
        sectionsTried_ = true;
        const bool behind = cursor_ >= 3; // UNDO and SAVE move down to make room
        roller_.setSource(engineInfo_.id, presetPaths());
        if (!roller_.prepare(registry_, sampleRate_)) return false;
        if (behind) randomCursor_ = cursor_ += static_cast<int>(roller_.sections().size());
        return true;
    }
    return false;
}

// ---- parameters ---------------------------------------------------------------------

float PanelModel::paramValue(unsigned index) const {
    if (!engine_ || index >= descriptors_.size()) return 0.0f;
    if (editing_ && index == editIndex_) return editValue_;
    if (pending_[index].active) return pending_[index].value;
    if (mirror_) return values_[index];
    return engine_->getParameter(descriptors_[index].id);
}

std::string PanelModel::shortNameOf(unsigned index) const {
    for (const ParamPage& page : pages_)
        for (const ParamSlot& s : page.slots)
            if (s.index == index) return s.shortName;
    return "";
}

std::string PanelModel::macroName(unsigned int i) const {
    return i < macroIndex_.size() ? descriptors_[macroIndex_[i]].name : std::string();
}

float PanelModel::macroValue(unsigned int i) const {
    return i < macroIndex_.size() ? paramValue(macroIndex_[i]) : 0.0f;
}

std::string PanelModel::macroRealText(unsigned int i) const {
    if (i >= macroIndex_.size()) return "";
    return formatValue(descriptors_[macroIndex_[i]], macroValue(i)).joined();
}

void PanelModel::clearPending() { pending_.assign(descriptors_.size(), Pending{}); }

void PanelModel::writeParam(unsigned index, float value) {
    if (!engine_ || index >= descriptors_.size()) return;
    edited_ = true;
    quietPolls_ = kQuietPolls;
    if (!commandSink_) {
        engine_->setParameter(descriptors_[index].id, value);
        return;
    }
    PanelCommand cmd;
    cmd.param = descriptors_[index].id;
    cmd.value = value;
    commandSink_(cmd);
    pending_[index] = Pending{true, value, 0};
}

bool PanelModel::pollPending() {
    if (!engine_) return false;
    bool dropped = false;
    for (unsigned i = 0; i < pending_.size(); ++i) {
        Pending& p = pending_[i];
        if (!p.active) continue;
        ++p.polls;
        // The mirror returns the float that was sent, unless the engine stores it on a coarser grid; a
        // host that forwards 7-bit CCs only ever gets within one step.
        const float have = mirror_ ? values_[i] : engine_->getParameter(descriptors_[i].id);
        const float tolerance = mirror_ && p.polls < kExactPolls ? 1e-4f : 1.0f / 127.0f;
        if (std::fabs(have - p.value) <= tolerance || p.polls >= kPendingMaxPolls) {
            p.active = false;
            dropped = true;
        }
    }
    return dropped;
}

bool PanelModel::readMirror(std::vector<float>& out) const {
    float fresh[ParamMirror::kMax];
    const unsigned n = static_cast<unsigned>(std::min<std::size_t>(out.size(), ParamMirror::kMax));
    if (!mirror_->snapshot(engine_, fresh, n)) return false;
    std::copy(fresh, fresh + n, out.begin());
    return true;
}

bool PanelModel::pollMirror() {
    if (!mirror_ || !engine_) return false;
    if (mirrorHoldPolls_ > 0) { --mirrorHoldPolls_; return false; }
    const bool quiet = quietPolls_ > 0;
    if (quiet) --quietPolls_;
    const std::uint32_t pass = mirror_->passes();
    if (pass == mirrorPass_) return false;
    std::vector<float> before = values_;
    if (!readMirror(values_)) return false;
    mirrorPass_ = pass;
    bool changed = false;
    for (std::size_t i = 0; i < values_.size(); ++i) changed = changed || std::fabs(values_[i] - before[i]) > 1e-4f;
    if (!changed) return false;
    // Exactly one macro moved and the panel did not do it: somebody turns a knob on the controller.
    int moved = -1, count = 0;
    for (unsigned m = 0; m < macroIndex_.size(); ++m)
        if (std::fabs(values_[macroIndex_[m]] - before[macroIndex_[m]]) > 0.004f) { moved = static_cast<int>(m); ++count; }
    if (!quiet) {
        edited_ = true;
        if (count == 1 && clocked_) {
            macroOverlay_ = moved;
            overlayOffMs_ = now_ + kOverlayMs;
        }
    }
    return true;
}

// ---- time and status ----------------------------------------------------------------

bool PanelModel::tick(std::uint64_t nowMs) {
    if (!clocked_) {
        clocked_ = true;
        now_ = lastActionMs_ = splashStart_ = outMs_ = nowMs;
        // Whatever was raised before the clock started runs its full time from here.
        if (!toast_.empty()) toastOffMs_ = nowMs + kToastMs;
        if (midiActivity_) midiOffMs_ = nowMs + kLampMs;
        if (xrunAlert_) xrunOffMs_ = nowMs + kAlertMs;
    }
    now_ = nowMs;
    bool dirty = false;
    auto expire = [&](bool active, std::uint64_t offMs) { return active && nowMs >= offMs ? (dirty = true) : false; };
    if (expire(splash_, splashStart_ + splashMs_)) splash_ = false;
    if (expire(midiActivity_, midiOffMs_)) midiActivity_ = false;
    if (expire(!toast_.empty(), toastOffMs_)) toast_.clear();
    if (expire(macroOverlay_ >= 0, overlayOffMs_)) macroOverlay_ = -1;
    if (expire(xrunAlert_, xrunOffMs_)) xrunAlert_ = false;
    if (expire(!cardId_.empty(), cardStart_ + kCardMs)) cardId_.clear();
    return dirty;
}

void PanelModel::noteMidiActivity() {
    midiActivity_ = true;
    midiOffMs_ = now_ + kLampMs;
}

void PanelModel::showToast(const std::string& text, bool error) {
    toast_ = text;
    toastError_ = error;
    toastOffMs_ = now_ + kToastMs;
}

void PanelModel::showCard(const std::string& id) {
    cardId_ = id;
    cardStart_ = now_;
}

void PanelModel::startSplash(const std::string& version, std::uint64_t durationMs) {
    splash_ = true;
    splashVersion_ = version;
    splashMs_ = durationMs;
    splashStart_ = now_;
}

void PanelModel::setScreenState(ScreenState s) {
    if (s != ScreenState::Awake && screenState_ != s) confirming_ = confirmYes_ = confirmingReset_ = false;
    screenState_ = s;
}

void PanelModel::setTelemetry(const PanelTelemetry& t) {
    if (t.generation == telemetry_.generation && telemetry_.valid) {
        telemetry_ = t;
        return;
    }
    const bool measured = t.valid && !t.stale;
    if (measured) {
        const int diff = static_cast<int>(t.renderLoadPercent) - static_cast<int>(shownLoad_);
        if (diff > 1 || diff < -1 || !telemetry_.valid) shownLoad_ = t.renderLoadPercent;
        if (t.xruns > xrunsSeen_) { // counters restart at zero after a reset
            xrunAlert_ = true;
            xrunOffMs_ = now_ + kAlertMs;
        }
        xrunsSeen_ = t.xruns;
    }
    telemetry_ = t;
}

void PanelModel::sampleLoad() {
    if (!telemetry_.valid) return;
    std::copy(loadHistory_.begin() + 1, loadHistory_.end(), loadHistory_.begin());
    loadHistory_.back() = telemetry_.stale ? 0 : static_cast<std::uint8_t>(std::min(100u, telemetry_.renderLoadPercent));
}

void PanelModel::feedOutput(float linearPeak) {
    const float dt = std::min(0.2f, static_cast<float>(now_ - outMs_) * 0.001f);
    outMs_ = now_;
    const float db = linearPeak > 0.001f ? 20.0f * std::log10(linearPeak) : -60.0f;
    const float level = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
    outLevel_ = std::max(level, outLevel_ - 0.8f * dt); // falls 48 dB per second
    if (outLevel_ >= outHold_) {
        outHold_ = outLevel_;
        outHoldMs_ = now_ + 900;
    } else if (now_ >= outHoldMs_) {
        outHold_ = std::max(outLevel_, outHold_ - 0.6f * dt);
    }
}

// ---- navigation ---------------------------------------------------------------------

const char* homeItemName(int index) {
    switch (static_cast<HomeItem>(index)) {
    case HomeItem::Engine: return "ENGINE";
    case HomeItem::Preset: return "PRESET";
    case HomeItem::Random: return "RANDOM";
    case HomeItem::Sound: return "SOUND";
    case HomeItem::Macros: return "MACROS";
    case HomeItem::Save: return "SAVE";
    case HomeItem::Performance: return "PERF";
    case HomeItem::Settings: return "SETTINGS";
    }
    return "";
}

// A knob for long lists: entry by entry, or from group to group during a flick.
void PanelModel::browse(int direction, int count, const std::function<int(int, int)>& jump) {
    if (clocked_ && spin_.detent(direction, now_)) cursor_ = jump(cursor_, direction);
    else if (!clocked_ || !spin_.flicking()) moveCursor(direction, count);
    turn_ = direction;
}

void PanelModel::goHome() {
    screen_ = PanelScreen::Home;
    cursor_ = 0;
    soundSlot_ = -1;
    confirming_ = confirmYes_ = false;
}

void PanelModel::moveCursor(int delta, int count) {
    if (count <= 0) return;
    turn_ = delta;
    cursor_ = ((cursor_ + delta) % count + count) % count;
}

void PanelModel::enterHomeItem(int item) {
    cursor_ = 0;
    spin_.reset();
    switch (static_cast<HomeItem>(item)) {
    case HomeItem::Engine:
        screen_ = PanelScreen::Engine;
        for (size_t i = 0; i < engineIds_.size(); ++i)
            if (engineIds_[i] == currentEngineId()) cursor_ = static_cast<int>(i);
        break;
    case HomeItem::Preset:
        screen_ = PanelScreen::Preset;
        if (!clocked_) presets(); // nobody calls work()
        cursorToCurrent_ = !presetList_.ready();
        cursor_ = std::max(0, presetList_.find(presetPath_)); // start on the preset that is loaded
        previewDirty_ = previewed_ = false;
        entry_ = Entry{};
        entry_.captured = captureSound(presetName_, entry_.sound);
        entry_.name = presetName_;
        entry_.path = presetPath_;
        entry_.edited = edited_;
        entry_.rolled = rolled_;
        break;
    case HomeItem::Random:
        screen_ = PanelScreen::Random;
        cursor_ = std::min(randomCursor_, randomChoiceCount() - 1);
        break;
    case HomeItem::Sound:
        screen_ = PanelScreen::Sound;
        soundSlot_ = -1;
        if (soundPage_ >= static_cast<int>(pages_.size())) soundPage_ = 0;
        break;
    case HomeItem::Macros:
        screen_ = PanelScreen::Macros;
        break;
    case HomeItem::Save:
        screen_ = PanelScreen::Save;
        confirming_ = confirmYes_ = false;
        findSaveTarget();
        break;
    case HomeItem::Performance:
        screen_ = PanelScreen::Performance;
        perfPage_ = 0;
        confirmingReset_ = false;
        break;
    case HomeItem::Settings:
        screen_ = PanelScreen::Settings;
        settingsEditing_ = false;
        break;
    }
}

std::string PanelModel::settingsRowName(int row) {
    switch (static_cast<SettingsRow>(row)) {
    case SettingsRow::Brightness: return "BRIGHTNESS";
    case SettingsRow::AutoDim: return "AUTO DIM";
    case SettingsRow::DimLevel: return "DIM LEVEL";
    case SettingsRow::Sleep: return "SLEEP";
    case SettingsRow::Flip: return "FLIP";
    case SettingsRow::Encoder: return "ENCODER";
    case SettingsRow::Period: return "PERIOD";
    case SettingsRow::UsbMode: return "USB MODE";
    case SettingsRow::Scope: return "SCOPE";
    case SettingsRow::Saver: return "SAVER";
    case SettingsRow::Back: return "BACK";
    }
    return "";
}

std::string PanelModel::settingsRowValue(int row) const {
    auto minutes = [](unsigned m) { return m == 0 ? std::string("OFF") : std::to_string(m) + " MIN"; };
    switch (static_cast<SettingsRow>(row)) {
    case SettingsRow::Brightness: return std::to_string(settings_.brightness) + "%";
    case SettingsRow::AutoDim: return minutes(settings_.dimAfterMin);
    case SettingsRow::DimLevel: return std::to_string(settings_.dimLevel) + "%";
    case SettingsRow::Sleep: return minutes(settings_.sleepAfterMin);
    case SettingsRow::Flip: return settings_.flip ? "ON" : "OFF";
    case SettingsRow::Encoder: return settings_.reverseEncoder ? "REVERSE" : "NORMAL";
    case SettingsRow::Period: { // frames / milliseconds per block at 44.1 kHz, e.g. "128/2.9"
        const unsigned f = shownBlock();
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%u/%.1f", f, static_cast<double>(f) * 1000.0 / 44100.0);
        return buf;
    }
    case SettingsRow::UsbMode: return settings_.usbMode == UsbMode::Audio ? "AUDIO" : "ETHERNET";
    case SettingsRow::Scope: return scopeModeName(settings_.scope);
    case SettingsRow::Saver: return saverModeName(settings_.saver);
    case SettingsRow::Back: return "";
    }
    return "";
}

void PanelModel::stepSetting(int row, int delta) {
    PanelSettings s = settings_;
    switch (static_cast<SettingsRow>(row)) {
    case SettingsRow::Brightness:
        s.brightness = stepChoice(SettingChoices::kBrightness, std::size(SettingChoices::kBrightness),
                                  s.brightness, delta);
        break;
    case SettingsRow::AutoDim:
        s.dimAfterMin = stepChoice(SettingChoices::kDimAfter, std::size(SettingChoices::kDimAfter),
                                   s.dimAfterMin, delta);
        break;
    case SettingsRow::DimLevel:
        s.dimLevel = stepChoice(SettingChoices::kDimLevel, std::size(SettingChoices::kDimLevel),
                                s.dimLevel, delta);
        break;
    case SettingsRow::Sleep:
        s.sleepAfterMin = stepChoice(SettingChoices::kSleepAfter, std::size(SettingChoices::kSleepAfter),
                                   s.sleepAfterMin, delta);
        break;
    case SettingsRow::Period: {
        // Starts from what is running when nothing was chosen yet, so the first click moves one step from it.
        const std::uint16_t base = static_cast<std::uint16_t>(shownBlock());
        s.blockFrames = stepChoice16(SettingChoices::kBlock, std::size(SettingChoices::kBlock), base, delta);
        break;
    }
    case SettingsRow::UsbMode: // two values: any rotation flips it (edit mode = confirm before it persists)
        s.usbMode = s.usbMode == UsbMode::Audio ? UsbMode::Ethernet : UsbMode::Audio;
        break;
    case SettingsRow::Scope:
        s.scope = static_cast<ScopeMode>((static_cast<int>(s.scope) + delta + kScopeModeCount) % kScopeModeCount);
        break;
    case SettingsRow::Saver:
        s.saver = static_cast<SaverMode>((static_cast<int>(s.saver) + delta + kSaverModeCount) % kSaverModeCount);
        break;
    case SettingsRow::Flip:
    case SettingsRow::Encoder:
    case SettingsRow::Back:
        return;
    }
    if (s != settings_) {
        settings_ = s;
        ++settingsRevision_; // applied live while editing
    }
}

void PanelModel::handleSettings(PanelAction action) {
    if (settingsEditing_) {
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Right:
            stepSetting(cursor_, +1);
            break;
        case PanelAction::Down:
        case PanelAction::Left:
            stepSetting(cursor_, -1);
            break;
        case PanelAction::Select: // confirm: persist
            settingsEditing_ = false;
            settingsSavePending_ = true;
            break;
        case PanelAction::Back: // cancel: restore the value at entry
            settings_ = settingsEntry_;
            ++settingsRevision_;
            settingsEditing_ = false;
            break;
        default:
            break;
        }
        return;
    }
    switch (action) {
    case PanelAction::Up: moveCursor(-1, kSettingsRowCount); break;
    case PanelAction::Down: moveCursor(1, kSettingsRowCount); break;
    case PanelAction::Select:
    case PanelAction::Right:
        switch (static_cast<SettingsRow>(cursor_)) {
        case SettingsRow::Flip:
            settings_.flip = !settings_.flip; // toggles take effect and persist at once
            ++settingsRevision_;
            settingsSavePending_ = true;
            break;
        case SettingsRow::Encoder:
            settings_.reverseEncoder = !settings_.reverseEncoder;
            ++settingsRevision_;
            settingsSavePending_ = true;
            break;
        case SettingsRow::Back:
            goHome();
            break;
        default: // stepped value: enter edit mode
            settingsEntry_ = settings_;
            settingsEditing_ = true;
            break;
        }
        break;
    case PanelAction::Back:
    case PanelAction::Left:
        goHome();
        break;
    default:
        break;
    }
}

void PanelModel::beginEdit(unsigned index) {
    editIndex_ = index;
    editEntryValue_ = paramValue(index);
    editEntryEdited_ = edited_;
    editValue_ = editEntryValue_;
    knob_.reset();
    editing_ = true;
}

// Every step is heard at once; push keeps the value, long push brings back the one at entry.
void PanelModel::handleEdit(PanelAction action) {
    switch (action) {
    case PanelAction::Up:
    case PanelAction::Right:
    case PanelAction::Down:
    case PanelAction::Left: {
        const int direction = action == PanelAction::Up || action == PanelAction::Right ? 1 : -1;
        const float speed = clocked_ ? knob_.detent(direction, now_) : kUnclockedSpeed;
        const float next = stepValue(descriptors_[editIndex_], editValue_, direction, speed);
        if (next == editValue_) break;
        editValue_ = next;
        writeParam(editIndex_, next);
        break;
    }
    case PanelAction::Select:
        editing_ = false;
        break;
    case PanelAction::Back:
        if (editValue_ != editEntryValue_) {
            editValue_ = editEntryValue_;
            writeParam(editIndex_, editEntryValue_);
            edited_ = editEntryEdited_;
        }
        editing_ = false;
        break;
    default: break; // Next/Prev are normalized before dispatch
    }
}

void PanelModel::handleSound(PanelAction action) {
    const int pageCount = static_cast<int>(pages_.size());
    if (pageCount == 0) {
        if (action != PanelAction::Up && action != PanelAction::Down) goHome();
        return;
    }
    const int delta = action == PanelAction::Down ? 1 : -1;
    const bool undo = pageRolled_ && action == PanelAction::Back;
    pageRolled_ = false;
    if (action == PanelAction::Back && roller_.busy()) { roller_.cancel(); return; }
    if (undo) { undoRoll(); return; }
    if (soundSlot_ < 0) { // choosing a page
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Down:
            soundPage_ = (soundPage_ + delta + pageCount) % pageCount;
            turn_ = delta;
            break;
        case PanelAction::Select:
        case PanelAction::Right:
            soundSlot_ = 0;
            pageOpenedMs_ = now_;
            break;
        default: goHome(); break;
        }
        return;
    }
    switch (action) { // choosing a parameter: runs on into the neighbouring page
    case PanelAction::Up:
    case PanelAction::Down: {
        const int next = soundSlot_ + delta;
        turn_ = delta;
        pageOpenedMs_ = 0;
        if (next >= 0 && next < static_cast<int>(pages_[soundPage_].slots.size())) { soundSlot_ = next; break; }
        soundPage_ = (soundPage_ + delta + pageCount) % pageCount;
        soundSlot_ = delta > 0 ? 0 : static_cast<int>(pages_[soundPage_].slots.size()) - 1;
        break;
    }
    case PanelAction::Select:
    case PanelAction::Right:
        // A double push on a page rolls it. The first push only opened the page, so nothing has to
        // wait to see whether a second one follows.
        if (clocked_ && pageOpenedMs_ != 0 && now_ - pageOpenedMs_ <= kDoublePushMs) {
            soundSlot_ = -1;
            rollPage();
        } else {
            beginEdit(pages_[soundPage_].slots[soundSlot_].index);
        }
        break;
    default: soundSlot_ = -1; break;
    }
}

void PanelModel::handleSave(PanelAction action) {
    const auto rows = saveRows();
    const SaveRow row = rows[cursor_];
    if (confirming_) {
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Down: confirmYes_ = !confirmYes_; break;
        case PanelAction::Select:
        case PanelAction::Right: {
            const bool yes = confirmYes_;
            confirming_ = confirmYes_ = false;
            if (!yes) break;
            if (row == SaveRow::Delete) deleteCurrent();
            else if (saveTo(presetPath_, presetName_)) goHome();
            break;
        }
        default: confirming_ = confirmYes_ = false; break;
        }
        return;
    }
    switch (action) {
    case PanelAction::Up: moveCursor(-1, rows.count); break;
    case PanelAction::Down: moveCursor(1, rows.count); break;
    case PanelAction::Select:
    case PanelAction::Right:
        if (row != SaveRow::New) {
            confirming_ = true;
            confirmYes_ = false; // the harmless answer is always the preselected one
        } else if (saveTo(savePath_, saveTarget_)) {
            goHome();
        }
        break;
    default: goHome(); break;
    }
}

void PanelModel::handleAction(PanelAction action) {
    lastActionMs_ = now_;
    toast_.clear();
    macroOverlay_ = -1;
    cardId_.clear(); // never in the way of what the hand is doing
    if (splash_) { // the first touch only ends the splash: nothing it could act on is visible yet
        splash_ = false;
        return;
    }
    // Encoder rotation: optional direction reversal (a setting), then map to
    // the button semantics. While a value is being edited rotation changes the
    // value (Next = increase); everywhere else it moves the highlight.
    if (action == PanelAction::Next || action == PanelAction::Prev) {
        if (settings_.reverseEncoder)
            action = action == PanelAction::Next ? PanelAction::Prev : PanelAction::Next;
        const bool inEdit = editing_ || settingsEditing_;
        if (action == PanelAction::Next) action = inEdit ? PanelAction::Up : PanelAction::Down;
        else action = inEdit ? PanelAction::Down : PanelAction::Up;
    }
    // Settings do not depend on a live engine.
    if (screen_ == PanelScreen::Settings) {
        handleSettings(action);
        return;
    }
    if (!engine_) return;
    if (editing_) {
        handleEdit(action);
        return;
    }

    switch (screen_) {
    case PanelScreen::Home:
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Left:
            menuCursor_ = (menuCursor_ + kHomeItemCount - 1) % kHomeItemCount;
            turn_ = -1;
            break;
        case PanelAction::Down:
        case PanelAction::Right:
            menuCursor_ = (menuCursor_ + 1) % kHomeItemCount;
            turn_ = 1;
            break;
        case PanelAction::Select:
            enterHomeItem(menuCursor_);
            break;
        case PanelAction::Back: // the next picture for the scope, kept like the setting it is
            stepSetting(static_cast<int>(SettingsRow::Scope), +1);
            settingsSavePending_ = true;
            showToast(std::string("SCOPE ") + scopeModeName(settings_.scope));
            break;
        default:
            break;
        }
        break;

    case PanelScreen::Performance:
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Down:
            perfPage_ = perfPage_ == 0 ? 1 : 0; // turn changes pages
            confirmingReset_ = false;
            break;
        case PanelAction::Select:
        case PanelAction::Right:
            if (perfPage_ == 0) {
                perfPage_ = 1; // enter the focused action: details
            } else if (!confirmingReset_) {
                confirmingReset_ = true; // first press arms the confirmation
            } else {
                resetPending_ = true;    // confirmed: host forwards to audio owner
                confirmingReset_ = false;
            }
            break;
        case PanelAction::Back:
        case PanelAction::Left:
            if (confirmingReset_) confirmingReset_ = false; // cancel the reset prompt
            else goHome();
            break;
        default: break; // Next/Prev are normalized before dispatch
        }
        break;

    case PanelScreen::Engine:
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Down:
            browse(action == PanelAction::Up ? -1 : 1, static_cast<int>(cards_.size()), [this](int from, int direction) {
                return groupJump(static_cast<int>(cards_.size()), from, direction,
                                 [this](int i) { return cards_[static_cast<std::size_t>(i)].category; });
            });
            break;
        case PanelAction::Select:
        case PanelAction::Right:
            if (cursor_ >= 0 && static_cast<size_t>(cursor_) < engineIds_.size()) {
                const std::string& id = engineIds_[cursor_];
                if (commandSink_) {
                    // The host switches the engine the audio thread renders and
                    // posts it back; until then the panel stays on the live one.
                    if (id != currentEngineId() || !pendingEngineId_.empty()) {
                        pendingEngineId_ = id == currentEngineId() ? std::string() : id;
                        PanelCommand cmd;
                        cmd.type = PanelCommand::Type::SelectEngine;
                        cmd.engineId = id;
                        commandSink_(cmd);
                        if (!pendingEngineId_.empty()) showCard(id);
                    }
                } else {
                    const bool other = id != currentEngineId();
                    if (selectEngine(id) && other) showCard(id);
                }
            }
            goHome();
            break;
        case PanelAction::Back:
        case PanelAction::Left:
            goHome();
            break;
        default: break; // Next/Prev are normalized before dispatch
        }
        break;

    case PanelScreen::Preset:
        switch (action) {
        case PanelAction::Up:
        case PanelAction::Down:
            if (presetList_.ready() && !presets().empty()) {
                browse(action == PanelAction::Up ? -1 : 1, static_cast<int>(presets().size()),
                       [this](int from, int direction) { return presetList_.jump(from, direction); });
                previewDirty_ = true; // loaded once the cursor rests (pollPreview / settlePreview)
                previewIdlePolls_ = 0;
            }
            break;
        case PanelAction::Select:
        case PanelAction::Right:
            previewDirty_ = presetList_.ready(); // accept: make sure the highlighted preset is the loaded one
            settlePreview();
            // Push on the preset that is already loaded undoes the edits made to it.
            if (edited_ && cursor_ >= 0 && cursor_ == presetList_.find(presetPath_))
                loadPreset(static_cast<unsigned>(cursor_));
            goHome();
            break;
        case PanelAction::Back:
        case PanelAction::Left:
            previewDirty_ = false; // cancel: drop an unloaded preview, undo a loaded one
            if (previewed_) restoreEntrySound();
            goHome();
            break;
        default: break; // Next/Prev are normalized before dispatch
        }
        break;

    case PanelScreen::Settings:
        break; // handled before the engine check

    case PanelScreen::Sound:
        handleSound(action);
        break;

    case PanelScreen::Random:
        handleRandom(action);
        break;

    case PanelScreen::Save:
        handleSave(action);
        break;

    case PanelScreen::Macros:
        switch (action) {
        case PanelAction::Up: moveCursor(-1, static_cast<int>(macroIndex_.size())); break;
        case PanelAction::Down: moveCursor(1, static_cast<int>(macroIndex_.size())); break;
        case PanelAction::Select:
        case PanelAction::Right:
            if (cursor_ >= 0 && static_cast<unsigned int>(cursor_) < macroIndex_.size()) beginEdit(macroIndex_[cursor_]);
            break;
        case PanelAction::Back:
        case PanelAction::Left:
            goHome();
            break;
        default: break; // Next/Prev are normalized before dispatch
        }
        break;
    }
}

std::vector<std::string> PanelModel::renderLines() const {
    std::vector<std::string> lines(8, std::string(16, ' '));
    auto put = [&](int row, const std::string& text) {
        if (row < 0 || row >= 8) return;
        std::string t = text.substr(0, 16);
        for (size_t i = 0; i < t.size(); ++i) lines[row][i] = t[i];
    };
    switch (screen_) {
    case PanelScreen::Home:
        put(0, "ZERO-OS");
        if (!pendingEngineId_.empty())
            put(1, "ENG >" + pendingEngineId_); // requested, the daemon has not switched yet
        else
            put(1, "ENG " + (engine_ ? engineInfo_.name : "-"));
        put(2, "PRS " + presetName_ + (edited_ ? "*" : ""));
        if (telemetry_.valid) {
            put(3, "voices " + std::to_string(telemetry_.voicesActive) + "/" +
                       std::to_string(telemetry_.voicesCap));
        } else {
            // Without a mirror nobody else renders the engine, so it may be asked.
            put(3, "voices " + std::to_string(engine_ && !mirror_ ? engine_->activeVoiceCount() : 0));
        }
        {
            std::string left = midiActivity_ ? "MIDI *" : "MIDI -";
            if (telemetry_.valid) { // DSP load of the audio thread; "--" when the snapshot is stale
                const std::string cpu = telemetry_.stale
                                            ? std::string("CPU --")
                                            : "CPU " + std::to_string(telemetry_.renderLoadPercent) + "%";
                while (left.size() + cpu.size() < 16) left += ' ';
                left += cpu;
            }
            put(4, left);
        }
        put(5, audioStatusText(telemetry_)); // AUDIO OK / WAIT HOST / OFFLINE / XRUN
        put(6, std::string("> ") + homeItemName(menuCursor_));
        put(7, toast_.empty() ? "turn=move push=ok" : toast_);
        break;
    case PanelScreen::Engine: {
        // 6-row viewport that keeps the cursor visible (11 engines now).
        const size_t n = engineIds_.size();
        const int top = listTop(cursor_, n);
        std::string head = "ENGINE";
        if (top > 0) head += "^";
        if (top + 6 < static_cast<int>(n)) head += "v";
        put(0, head);
        for (int i = 0; i < 6 && static_cast<size_t>(top + i) < n; ++i) {
            int idx = top + i;
            std::string row = (idx == cursor_ ? ">" : " ") + engineIds_[idx];
            put(1 + i, row);
        }
        break;
    }
    case PanelScreen::Preset: {
        const std::vector<PresetEntry>& list = presets();
        const size_t n = list.size();
        const int top = listTop(cursor_, n);
        std::string head = n == 0 ? "PRESET" : PresetList::groupName(list[static_cast<std::size_t>(cursor_)].group);
        if (n > 0) {
            const std::string at = std::to_string(cursor_ + 1) + "/" + std::to_string(n);
            if (head.size() + at.size() < 16) head += std::string(16 - head.size() - at.size(), ' ') + at;
        }
        put(0, head);
        for (int i = 0; i < 6 && static_cast<size_t>(top + i) < n; ++i) {
            int idx = top + i;
            std::string row = (idx == cursor_ ? ">" : " ") +
                              (list[static_cast<std::size_t>(idx)].group == PresetList::kUser
                                   ? "*" + list[static_cast<std::size_t>(idx)].title
                                   : list[static_cast<std::size_t>(idx)].file);
            put(1 + i, row);
        }
        if (n == 0) put(1, "(none)");
        break;
    }
    case PanelScreen::Macros:
        put(0, currentEngineId() + " MACROS");
        for (unsigned int i = 0; i < macroIndex_.size() && i < 6; ++i) {
            bool sel = static_cast<int>(i) == cursor_;
            float v = macroValue(i);
            std::string row = (sel ? ">" : " ");
            std::string nm = macroName(i);
            if (nm.size() > 6) nm = nm.substr(0, 6);
            row += nm;
            while (row.size() < 8) row += ' ';
            // 8 name columns + 7-char bar + edit marker = the 16-column grid.
            row += bar(v, 5);
            if (editing_ && sel) row += "*";
            put(1 + static_cast<int>(i), row);
        }
        if (editing_) put(7, "push=keep");
        break;
    case PanelScreen::Sound: {
        if (pages_.empty()) {
            put(0, "SOUND");
            put(1, "(no parameters)");
            break;
        }
        const ParamPage& page = pages_[static_cast<size_t>(soundPage_)];
        std::string head = page.title;
        const std::string pos = std::to_string(soundPage_ + 1) + "/" + std::to_string(pages_.size());
        while (head.size() + pos.size() < 16) head += ' ';
        put(0, head.substr(0, 16 - pos.size()) + pos);
        const int top = listTop(std::max(0, soundSlot_), page.slots.size());
        for (int i = 0; i < 6 && static_cast<size_t>(top + i) < page.slots.size(); ++i) {
            const int idx = top + i;
            const ParamSlot& slot = page.slots[static_cast<size_t>(idx)];
            const std::string value = formatValue(descriptors_[slot.index], paramValue(slot.index)).joined();
            std::string row = (idx == soundSlot_ ? (editing_ ? "*" : ">") : " ") + slot.label;
            row = row.substr(0, value.size() < 9 ? 15 - value.size() : 7);
            while (row.size() + value.size() < 16) row += ' ';
            put(1 + i, row + value);
        }
        put(7, editing_ ? "push=keep" : soundSlot_ < 0 ? "push=open" : "push=edit");
        break;
    }
    case PanelScreen::Save: {
        const auto rows = saveRows();
        put(0, "SAVE");
        for (int i = 0; i < rows.count; ++i) {
            const std::string target = saveRowTarget(rows[i]);
            const char* verb = rows[i] == SaveRow::New ? "NEW " : rows[i] == SaveRow::Replace ? "REPLACE " : "DELETE ";
            put(1 + i, (i == cursor_ ? ">" : " ") + std::string(verb) +
                                             (target.empty() ? "--" : target));
        }
        if (confirming_) put(5, confirmYes_ ? "SURE?  NO >YES" : "SURE? >NO  YES");
        put(7, toast_);
        break;
    }
    case PanelScreen::Random: {
        put(0, "RANDOM");
        const int n = randomChoiceCount(), top = listTop(cursor_, static_cast<std::size_t>(n));
        for (int i = 0; i < 6 && top + i < n; ++i) {
            std::string row = (top + i == cursor_ ? ">" : " ") + std::string(randomChoiceName(top + i));
            if (randomChoice(top + i) == RandomChoice::Undo) row += " " + std::to_string(undoDepth());
            put(1 + i, row);
        }
        put(7, rolling() ? "rolling..." : !toast_.empty() ? toast_ : presetName_);
        break;
    }
    case PanelScreen::Settings: {
        const int top = listTop(cursor_, kSettingsRowCount);
        put(0, "SETTINGS");
        for (int i = 0; i < 6 && top + i < kSettingsRowCount; ++i) {
            const int idx = top + i;
            std::string row = (idx == cursor_ ? (settingsEditing_ ? "*" : ">") : " ") + settingsRowName(idx);
            const std::string v = settingsRowValue(idx);
            while (row.size() + v.size() < 16) row += ' ';
            put(1 + i, row + v);
        }
        break;
    }
    case PanelScreen::Performance: {
        const PanelTelemetry& t = telemetry_;
        if (perfPage_ == 0) {
            std::string head = "PERFORMANCE";
            if (t.xruns > 0) head += "!";
            if (t.stale) head += "*";
            put(0, head);
            if (t.valid) {
                put(1, perfRow("VOICES", std::to_string(t.voicesActive) + "/" +
                                         std::to_string(t.voicesCap)));
                put(2, perfRow("RENDER", std::to_string(t.renderLoadPercent) + " %"));
                put(3, perfRow("WORST", formatMs(t.worstBlockMs)));
                put(4, perfRow("PEAK", formatDbfs(t.peakDbfs, t.hasSignal)));
                put(5, perfRow("XRUNS", std::to_string(t.xruns)));
                put(6, perfRow("LATE", std::to_string(t.lateBlocks)));
            } else {
                put(1, "WAIT HOST"); // no valid measurement yet
            }
            put(7, "SELECT DETAILS");
        } else {
            std::string head = "PERF DETAILS";
            if (t.stale) head += "*";
            put(0, head);
            if (t.valid) {
                put(1, perfRow("RATE", std::to_string(t.sampleRate)));
                put(2, perfRow("PERIOD", std::to_string(t.periodFrames)));
                put(3, perfRow("CLIPS", std::to_string(t.clips)));
                put(4, perfRow("DROPS", std::to_string(t.eventDrops)));
                put(5, perfRow("GEN", std::to_string(t.generation)));
            } else {
                put(1, "WAIT HOST");
            }
            put(7, confirmingReset_ ? "RESET? SEL YES" : "RESET COUNTERS");
        }
        break;
    }
    }
    return lines;
}

} // namespace zero::ui
