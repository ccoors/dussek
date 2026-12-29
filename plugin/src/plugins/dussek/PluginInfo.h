#pragma once

// the name, the maker and the IDs, under ccoors.de: fixed from the first release on (a host finds a
// saved session's plugin by them)
#define PE_PLUGIN_BRAND   "Christian Friedrich Coors"
#define PE_PLUGIN_NAME    "Dussek"
#define PE_PLUGIN_URI     "https://ccoors.de/plugins/dussek"
#define PE_PLUGIN_CLAP_ID "de.ccoors.dussek"
#define PE_PLUGIN_KIND         0 // pe::Kind::Keys (PluginKind.hpp)

#define PE_PLUGIN_BRAND_ID  Ccrs
#define PE_PLUGIN_UNIQUE_ID Dsek

#define PE_UI_USER_RESIZABLE       1
#define PE_UI_DEFAULT_WIDTH        900
#define PE_UI_DEFAULT_HEIGHT       624 // the controls' 600 + the diagnostics' header row (24)
#define PE_PLUGIN_NUM_INPUTS       2
#define PE_PLUGIN_NUM_OUTPUTS      2

#define PE_PLUGIN_LV2_CATEGORY    "lv2:InstrumentPlugin"
#define PE_PLUGIN_VST3_CATEGORIES "Instrument|Piano"
#define PE_PLUGIN_CLAP_FEATURES   "instrument", "synthesizer", "stereo"
