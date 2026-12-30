/* What passes between the window (plugin/window, Rust) and what it stands for (WindowModel, C++): what is shown goes in as
 * items (the rows, menus, buttons) and a scene (what the drawings need), what the player does comes out as edits. */
#pragma once
#include "dussek.h"

#ifdef __cplusplus
extern "C" {
#endif

/* a drawing (the velocity curve, the felt, the morph's pad) stands where its item does */
enum PeItemKind { PE_ITEM_HEADING, PE_ITEM_SLIDER, PE_ITEM_SWITCH, PE_ITEM_MENU, PE_ITEM_CHIPS, PE_ITEM_BUTTON, PE_ITEM_TEXT, PE_ITEM_DRAWING };
/* the drawing's rows stay beside the drawing: in a narrow window both head the Mics tab */
enum PeItemPlace { PE_AT_HEADER, PE_AT_DRAWING, PE_AT_TAB };
enum PeTextStyle { PE_TEXT_PLAIN, PE_TEXT_TITLE, PE_TEXT_DIM };

/* an entry of a menu, a chip, a row's small button. Its code means the same entry as long as the window lives: one picked
 * from a list that has changed since is still that entry, or none */
typedef struct PeChoice {
    const char *text, *group, *tip; /* group: its heading in the menu; both may be null */
    const char* asks;               /* not null: a text is typed first, starting with this one, and comes as PE_EDIT_TEXT */
    int32_t code;
    bool chosen, stays_open;        /* stays_open: the menu does, once it is picked */
    bool steps;                     /* a value: an arrow key chooses it on the closed menu */
} PeChoice;

typedef struct PeItem {
    uint32_t id, kind, place;
    const char *name, *title, *tip, *gestures; /* title, tip and gestures: the tooltip's three parts, or null */
    const char *text;          /* shown as the value (a menu's always, a slider's where the formatted one does not do), or null */
    const char *tag;           /* a tied control's "CC 7", or null */
    float value, min, max, def; /* PE_ITEM_TEXT: value is a PeTextStyle; with a text it is a name and a value */
    bool integer, waiting;     /* waiting: for MIDI learn */
    const PeChoice* choices;   /* a menu's, the chips'; a PE_ITEM_BUTTON with some is a row, they its buttons */
    uint32_t choice_count;
    const PeChoice* learn;     /* the right-click's menu */
    uint32_t learn_count;
} PeItem;

/* what is no row */
typedef struct PeScene {
    uint32_t tab;
    const char* const* tab_names;
    const uint32_t* tab_ids;
    uint32_t tab_count;
    uint32_t diag, view; /* the diagnostics (0–5: UiState.hpp's), the analysis' view */
    float lo, hi, floor_db;
    int32_t zoom;
    uint32_t body, mic_position;
    float mic_distance, mic_spacing_cm, lid; /* lid: pe_mic_geometry's */
    PeMicSetup mic_setup;
    PeBellPose bell;
    uint32_t mute; /* pe_mute_outline's kind, 0: none in a bell */
    const char *curve, *felt; /* the states' texts */
    const PeFeltKeys* felt_shipped; /* null: not read */
    bool felt_unreadable, felt_original, building;
    const char* const* morph_names;
    const float* morph_weights;
    uint32_t morph_count;
    float morph_x, morph_y;
    float key_words[8], pedal, sostenuto, soft, detail, concert_pitch;
    bool has_pedal, has_sostenuto, has_soft;
    int32_t recorded_lo, recorded_hi, plays_lo, plays_hi;
    bool reversed_keys, bars, viz_offered, partials_offered, working;
    uint32_t token; /* the telemetry's region, 0: none */
} PeScene;

/* the items the window knows by themselves */
typedef struct PeIds {
    uint32_t instrument, volume, panic, menu;
    uint32_t mic_position, mic_distance, mic_spacing, mic_lx, mic_l_pattern, mic_wall, mic_first, mic_last;
    uint32_t morph_x, morph_y, morph_pad, morph_add;
    uint32_t pedal, sostenuto, soft;
    uint32_t felt, felt_original, curve, detail, detail_param;
    uint32_t tab_touch, tab_felt, tab_mics, tab_morph, tab_about; /* tabs */
    uint32_t param_count;
} PeIds;

enum PeEditKind {
    PE_EDIT_BEGIN,  /* a control is taken in hand */
    PE_EDIT_VALUE,  /* alone, or between the two */
    PE_EDIT_END,
    PE_EDIT_TEXT,   /* typed: a value, or what a choice asked for (its code) */
    PE_EDIT_CHOICE, /* code: the choice's */
    PE_EDIT_LEARN,  /* code: the choice's */
    PE_EDIT_PRESS,
    PE_EDIT_STATE,  /* text: "velocity_curve=…", "felt=…" */
    PE_EDIT_TAB,    /* id: the tab */
    PE_EDIT_DIAG,   /* id: a PeDiagSetting */
    PE_EDIT_NOTE,   /* id: the key (0–127), value: the velocity, 0 released */
    PE_EDIT_FILE    /* id: what pe_window_browse was asked with, text: the path, empty: none chosen */
};
/* a span's PE_DIAG_LO is followed by its PE_DIAG_HI */
enum PeDiagSetting { PE_DIAG_LEVEL, PE_DIAG_VIEW, PE_DIAG_LO, PE_DIAG_HI, PE_DIAG_FLOOR };
typedef struct PeEdit {
    uint32_t kind, id;
    float value;
    int32_t code;
    const char* text; /* until the next call; never null */
} PeEdit;

#ifdef __cplusplus
}
#endif
