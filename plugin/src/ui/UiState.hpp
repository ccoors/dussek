// the UI's own state, kept in the plugin state key "ui" (not a parameter)
#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace pe {
// tab: the panel's tab (Tabs.hpp Tab); diag: 0 collapsed, 1 strip, 2 strip + analysis, 3 strip +
// visualization, 4 analysis alone, 5 visualization alone; the analysis panel's view (0 spectrogram, 1 partials), frequency range (Hz) and dB floor
struct UiState { uint32_t tab = 0; int zoom = 100; int diag = 0; int view = 0; float lo = 27.5f, hi = 16000.0f, floorDb = -90.0f; };
extern const int kZoomSteps[8];
UiState parseUiState(const char* s);
std::string formatUiState(const UiState& s);

/// The scale and standalone window placement kept for the next window: `<config>/window.txt`
/// ("zoom=150", plus x/y/width/height/scale/maximized when known). `config` empty: none known (nothing kept).
struct WindowPlacementState {
    int zoom = 100;
    bool hasBounds = false;
    int x = 0, y = 0;
    uint32_t width = 0, height = 0;
    int scale = 0; // the screen's, in percent, which width and height are pixels of; 0: not known (a file of 0.6.0 or before)
    bool maximized = false;
};
WindowPlacementState parseWindowPlacement(const std::string& text);
std::string formatWindowPlacement(const WindowPlacementState& s);
WindowPlacementState loadWindowPlacement(const std::string& config);
/// the same window on a screen of `scale` percent (its size as it is where the scale is not known)
WindowPlacementState placementAtScale(WindowPlacementState s, int scale);
bool saveWindowPlacement(const std::string& config, const WindowPlacementState& s);
void centerWindowRect(int workLeft, int workTop, int workRight, int workBottom, int winW, int winH, int& outX, int& outY);
void clampWindowRectToWorkArea(int workLeft, int workTop, int workRight, int workBottom, int& x, int& y, uint32_t& w, uint32_t& h);
void applyWindowPlacementToNativeWindow(uintptr_t nativeWindowHandle, const WindowPlacementState& wp);
/// a program's window which grew past its screen's edge is moved back onto it, and made no larger than it (Windows)
void keepNativeWindowOnScreen(uintptr_t nativeWindowHandle);
bool queryWindowPlacementFromNativeWindow(uintptr_t nativeWindowHandle, WindowPlacementState& wp);

int parseSavedZoom(const std::string& text);   // a zoom step, else 100
int loadSavedZoom(const std::string& config);   // 100 without the file
bool saveZoom(const std::string& config, int zoom); // the folder made if missing
/// a new window's: that of the plugin's own state `ui`, empty: the kept one
int openingZoom(const std::string& config, const std::string& ui);
/// a new window's state: the defaults, at the opening zoom
UiState initialUiState(const std::string& config, const std::string& ui = {});
/// Parameters reset by the Reset button (all but the device's own, `isRuntimeParam`).
std::vector<uint32_t> resetParams();
/// The size a zoom step asked for where the screen had no room for it: the next step goes from there (200 % and back)
struct ZoomedOff {
    uint32_t wanted[2] = {}, got[2] = {};
    /// the size to scale: the one asked for while the window still has what it got instead
    void from(uint32_t& w, uint32_t& h) const { if (w == got[0] && h == got[1]) { w = wanted[0]; h = wanted[1]; } }
};
/// Tracks asynchronous size requests made by zoom changes. An unmatched host resize rebases the
/// tracker; unanswered requests expire so later zooms can use the current host size.
class WindowResizeTracker {
public:
    static constexpr uint64_t kExpiryMs = 1000;
    /// Scale the whole window while preserving its logical size, honoring the current minimum.
    uint32_t zoomed(uint32_t actualHeight, double oldScale, double newScale, uint32_t minH, uint64_t nowMs = 0);
    void hostResized(uint32_t reportedHeight, uint64_t nowMs = 0);
    bool pending(uint64_t nowMs = 0) const;
private:
    void requested(uint32_t height, uint64_t nowMs);
    static constexpr int kMax = 8;
    uint32_t fReq[kMax] = {};
    int fCount = 0; // outstanding requests, oldest first
    uint64_t fAt = 0; // when the newest was made
};
}
