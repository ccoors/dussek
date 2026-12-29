# DGL, the window's drawing library

Copied from DPF, the DISTRHO Plugin Framework (https://github.com/DISTRHO/DPF, ISC, `LICENSE`), at commit
`4238e1c7f0351bbe488d79f0899c540543ac7583` (2025-10-23), unchanged: windows and events (pugl), drawing (NanoVG), the file dialog.
DPF's plugin side is not here; `src/host/` has ours. `cmake/Dgl.cmake` builds it, on Linux, Windows and macOS with OpenGL.

Left out, each behind a switch we never set: Cairo, Vulkan, Haiku, WebAssembly, web views. RtAudio and RtMidi, which came from the same
commit (`distrho/src/jackbridge/`), are in `../rtaudio` and `../rtmidi`.

It stays until the window is drawn by something else (docs/architecture.md, "The plugin"). Do not take a newer version
without reading it whole.
