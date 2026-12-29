// Compiled into the formats of our own, never into DPF's (Editor.hpp picks the base by PE_OWN_EDITOR).
#include "host/Window.hpp"
#include "host/Editor.hpp"
#include "Paths.hpp"
#include "PluginTarget.hpp"

#include "Application.hpp"
#if defined(DISTRHO_OS_MAC) || defined(DISTRHO_OS_WINDOWS)
#include "src/ApplicationPrivateData.hpp"
#endif

#ifdef DISTRHO_OS_WINDOWS
#include <windows.h>
#else
#include <climits>
#include <cstdlib>
#include <dlfcn.h>
#endif

START_NAMESPACE_DISTRHO
/// the name DGL opens its application to
class PluginApplication : public DGL_NAMESPACE::Application {
public:
    PluginApplication()
#ifdef PE_STANDALONE_UI
        : Application(true, kTypeClassic)
#else
        : Application(false, kTypeClassic)
#endif
    {
        setClassName(DISTRHO_PLUGIN_BRAND "-" DISTRHO_PLUGIN_NAME);
    }
    /// one round: the system's events and what waits for them. On macOS and Windows the host's loop has handed
    /// the events out already (taking them here too would run its loop inside our timer)
    void round()
    {
#if defined(DISTRHO_OS_MAC) || defined(DISTRHO_OS_WINDOWS)
        pData->triggerIdleCallbacks();
#else
        idle();
#endif
    }
};
END_NAMESPACE_DISTRHO

namespace pe::host {

using EditorApplication = DISTRHO_NAMESPACE::PluginApplication;

/// hands the window's events that are not a widget's to the editor, once that is made
class EditorWindow final : public DGL_NAMESPACE::Window {
public:
    EditorWindow(EditorApplication& app, uintptr_t parent, WindowSize s, double scale)
        : Window(app, parent, s.width, s.height, scale, DISTRHO_UI_USER_RESIZABLE)
    {
    }
    EditorBase* editor = nullptr;

private:
    void onFocus(bool focus, DGL_NAMESPACE::CrossingMode mode) override
    {
        if (editor != nullptr)
            editor->uiFocus(focus, mode);
    }
    void onScaleFactorChanged(double scale) override
    {
        if (editor != nullptr)
            editor->uiScaleFactorChanged(scale);
    }
    void onFileSelected(const char* path) override
    {
        if (editor != nullptr)
            editor->uiFileBrowserSelected(path);
    }
};

namespace {
// the window and the owner the editor under construction belongs to (its constructor takes nothing); main thread
EditorWindow* gWindow = nullptr;
WindowOwner* gOwner = nullptr;
}

EditorBase::EditorBase()
    : NanoTopLevelWidget(*gWindow)
    , fOwner(*gOwner)
    , fResources(gOwner->resources())
{
    Widget::setSize(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT); // until the window tells its own
}

void EditorBase::editParameter(uint32_t index, bool started) { fOwner.editParameter(index, started); }
void EditorBase::setParameterValue(uint32_t index, float value) { fOwner.setParameterValue(index, value); }
void EditorBase::setState(const char* key, const char* value) { fOwner.setState(key, value); }
void EditorBase::sendNote(uint8_t channel, uint8_t key, uint8_t velocity) { fOwner.sendNote(channel, key, velocity); }
double EditorBase::getSampleRate() const { return fOwner.sampleRate(); }
bool EditorBase::openFileBrowser(const FileBrowserOptions& o) { return getWindow().openFileBrowser(o); }

void EditorBase::setSize(uint32_t width, uint32_t height)
{
    bool ratio = false;
    const DGL_NAMESPACE::Size<uint> least = getWindow().getGeometryConstraints(ratio);
    width = std::max(width, least.getWidth());
    height = std::max(height, least.getHeight());
    // while it is made, the host has not asked for its size yet; then the host decides
    if (!fReady || fOwner.requestSize({ width, height }))
        getWindow().setSize(width, height);
}

const char* EditorBase::binary()
{
    static const std::string path = [] {
#if defined(PE_STANDALONE_UI)
        return executablePath();
#elif defined(DISTRHO_OS_WINDOWS)
        HMODULE module = nullptr;
        char name[MAX_PATH] = "";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&gWindow, &module))
            GetModuleFileNameA(module, name, sizeof(name));
        return std::string(name);
#else
        Dl_info info {};
        char full[PATH_MAX] = "";
        if (dladdr((const void*)&gWindow, &info) == 0 || info.dli_fname == nullptr)
            return std::string();
        return std::string(realpath(info.dli_fname, full) != nullptr ? full : info.dli_fname);
#endif
    }();
    return path.c_str();
}

