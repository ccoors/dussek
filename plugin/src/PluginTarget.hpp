#pragma once
// A target's own sources (PianoPlugin.cpp, host/Window.cpp, host/standalone/), never pe_common's: the kind
// the target is built as, from its PluginInfo.h (src/plugins/<name>/, on its include path only)
#include "PluginInfo.h"
#include "PluginKind.hpp"

namespace pe {
constexpr PluginKind kKind = PluginKind(PE_PLUGIN_KIND);
static_assert(sameText(PE_PLUGIN_NAME, identity(kKind).name), "PluginInfo.h: the name");
static_assert(sameText(PE_PLUGIN_URI, identity(kKind).uri), "PluginInfo.h: the URI");
static_assert(sameText(PE_PLUGIN_CLAP_ID, identity(kKind).clapId), "PluginInfo.h: the CLAP id");
static_assert(sameText(PE_PLUGIN_BRAND, kPluginBrand), "PluginInfo.h: the maker");
static_assert(PE_PLUGIN_NUM_INPUTS == identity(kKind).audioInputs, "PluginInfo.h: the audio inputs");
}
