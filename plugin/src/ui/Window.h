/* The egui window's C interface (plugin/window; the trial, PE_EGUI). The C++ side says what is shown, the window
 * draws it and keeps the player's edits in a queue. On X11 the window runs on a thread of its own: everything here
 * is called on the plugin's main thread, but `format`, which is called on the window's and reads constant tables. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum PeRowKind { PE_ROW_SLIDER, PE_ROW_SWITCH, PE_ROW_MENU };
enum PeRowPlace { PE_ROW_HEADER, PE_ROW_TAB };
typedef struct PeRow {
    uint32_t id, kind, place;
    const char *name, *tip;
    float value, min, max, def;
    bool integer;
    const char* const* labels; /* a menu's, `value` counting from `min` */
    const char* const* groups; /* the labels' headings, or null */
    uint32_t count;
} PeRow;

enum PeEditKind { PE_EDIT_BEGIN, PE_EDIT_VALUE, PE_EDIT_END, PE_EDIT_TEXT };
typedef struct PeEdit {
    uint32_t kind, id;
    float value;
    char text[128]; /* typed */
} PeEdit;

typedef struct PeWindow PeWindow;
typedef struct PeWindowSetup {
    const char* title;
    uintptr_t parent; /* 0: floating */
    double scale;     /* the host's, 0: the system's */
    uint32_t width, height, min_width, min_height; /* at a scale of 1 */
    void (*format)(uint32_t id, float value, char* out, size_t size);
} PeWindowSetup;

PeWindow* pe_window_open(const PeWindowSetup* s); /* null: no window can be made; not shown yet */
void pe_window_close(PeWindow* w);
void pe_window_show(PeWindow* w, bool shown);
bool pe_window_is_open(const PeWindow* w); /* false: the player closed it */
void pe_window_rows(PeWindow* w, const PeRow* rows, size_t count);
bool pe_window_next(PeWindow* w, PeEdit* out);
void pe_window_size(const PeWindow* w, uint32_t* width, uint32_t* height, double* scale); /* pixels */
void pe_window_resize(PeWindow* w, uint32_t width, uint32_t height);
void pe_window_scale(PeWindow* w, double scale);
uintptr_t pe_window_handle(const PeWindow* w);
/* a size the window took by itself: the host makes room */
bool pe_window_asks_size(PeWindow* w, uint32_t* width, uint32_t* height);

#ifdef __cplusplus
}
#endif
