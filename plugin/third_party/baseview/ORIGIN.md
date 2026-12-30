# baseview 0.4.2

The windows of the plugins' interface: the crate as released on crates.io (`baseview-0.4.2.crate`,
SHA-256 5d74c34d835411d7fcc30896cd37d28f0f6f11415ac116898546c6e019762a7d), without its
`.crate` bookkeeping and formatter settings. MIT or Apache 2.0.

Nothing here is changed: what is wrong is mended by `plugin/patches/baseview/*.patch`, on the copy CMake makes in
`plugin/window/baseview` (`plugin/cmake/PatchedCopy.cmake`).
