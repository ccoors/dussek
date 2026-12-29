// DPF's plugin side: holds a pe::host::Plugin and is its Host. The only DSP file that knows DPF.
#include "DistrhoPlugin.hpp"
#include "DistrhoPluginUtils.hpp"
#include "host/Plugin.hpp"
#include "PluginTarget.hpp"
#include "About.hpp"

#include <algorithm>
#include <array>
#include <cstring>

static_assert(pe::host::MidiEvent::kDataSize == DISTRHO_NAMESPACE::MidiEvent::kDataSize, "a short message is copied whole");

START_NAMESPACE_DISTRHO

class DpfPlugin : public Plugin, private pe::host::Host
{
public:
    DpfPlugin()
        : Plugin(pe::host::counts().params, pe::host::counts().programs, pe::host::counts().states)
        , fPlugin(pe::host::createPlugin(*this))
    {
    }

protected:
    const char* getLabel() const override { return pe::identity(pe::kKind).name; }
    const char* getDescription() const override { return pe::identity(pe::kKind).description; }
    const char* getMaker() const override { return pe::kPluginBrand; }
    const char* getHomePage() const override { return pe::kProjectUrl; }
    const char* getLicense() const override { return "AGPL-3.0-or-later"; }
    uint32_t getVersion() const override
    {
        const pe::Version v = pe::pluginVersion(); // plugin/CMakeLists.txt's project version
        return d_version(v.major, v.minor, v.patch);
    }

    void initParameter(uint32_t index, Parameter& p) override
    {
        const pe::host::ParamDesc d = fPlugin->param(index);
        p.hints = (d.automatable ? kParameterIsAutomatable : 0) | (d.integer ? kParameterIsInteger : 0)
            | (d.boolean ? kParameterIsBoolean : 0) | (d.output ? kParameterIsOutput : 0) | (d.hidden ? kParameterIsHidden : 0);
        if (d.group >= 0)
            p.groupId = (uint32_t)d.group;
        p.name = d.name.c_str();
        p.symbol = d.symbol.c_str();
        p.unit = d.unit.c_str();
        p.description = d.description.c_str();
        p.ranges = ParameterRanges(d.def, d.min, d.max);
        if (!d.labels.empty()) {
            p.enumValues.count = (uint8_t)d.labels.size();
            p.enumValues.restrictedMode = true;
            p.enumValues.values = new ParameterEnumerationValue[d.labels.size()]; // DPF deletes them
            for (size_t i = 0; i < d.labels.size(); ++i)
                p.enumValues.values[i] = ParameterEnumerationValue((float)i, d.labels[i].c_str());
        }
    }
    void initPortGroup(uint32_t index, PortGroup& g) override
    {
        if (index >= pe::host::counts().groups)
            return;
        const pe::host::GroupDesc d = fPlugin->group(index);
        g.name = d.name.c_str();
        g.symbol = d.symbol.c_str();
    }
    void initProgramName(uint32_t index, String& name) override { name = fPlugin->programName(index).c_str(); }
    void initState(uint32_t index, State& s) override
    {
        const pe::host::StateDesc d = fPlugin->state(index);
        s.key = d.key.c_str();
        s.defaultValue = d.defaultValue.c_str();
        s.hints = (d.uiOnly ? kStateIsOnlyForUI : 0) | (d.path ? kStateIsFilenamePath : 0);
    }

    void loadProgram(uint32_t index) override { fPlugin->loadProgram(index); }
    String getState(const char* key) const override { return String(fPlugin->getState(key).c_str()); }
    void setState(const char* key, const char* value) override { fPlugin->setState(key, value); }
    float getParameterValue(uint32_t index) const override { return fPlugin->getParameter(index); }
    void setParameterValue(uint32_t index, float value) override { fPlugin->setParameter(index, value); }

    void bufferSizeChanged(uint32_t frames) override { fPlugin->bufferSizeChanged(frames); }
    void sampleRateChanged(double rate) override { fPlugin->sampleRateChanged(rate); }
    void activate() override { fPlugin->activate(); }
    void run(const float** inputs, float** outputs, uint32_t frames, const MidiEvent* events, uint32_t count) override
    {
        // the long messages, which the plugin ignores, take no room; DPF itself hands over at most 512 events
        uint32_t n = 0;
        for (uint32_t i = 0; i < count && n < fEvents.size(); ++i) {
            if (events[i].size > MidiEvent::kDataSize)
                continue;
            fEvents[n].frame = events[i].frame;
            fEvents[n].size = events[i].size;
            std::memcpy(fEvents[n].data, events[i].data, MidiEvent::kDataSize);
            ++n;
        }
        fPlugin->run(inputs, outputs, frames, fEvents.data(), n);
    }

private:
    double sampleRate() const override { return getSampleRate(); }
    uint32_t bufferSize() const override { return getBufferSize(); }
    bool dummy() const override { return isDummyInstance(); }
    void setLatency(uint32_t frames) override { Plugin::setLatency(frames); }
    bool requestParameter(uint32_t index, float value) override
    {
        return canRequestParameterValueChanges() && requestParameterValueChange(index, value);
    }
    std::string resources() const override
    {
        const char* const bundle = getBundlePath();
        const char* const path = bundle != nullptr ? getResourcePath(bundle) : nullptr;
        return path != nullptr ? path : "";
    }

    std::array<pe::host::MidiEvent, 1024> fEvents {}; // audio thread
    std::unique_ptr<pe::host::Plugin> fPlugin;        // last: it calls the functions above until it is gone

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DpfPlugin)
};

Plugin* createPlugin() { return new DpfPlugin(); }

END_NAMESPACE_DISTRHO