class DglWindow final : public Window, private DGL_NAMESPACE::IdleCallback {
public:
    DglWindow(WindowOwner& owner, uintptr_t parent, double scale)
        : fOwner(owner)
        , fWindow(fApp, parent, scaled(scale), scale)
    {
        if (fWindow.getNativeWindowHandle() == 0)
            return;
        const DGL_NAMESPACE::Window::ScopedGraphicsContext context(fWindow);
        gWindow = &fWindow;
        gOwner = &owner;
        fEditor.reset(createEditor());
        gWindow = nullptr;
        gOwner = nullptr;
        fEditor->fReady = true;
        fWindow.editor = fEditor.get();
    }
    ~DglWindow() override
    {
        stopTimer();
        fWindow.editor = nullptr;
        if (fEditor != nullptr) {
            const DGL_NAMESPACE::Window::ScopedGraphicsContext context(fWindow);
            fEditor.reset();
        }
        fWindow.close(); // a floating one: DGL counts it
    }
    bool good() const { return fEditor != nullptr; }

    void parameterChanged(uint32_t index, float value) override { fEditor->parameterChanged(index, value); }
    void stateChanged(const char* key, const char* value) override { fEditor->stateChanged(key, value); }
    void scaleChanged(double scale) override { fEditor->uiScaleFactorChanged(scale); }
    void idle() override
    {
        fApp.round();
        fEditor->uiIdle();
    }

    WindowSize size() const override { return { fWindow.getWidth(), fWindow.getHeight() }; }
    WindowSize minimumSize() const override
    {
        bool ratio = false;
        const DGL_NAMESPACE::Size<uint> s = const_cast<EditorWindow&>(fWindow).getGeometryConstraints(ratio);
        return { s.getWidth(), s.getHeight() };
    }
    void setSize(WindowSize s) override { fWindow.setSize(s.width, s.height); }
    double scale() const override { return fWindow.getScaleFactor(); }

    uintptr_t handle() const override { return fWindow.getNativeWindowHandle(); }

    void startTimer(uint32_t ms) override
    {
        if (!fTimer)
            fTimer = fWindow.addIdleCallback(this, ms);
    }
    void stopTimer() override
    {
        if (fTimer)
            fWindow.removeIdleCallback(this);
        fTimer = false;
    }

    void setVisible(bool visible) override { fWindow.setVisible(visible); }
    bool visible() const override { return fWindow.isVisible(); }
    void setTitle(const char* title) override { fWindow.setTitle(title); }
    void setTransient(uintptr_t window) override { fWindow.setTransientParent(window); }

    void run() override
    {
        fWindow.show();
        fWindow.focus();
        fRunning = true;
        fApp.addIdleCallback(this);
        fApp.exec();
        fApp.removeIdleCallback(this);
        fRunning = false;
    }
    void quit() override
    {
        fWindow.close();
        fApp.quit();
    }

private:
    void idleCallback() override
    {
        fOwner.idle();
        if (fRunning && !fApp.isQuitting())
            fEditor->uiIdle(); // the events are the loop's
    }
    static WindowSize scaled(double scale)
    {
        const WindowSize s = defaultSize();
        const double k = scale > 0 ? scale : 1.0;
        return { (uint32_t)(s.width * k), (uint32_t)(s.height * k) };
    }

    WindowOwner& fOwner;
    EditorApplication fApp;
    EditorWindow fWindow;
    std::unique_ptr<EditorBase> fEditor;
    bool fTimer = false, fRunning = false;
};

WindowSize Window::defaultSize() { return { DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT }; }

std::unique_ptr<Window> Window::open(WindowOwner& owner, uintptr_t parent, double scale)
{
    auto w = std::make_unique<DglWindow>(owner, parent, scale);
    return w->good() ? std::move(w) : nullptr;
}

} // namespace pe::host
