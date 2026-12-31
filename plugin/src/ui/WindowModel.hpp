// What the window shows and what an edit in it does, without a window (tested in ui_tests): the values, the instrument, the
// states, the tabs, the presets, MIDI learn, the standalone's session. The plugin's main thread. The window draws its
// Snapshot and hands back PeEdits (WindowItems.h).
#pragma once
#include "Catalog.hpp"
#include "FeltFetch.hpp"
#include "MidiMap.hpp"
#include "Morph.hpp"
#include "Params.hpp"
#include "Presets.hpp"
#include "StateVersion.hpp"
#include "Tabs.hpp"
#include "TelemetryClient.hpp"
#include "UiState.hpp"
#include "WindowItems.h"
#include "Working.hpp"
#include "host/Window.hpp"

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace pe {

/// what the model asks of the window
class WindowPort {
public:
    virtual ~WindowPort() = default;
    /// a short message beside the item
    virtual void note(const std::string& title, const std::string& body, uint32_t item, uint32_t ms) = 0;
    virtual void copy(const std::string& text) = 0;
    /// a file dialog; answered by a PE_EDIT_FILE with `id`
    virtual void browse(uint32_t id, const std::string& title, const std::string& folder) = 0;
    virtual void zoomed(int percent) = 0;
    /// the system's window, for the standalone's place on the screen (0: none yet)
    virtual uintptr_t handle() const = 0;
};

struct ModelSetup {
    PluginKind kind = PluginKind::Keys;
    bool standalone = false;
    std::string binary;  // this plugin's file, or the standalone's
    std::string config;  // the folder for window.txt and session.txt
    std::string ui;      // the plugin's UI state as the window opens, empty: none of its own yet
    std::string presets; // the user's presets' folder
    std::string midiMap; // its file
    std::function<CatalogPtr()> catalog;
    /// the user's folders and the shared catalog
    static ModelSetup of(PluginKind kind, bool standalone, const std::string& binary, const std::string& resources);
};

/// the items that are no parameters (past the rows of Params.hpp)
enum ItemId : uint32_t {
    kItemMenu = 1000, // the header's ⋯: zoom, Copy CLI, Reset
    kItemProgramChange, kItemTakeover, kItemAudioEngine, kItemAudioDevice, kItemBuffer, kItemRescan,
    kItemMorphAdd, kItemMorphPad, kItemFelt, kItemFeltOriginal, kItemCurve, kItemDetail, kItemCopyLink,
    kItemMorphRow = 1100, // + the place in the list
    kItemTie = 1200,      // + the target (MidiMap.hpp)
    kItemText = 1400,     // + a running number: headings and texts
};
static_assert(kItemMenu >= kRowCount && kItemTie + kTargetCount <= kItemText);

/// what is shown now; it holds the texts its items and its scene point into
struct Snapshot {
    std::vector<PeItem> items;
    PeScene scene {};
    struct Held {
        CatalogPtr catalog;
        std::deque<std::string> words;
        std::deque<std::vector<PeChoice>> choices;
        std::vector<const char*> names;
        std::vector<uint32_t> tabIds;
        std::vector<const char*> tabNames;
        std::vector<float> weights;
        PeFeltKeys shipped;
    };
    std::unique_ptr<Held> held = std::make_unique<Held>();

    const PeItem* find(uint32_t id) const;
};

class WindowModel {
public:
    WindowModel(host::WindowOwner& owner, WindowPort& port, ModelSetup setup);
    ~WindowModel() { close(); }
    WindowModel(const WindowModel&) = delete;
    WindowModel& operator=(const WindowModel&) = delete;

    // ---- the plugin's side
    void parameterChanged(uint32_t host, float value);
    void stateChanged(const char* key, const char* value);

    // ---- the window's
    void take(const PeEdit& e);
    /// what comes by itself: the session, the instruments' folders, values MIDI set, messages that end
    void idle(uint64_t nowMs);
    /// ends every gesture, wait, pedal and note, saves the session; once
    void close();

    /// what changed since the last call
    struct Changes {
        bool items, scene;
    };
    Changes changes();
    Snapshot snapshot() const;
    static PeIds ids();

    int zoom() const { return fState.zoom; }
    const Choice& instrument() const { return fChoice; }
    float value(uint32_t i) const { return fValues[i]; }

private:
    using States = std::vector<std::pair<std::string, std::string>>;

    // ---- values (WindowModel.cpp)
    const InstrumentEntry& entry() const { return fChoice.entry != nullptr ? *fChoice.entry : noInstrument(); }
    uint32_t stored(uint32_t i) const;
    UiContext context() const;
    void edit(uint32_t i, bool begin); // to the host, by its index
    void send(uint32_t i, float v);
    void set(uint32_t i, float v);     // in the hand's bracket, else one of its own
    void put(uint32_t i, float v);     // no bracket
    void setDiag(uint32_t i, float v);
    void setState(const char* key, const std::string& value);
    void chooseInstrument(const std::string& id);
    void loadLicense();
    void askShippedFelt();
    void applyUiState(const UiState& s);
    void selectTab(uint32_t t);
    void setDiagnostics(uint32_t setting, float v);
    void editState(const std::string& text);
    void file(uint32_t id, const std::string& path);
    void midiInstrument(float v);
    void pollMirror();
    void dirty() { fChanges = { true, true }; }
    std::string curveText() const;
    std::string feltText() const;
    PeMicSetup micSetup() const;

    // ---- the standalone's session
    void sessionChanged();
    void restoreSession();
    void saveSession();
    void pollPlacement();

    // ---- menus (ModelMenus.cpp)
    static bool presetRow(uint32_t row) { return row == kMicPresetRow || row == kPresetRow; }
    static PresetScope scopeOf(uint32_t row) { return row == kMicPresetRow ? PresetScope::Mics : PresetScope::All; }
    static uint32_t shownRow(uint32_t row) { return row == kMicPresetRow ? (uint32_t)kMicPosition : row; }
    std::vector<const Preset*> offered(uint32_t row) const;
    int currentPreset(uint32_t row) const;
    std::string presetInstrument(const Preset& p) const;
    States currentStates() const;
    void applyPreset(const Preset& p);
    void savePreset(uint32_t row, const std::string& typed);
    void deletePreset(uint32_t row, const std::string& name);
    bool deleteArmed(uint32_t row) const { return fDeleteArmed != 0 && fDeleteRow == row; }
    void resetParameters();
    void copyCommandLine();
    void chooseScale();
    std::string scaleLabel() const;
    /// a code for an entry, the same one whenever that entry is offered
    int32_t code(const std::string& entry) const;
    void choose(uint32_t id, int32_t code, const std::string& typed);

    // ---- MIDI, morph, audio (ModelMidi.cpp)
    void learn(int32_t code);
    void startLearn(uint32_t target, bool alt);
    void cancelLearn();
    void learned(float v);
    void commitMap(const std::function<void(MidiMap&)>& change);
    std::vector<std::string> partners() const;
    uint32_t partnersPlaying() const;
    std::vector<std::string> morphNames() const;
    std::vector<std::string> morphOffers() const;
    void setPartners(std::vector<std::string> ids);
    void placeMorphPoint(Point2 q);
    void morphPoint(float x, float y);
    void audio(uint32_t id, const std::string& name);

    // ---- what is shown (WindowModel.cpp, ModelMenus.cpp, ModelMidi.cpp)
    class Writer;
    void addParam(Writer& w, uint32_t p, uint32_t place, const UiContext& c) const;
    void addPresets(Writer& w, uint32_t row) const;
    void addInstrument(Writer& w) const;
    void addMenu(Writer& w) const;
    void addMorph(Writer& w) const;
    void addMidi(Writer& w) const;
    void addAudio(Writer& w) const;
    void addAbout(Writer& w) const;
    void addScene(Snapshot& s, const UiContext& c) const;

    host::WindowOwner& fOwner;
    WindowPort& fPort;
    const ModelSetup fSetup;
    CatalogPtr fCatalog;
    Choice fChoice;
    float fValues[kRowCount] {};
    std::set<uint32_t> fHeld;   // in hand: a begin sent, its end not yet
    std::set<uint8_t> fNotes;   // keys the window holds down
    Changes fChanges { true, true };
    uint64_t fNow = 0;
    bool fClosed = false;

    UiState fState;
    float fLo = 0; // the spectrogram's new low end, until its high one comes
    bool fStateChanged = false; // the `ui` state, sent with the next idle
    StateRestore fRestore;
    PeVelocityCurve fCurve {};
    PeFelt fFelt {};
    PeFeltKeys fShipped {};
    bool fShippedKnown = false, fFeltReadable = true, fFeltOriginal = false;
    std::string fFeltFor; // what the shipped felt was asked for
    FeltFetch fFeltFetch;
    std::string fMorphState, fScaleFile;
    float fMorphX = 0; // the pad's x, until its y comes
    std::vector<TextLine> fLicense;
    bool fLicenseFound = false;

    TelemetryClient fTelemetry; // the value mirror
    bool fMirrorSeen = false;
    uint32_t fMirrorSeqs[kParamCount] {};
    float fInstrumentOut = 0;
    WorkingIndicator fWorking;

    std::vector<Preset> fUserPresets;
    std::map<uint32_t, std::pair<std::string, bool>> fLastPreset; // by row, chosen or saved: its name, shipped
    uint64_t fDeleteArmed = 0, fResetArmed = 0; // when they fall back, 0: not armed
    uint32_t fDeleteRow = 0;
    std::string fDeleteName;
    mutable std::unordered_map<std::string, int32_t> fCodes;
    mutable std::vector<std::string> fEntries;

    MidiMap fMap;
    int fLearnTarget = -1;
    bool fLearnAlt = false;

    bool fSessionLoaded = false, fRestoring = false, fSessionDirty = false;
    WindowPlacementState fPlacement {};
    uint64_t fPlacementAt = 0; // when it moved, 0: saved
};

} // namespace pe
