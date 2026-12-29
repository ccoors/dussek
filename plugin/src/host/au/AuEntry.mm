// The AudioUnit's own part of its file: what macOS calls (PluginAUFactory, named in Info.plist) and the window's class.
// clap-wrapper's build helper writes the same for a CLAP it opens; ours is known, so it stands here.
// PE_AU_NAME: the plugin (an Objective-C class has one name in a whole process, and a host may hold both plugins).
#include "PluginTarget.hpp"
#include "detail/auv2/auv2_base_classes.h"

struct PluginAU : free_audio::auv2_wrapper::WrapAsAUV2 {
    explicit PluginAU(AudioComponentInstance ci)
        : WrapAsAUV2(pe::identity(pe::kKind).name, pe::identity(pe::kKind).clapId, 0, ci)
    {
    }
};
AUSDK_COMPONENT_ENTRY(ausdk::AUMusicDeviceFactory, PluginAU);

#ifdef PE_CLAP_UI

#define PE_JOIN_(a, b) a##b
#define PE_JOIN(a, b) PE_JOIN_(a, b)
#define PE_AU_VIEW PE_JOIN(PE_AU_NAME, AudioUnitView)
#define CLAP_WRAPPER_COCOA_CLASS_NSVIEW PE_JOIN(PE_AU_VIEW, _nsview)
#define CLAP_WRAPPER_COCOA_CLASS PE_AU_VIEW
#define CLAP_WRAPPER_TIMER_CALLBACK PE_JOIN(PE_AU_VIEW, _timer)
#define CLAP_WRAPPER_FILL_AUCV PE_JOIN(PE_AU_VIEW, _fill)
#define CLAP_WRAPPER_EDITOR_NAME "Editor"
#include "detail/auv2/wrappedview.asinclude.mm"

bool fillAudioUnitCocoaView(AudioUnitCocoaViewInfo* info, std::shared_ptr<Clap::Plugin> plugin)
{
    return plugin->_ext._gui != nullptr && CLAP_WRAPPER_FILL_AUCV(info);
}

#else

bool fillAudioUnitCocoaView(AudioUnitCocoaViewInfo*, std::shared_ptr<Clap::Plugin>) { return false; }

#endif
