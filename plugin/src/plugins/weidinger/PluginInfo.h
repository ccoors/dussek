#pragma once

// Weidinger, the brass's plugin (the same sources as Dussek's): the name, the maker and the IDs, under
// ccoors.de, fixed from its first release on (a host finds a saved session's plugin by them)
#define PE_PLUGIN_BRAND   "Christian Friedrich Coors"
#define PE_PLUGIN_NAME    "Weidinger"
#define PE_PLUGIN_URI     "https://ccoors.de/plugins/weidinger"
#define PE_PLUGIN_CLAP_ID "de.ccoors.weidinger"
#define PE_PLUGIN_KIND         1 // pe::Kind::Winds (PluginKind.hpp)

#define PE_PLUGIN_BRAND_ID  Ccrs
#define PE_PLUGIN_UNIQUE_ID Wdgr

#define PE_UI_USER_RESIZABLE       1
#define PE_UI_DEFAULT_WIDTH        900
#define PE_UI_DEFAULT_HEIGHT       624 // the controls' 600 + the diagnostics' header row (24)
#define PE_PLUGIN_NUM_INPUTS       0 // a bell hears no input (Dussek's strings do)
#define PE_PLUGIN_NUM_OUTPUTS      2

#define PE_PLUGIN_LV2_CATEGORY    "lv2:InstrumentPlugin"
#define PE_PLUGIN_VST3_CATEGORIES "Instrument|Synth"
#define PE_PLUGIN_CLAP_FEATURES   "instrument", "synthesizer", "stereo"
