/* The window (plugin/window, in Rust on egui) as its C interface. What is shown goes in, the player's edits wait in a queue.
 * On X11 the window runs on a thread of its own: everything here is called on the plugin's main thread, but the setup's
 * functions, which are called on the window's. */
#pragma once
#include "WindowItems.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PeWindow PeWindow;
/* the engine's telemetry for the panel that is open */
typedef struct PeReader {
    void* self;
    bool (*open)(void* self, uint32_t token); /* the engine writes until 0 closes it; false: no such region */
    bool (*frame)(void* self, PeTelemetryFrame* out); /* the newest, once */
    size_t (*audio)(void* self, float* stereo, size_t frames); /* since the last call */
    uint32_t (*dropped)(void* self);
} PeReader;
typedef struct PeWindowSetup {
    const char* title;
    const char* class_name; /* X11's WM_CLASS: a desktop file finds its window by it */
    bool program; /* a program's own window, with its icon; else a host's or a dialog of one */
    const unsigned long* icon; /* X11: _NET_WM_ICON's value */
    size_t icon_count;
    uintptr_t parent; /* 0: floating */
    double scale;     /* the host's, 0: the system's */
    uint32_t width, height, min_width, min_height; /* at a scale of 1 */
    uint32_t bottom; /* kept free there, at a scale of 1 (a host's own handle) */
    PeIds ids;
    void (*format)(uint32_t id, float value, char* out, size_t size); /* reads constant tables */
    PeReader reader;
} PeWindowSetup;

PeWindow* pe_window_open(const PeWindowSetup* s); /* null: no window can be made; not shown yet */
void pe_window_close(PeWindow* w);
void pe_window_show(PeWindow* w, bool shown);
void pe_window_title(PeWindow* w, const char* title);
void pe_window_owner(PeWindow* w, uintptr_t owner); /* a floating one stays above it */
bool pe_window_is_open(const PeWindow* w); /* false: the player closed it */
void pe_window_items(PeWindow* w, const PeItem* items, size_t count);
void pe_window_scene(PeWindow* w, const PeScene* scene);
bool pe_window_next(PeWindow* w, PeEdit* out);
void pe_window_note(PeWindow* w, const char* title, const char* body, uint32_t item, uint32_t ms); /* a short message at an item */
void pe_window_played(PeWindow* w, const uint8_t* velocities, size_t n); /* note-ons the engine heard since the last call */
void pe_window_copy(PeWindow* w, const char* text); /* to the clipboard */
void pe_window_browse(PeWindow* w, uint32_t id, const char* title, const char* folder); /* answered by a PE_EDIT_FILE; one at a time */
void pe_window_size(const PeWindow* w, uint32_t* width, uint32_t* height, double* scale); /* pixels */
void pe_window_resize(PeWindow* w, uint32_t width, uint32_t height);
void pe_window_scale(PeWindow* w, double scale);
uintptr_t pe_window_handle(const PeWindow* w);
/* a size the window took by itself: the host makes room */
bool pe_window_asks_size(PeWindow* w, uint32_t* width, uint32_t* height);
/* the structs' sizes on the window's side (PeChoice, PeItem, PeScene, PeIds, PeEdit, PeWindowSetup); returns how many */
size_t pe_window_struct_sizes(size_t* out, size_t n);

#ifdef __cplusplus
}
#endif
