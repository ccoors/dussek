# Plugin wrapper: DPF (C++) around the Rust engine (engine/, static library, C ABI).
#   just plugin   (fetches DPF at its pinned commit, configures plugin/build, builds)
cmake_minimum_required(VERSION 3.22)
# macOS: the oldest release the builds run on (libc++'s std::to_chars for floats: 13.3)
set(CMAKE_OSX_DEPLOYMENT_TARGET "13.3" CACHE STRING "the oldest macOS the builds run on")
# macOS: one build for both chips, Apple silicon and Intel (the engine built per chip and joined by lipo);
# -DCMAKE_OSX_ARCHITECTURES=arm64 builds one chip's only. Ignored elsewhere.
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "the chips the macOS builds run on")
# the plugin's version: the hosts' (getVersion) and the About tab's
project(dussek-plugin VERSION 0.6.0 LANGUAGES C CXX)

# the OpenGL UI needs X11 and OpenGL; -DPE_UI=OFF builds the DSP alone (headless servers, LV2 hosts without UI support)
option(PE_UI "Build the OpenGL UI" ON)

set(CMAKE_CXX_STANDARD 17)
# MinGW: its C and C++ runtimes linked in (libstdc++, libgcc, winpthread), so the builds run on a
# Windows without MSYS2; the system's DLLs stay shared (CI checks the imports: platforms.yml)
if(MINGW)
  add_link_options(-static)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/dpf/CMakeLists.txt)
  message(FATAL_ERROR "DPF missing: run `just dpf`")
endif()
add_subdirectory(dpf)

# the engine, built by cargo
find_program(CARGO cargo REQUIRED)
set(ENGINE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../engine)
if(APPLE AND CMAKE_OSX_ARCHITECTURES)
  # macOS: the engine once per chip (rustup target add aarch64-apple-darwin x86_64-apple-darwin), then one
  # library with both (lipo)
  set(_engine_builds "")
  set(_engine_libs "")
  foreach(arch ${CMAKE_OSX_ARCHITECTURES})
    if(arch STREQUAL "arm64")
      set(_triple aarch64-apple-darwin)
    elseif(arch STREQUAL "x86_64")
      set(_triple x86_64-apple-darwin)
    else()
      message(FATAL_ERROR "CMAKE_OSX_ARCHITECTURES: no Rust target for ${arch}")
    endif()
    list(APPEND _engine_builds
      COMMAND ${CMAKE_COMMAND} -E env MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}
              ${CARGO} build --release --lib --target ${_triple} --manifest-path ${ENGINE_DIR}/Cargo.toml)
    list(APPEND _engine_libs ${ENGINE_DIR}/target/${_triple}/release/libdussek.a)
  endforeach()
  set(ENGINE_LIB ${CMAKE_CURRENT_BINARY_DIR}/engine/libdussek.a)
  add_custom_target(engine_cargo
    ${_engine_builds}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/engine
    COMMAND lipo -create ${_engine_libs} -output ${ENGINE_LIB}
    BYPRODUCTS ${ENGINE_LIB}
    USES_TERMINAL
    COMMENT "cargo build (engine: ${CMAKE_OSX_ARCHITECTURES})")
else()
  # cross builds name the Rust target (e.g. -DPE_RUST_TARGET=aarch64-unknown-linux-gnu)
  set(PE_RUST_TARGET "" CACHE STRING "Rust target triple for the engine (empty: host)")
  if(PE_RUST_TARGET)
    set(_engine_target_dir ${ENGINE_DIR}/target/${PE_RUST_TARGET}/release)
    set(_engine_cargo_target --target ${PE_RUST_TARGET})
  else()
    set(_engine_target_dir ${ENGINE_DIR}/target/release)
    set(_engine_cargo_target)
  endif()
  set(ENGINE_LIB ${_engine_target_dir}/${CMAKE_STATIC_LIBRARY_PREFIX}dussek${CMAKE_STATIC_LIBRARY_SUFFIX})
  add_custom_target(engine_cargo
    COMMAND ${CMAKE_COMMAND} -E env MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}
            ${CARGO} build --release --lib ${_engine_cargo_target} --manifest-path ${ENGINE_DIR}/Cargo.toml
    BYPRODUCTS ${ENGINE_LIB}
    USES_TERMINAL
    COMMENT "cargo build (engine)")
endif()
add_library(engine STATIC IMPORTED)
set_target_properties(engine PROPERTIES IMPORTED_LOCATION ${ENGINE_LIB})
if(WIN32)
  # what Rust's standard library links on Windows (cargo rustc -- --print native-static-libs)
  set_property(TARGET engine PROPERTY INTERFACE_LINK_LIBRARIES
    kernel32 advapi32 ntdll userenv ws2_32 bcrypt dbghelp synchronization)
endif()
add_dependencies(engine engine_cargo)
find_package(Threads REQUIRED)
find_library(RT_LIB rt)

# the two plugins, from the same sources: Dussek (the keyboard instruments) and Weidinger (the brass);
# each its own DistrhoPluginInfo.h (src/plugins/<name>/: the name, the IDs, PE_PLUGIN_KIND)
set(PE_PLUGINS dussek weidinger)
# macOS adds an AudioUnit (AUv2: Logic Pro and GarageBand load nothing else)
set(PE_TARGETS jack)
# the plugin formats are ours (src/host/); -DPE_DPF_FORMATS="clap;lv2;vst3;au" builds DPF's in their place, to
# compare the two
set(PE_DPF_FORMATS "" CACHE STRING "formats of our own to build with DPF instead (clap, lv2, vst3, au)")
foreach(f clap lv2 vst3 au)
  if(f IN_LIST PE_DPF_FORMATS)
    list(APPEND PE_TARGETS ${f})
  endif()
endforeach()
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include/clap/clap.h
    OR NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/lv2/include/lv2/core/lv2.h)
  message(FATAL_ERROR "the CLAP or the LV2 headers are missing: run `just dpf`")
endif()
set(PE_UI_ARGS)
if(PE_UI)
  set(PE_UI_ARGS
    UI_TYPE opengl
    FILES_UI src/ui/PianoUI.cpp src/ui/Widgets.cpp src/ui/Panel.cpp src/ui/DiagView.cpp src/ui/DiagPanel.cpp src/ui/VizPanel.cpp src/ui/MicView.cpp)
endif()
foreach(p ${PE_PLUGINS})
  dpf_add_plugin(${p}
    TARGETS ${PE_TARGETS}
    USE_FILE_BROWSER
    ${PE_UI_ARGS}
    FILES_DSP src/host/DpfPlugin.cpp src/PianoPlugin.cpp)
  target_include_directories(${p} PUBLIC src src/plugins/${p})
  target_link_libraries(${p} PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
  # the standalone's `render` command (midi2wav's code through pe_cli), before DPF's main, and
  # StandaloneMain.cpp so Windows standalone builds include WASAPI, ASIO, and DirectSound with
  # runtime audio engine and device selection.
  get_target_property(_jack_sources ${p}-jack SOURCES)
  list(FILTER _jack_sources EXCLUDE REGEX "DistrhoPluginMain\\.cpp$")
  list(APPEND _jack_sources
    "${CMAKE_CURRENT_SOURCE_DIR}/src/StandaloneMain.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/StandaloneCli.cpp")
  set_target_properties(${p}-jack PROPERTIES SOURCES "${_jack_sources}")
  target_include_directories(${p}-jack PRIVATE
    src/asio
    ${CMAKE_CURRENT_SOURCE_DIR}/dpf/distrho/src/jackbridge)
  if(WIN32)
    target_link_libraries(${p}-jack PRIVATE dsound ole32 advapi32 uuid)
  endif()
endforeach()

if(PE_UI)
# each plugin its own DGL, under its own namespace: DPF builds one for every plugin of a build, and its
# Objective-C classes (pugl's window and views, named after DGL_NAMESPACE) are global to a process, so a
# macOS host with Dussek and Weidinger loaded had two of each and used one plugin's for both. The copy takes
# dgl-opengl's sources and settings; Weidinger's UI links it in dgl-opengl's place.
get_target_property(_dgl_sources dgl-opengl SOURCES)
add_library(dgl-opengl-weidinger STATIC ${_dgl_sources})
foreach(prop COMPILE_DEFINITIONS COMPILE_OPTIONS COMPILE_FEATURES INCLUDE_DIRECTORIES LINK_LIBRARIES
             INTERFACE_COMPILE_DEFINITIONS INTERFACE_COMPILE_OPTIONS INTERFACE_INCLUDE_DIRECTORIES
             INTERFACE_LINK_LIBRARIES INTERFACE_LINK_OPTIONS POSITION_INDEPENDENT_CODE
             C_VISIBILITY_PRESET CXX_VISIBILITY_PRESET VISIBILITY_INLINES_HIDDEN)
  get_target_property(_v dgl-opengl ${prop})
  if(NOT _v STREQUAL "_v-NOTFOUND")
    set_property(TARGET dgl-opengl-weidinger PROPERTY ${prop} "${_v}")
  endif()
endforeach()
target_compile_definitions(dgl-opengl PUBLIC DGL_NAMESPACE=DussekDGL)
target_compile_definitions(dgl-opengl-weidinger PUBLIC DGL_NAMESPACE=WeidingerDGL)
foreach(prop LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
  get_target_property(_v weidinger-ui ${prop})
  list(TRANSFORM _v REPLACE "^dgl-opengl$" "dgl-opengl-weidinger")
  list(TRANSFORM _v REPLACE "^\\$<LINK_ONLY:dgl-opengl>$" "$<LINK_ONLY:dgl-opengl-weidinger>")
  set_property(TARGET weidinger-ui PROPERTY ${prop} "${_v}")
endforeach()

# the standalones' window icon, each plugin's (in a host the window is the host's): on X11 DPF sets _NET_WM_ICON
# from the array PianoUI.cpp defines (src/ui/WindowIcon-<name>.inc, from packaging/icon/render.sh; the size its
# length, the same for both), on Windows from the icon resource compiled into each standalone; macOS's app carries
# its own (packaging/macos)
if(UNIX AND NOT APPLE)
  foreach(t dgl-opengl dgl-opengl-weidinger)
    target_compile_definitions(${t} PUBLIC DGL_X11_WINDOW_ICON_NAME=pe_window_icon DGL_X11_WINDOW_ICON_SIZE=21510)
  endforeach()
elseif(WIN32)
  enable_language(RC)
  foreach(t dgl-opengl dgl-opengl-weidinger)
    target_compile_definitions(${t} PUBLIC DGL_WINDOWS_ICON_ID=1)
  endforeach()
  foreach(p ${PE_PLUGINS})
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/generated/WindowIcon-${p}.rc
         "1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/../packaging/icon/${p}.ico\"\n")
    target_sources(${p}-jack PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated/WindowIcon-${p}.rc)
  endforeach()
endif()

endif()

# pure logic shared by the DSP and the UI, and its tests (no window)
add_library(pe_common STATIC src/Autoconnect.cpp src/Catalog.cpp src/Params.cpp src/Ports.cpp src/EngineValues.cpp src/PedalMixer.cpp src/StandaloneAudio.cpp src/ui/About.cpp src/ui/BuildInfo.cpp src/ui/Format.cpp src/ui/Instruments.cpp src/ui/Layout.cpp src/ui/MicMap.cpp src/ui/Spectro.cpp src/ui/Strip.cpp src/ui/StripInteraction.cpp src/ui/Viz.cpp src/ui/Tooltip.cpp src/ui/UiState.cpp src/SharedRegion.cpp src/ui/TelemetryClient.cpp src/ui/CurveEdit.cpp src/ui/FeltEditor.cpp src/ui/NoteHistory.cpp src/MidiMap.cpp src/MidiRoute.cpp src/Morph.cpp src/FileWatch.cpp src/Presets.cpp src/Paths.cpp src/Numbers.cpp src/StateVersion.cpp src/host/SessionText.cpp src/ui/GlCheck.cpp)
target_include_directories(pe_common PUBLIC src src/ui)
# the shipped full presets, each plugin's (presets/dussek/*.dussek-preset, presets/weidinger/*.weidinger-preset),
# embedded as text: Presets.cpp parses them (the files name instruments, which the code may not)
foreach(p ${PE_PLUGINS})
  file(GLOB PE_PRESET_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/presets/${p}/*.${p}-preset)
  list(SORT PE_PRESET_FILES)
  set(PE_PRESET_TEXTS "")
  foreach(f ${PE_PRESET_FILES})
    file(READ ${f} text)
    string(APPEND PE_PRESET_TEXTS "R\"pepreset(${text})pepreset\",\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${f})
  endforeach()
  file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/ShippedPresets-${p}.inc CONTENT "${PE_PRESET_TEXTS}" @ONLY)
endforeach()
target_include_directories(pe_common PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
# the version and the commit for the About tab (BuildInfo.cpp): the commit read at every build
# (cmake/BuildCommit.cmake; "unknown" without git or outside a checkout)
find_package(Git QUIET)
set(PE_COMMIT_HEADER ${CMAKE_CURRENT_BINARY_DIR}/generated/BuildCommit.h)
add_custom_target(pe_build_commit
  COMMAND ${CMAKE_COMMAND} "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}/.." "-DGIT=${GIT_EXECUTABLE}" "-DOUT=${PE_COMMIT_HEADER}"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/BuildCommit.cmake
  BYPRODUCTS ${PE_COMMIT_HEADER}
  VERBATIM)
add_dependencies(pe_common pe_build_commit)
set_source_files_properties(src/ui/BuildInfo.cpp PROPERTIES COMPILE_DEFINITIONS
  "PE_VERSION_MAJOR=${PROJECT_VERSION_MAJOR};PE_VERSION_MINOR=${PROJECT_VERSION_MINOR};PE_VERSION_PATCH=${PROJECT_VERSION_PATCH}")
target_link_libraries(pe_common PUBLIC engine)
target_link_libraries(pe_common PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
set_target_properties(pe_common PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(RT_LIB)
    target_link_libraries(pe_common PUBLIC ${RT_LIB}) # glibc before 2.34 keeps shm_open in librt
endif()
foreach(p ${PE_PLUGINS})
  target_link_libraries(${p} PUBLIC pe_common)
endforeach()

# our own formats: the plugin behind src/host/Plugin.hpp and, with a window, PianoUI.cpp compiled once more on our own
# base (PE_OWN_EDITOR). The rest comes from the static libraries DPF's formats use; what DPF adds there is not referenced.
function(pe_add_window t p)
  target_sources(${t} PRIVATE src/host/Window.cpp src/ui/PianoUI.cpp)
  target_compile_definitions(${t} PRIVATE PE_OWN_EDITOR)
  target_include_directories(${t} PRIVATE dpf/dgl)
  target_link_libraries(${t} PRIVATE ${p}-ui)
endfunction()
# a file a host loads, `folder` in the build's bin/; `symbols`: the lists of what it exports, one per system
function(pe_set_module t folder name symbols)
  set_target_properties(${t} PROPERTIES PREFIX "" OUTPUT_NAME ${name}
    POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/bin/${folder}/$<0:>
    ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/obj/${t}/$<0:>)
  set(symbols ${CMAKE_CURRENT_SOURCE_DIR}/src/host/${symbols})
  if(APPLE)
    target_link_options(${t} PRIVATE "LINKER:-exported_symbols_list,${symbols}.exp")
  elseif(WIN32)
    target_sources(${t} PRIVATE ${symbols}.def)
  else()
    target_link_options(${t} PRIVATE "LINKER:--version-script=${symbols}.version" "LINKER:--no-undefined")
  endif()
  if(CMAKE_COMPILER_IS_GNUCXX)
    target_compile_options(${t} PRIVATE -fno-gnu-unique) # a host can unload the file
  endif()
endfunction()

include(cmake/Wrappers.cmake)
# our CLAP once more, inside a wrapper to another format: `define` names it to ClapPlugin.cpp
function(pe_wrap_clap t p define wrapper)
  add_library(${t} MODULE src/host/clap/ClapPlugin.cpp ${ARGN})
  target_compile_definitions(${t} PRIVATE ${define})
  if(PE_UI)
    target_compile_definitions(${t} PRIVATE PE_CLAP_UI)
    pe_add_window(${t} ${p})
  endif()
  target_link_libraries(${t} PRIVATE ${wrapper} ${p}-dsp pe_common)
endfunction()

foreach(p ${PE_PLUGINS})
  if(NOT "vst3" IN_LIST PE_DPF_FORMATS)
    set(t ${p}-vst3)
    pe_wrap_clap(${t} ${p} PE_WRAPPED_VST3 pe_vst3_wrapper ${PE_VST3_ENTRY})
    if(APPLE)
      pe_set_module(${t} ${p}.vst3/Contents/MacOS ${p} vst3/vst3)
      set_target_properties(${t} PROPERTIES SUFFIX "")
      set(bundle ${CMAKE_CURRENT_BINARY_DIR}/bin/${p}.vst3/Contents)
      set(INFO_PLIST_PROJECT_NAME ${p})
      configure_file(dpf/utils/plugin.bundle/Contents/Info.plist ${bundle}/Info.plist @ONLY)
      file(COPY dpf/utils/plugin.bundle/Contents/PkgInfo DESTINATION ${bundle})
    else()
      dpf__determine_vst3_package_architecture(_arch)
      if(WIN32)
        pe_set_module(${t} ${p}.vst3/Contents/${_arch}-win ${p} vst3/vst3)
        set_target_properties(${t} PROPERTIES SUFFIX ".vst3")
      else()
        pe_set_module(${t} ${p}.vst3/Contents/${_arch}-linux ${p} vst3/vst3)
      endif()
    endif()
  endif()

  if(APPLE AND NOT "au" IN_LIST PE_DPF_FORMATS)
    set(t ${p}-au)
    pe_wrap_clap(${t} ${p} PE_WRAPPED_AU pe_au_wrapper src/host/au/AuEntry.mm src/host/au/AuSession.cpp)
    pe_set_module(${t} ${p}.component/Contents/MacOS ${p} au/au)
    set_target_properties(${t} PROPERTIES SUFFIX "")
    file(READ src/plugins/${p}/DistrhoPluginInfo.h _info)
    foreach(v "AU_NAME;NAME +\"([^\"]+)\"" "AU_MAKER;BRAND +\"([^\"]+)\"" "AU_ID;CLAP_ID +\"([^\"]+)\"" "AU_SUBTYPE;UNIQUE_ID +(....)")
      list(GET v 0 _name)
      list(GET v 1 _pattern)
      string(REGEX MATCH "DISTRHO_PLUGIN_${_pattern}" _ "${_info}")
      set(${_name} "${CMAKE_MATCH_1}")
    endforeach()
    target_compile_definitions(${t} PRIVATE PE_AU_NAME=${AU_NAME})
    set(AU_FILE ${p})
    math(EXPR AU_VERSION "${PROJECT_VERSION_MAJOR} * 65536 + ${PROJECT_VERSION_MINOR} * 256 + ${PROJECT_VERSION_PATCH}")
    configure_file(src/host/au/Info.plist.in ${CMAKE_CURRENT_BINARY_DIR}/bin/${p}.component/Contents/Info.plist @ONLY)
    file(COPY dpf/utils/plugin.bundle/Contents/PkgInfo DESTINATION ${CMAKE_CURRENT_BINARY_DIR}/bin/${p}.component/Contents)
  endif()

  if(NOT "clap" IN_LIST PE_DPF_FORMATS)
    set(t ${p}-clap)
    add_library(${t} MODULE src/host/clap/ClapPlugin.cpp)
    target_include_directories(${t} PRIVATE third_party/clap/include)
    if(PE_UI)
      target_compile_definitions(${t} PRIVATE PE_CLAP_UI)
      pe_add_window(${t} ${p})
    endif()
    target_link_libraries(${t} PRIVATE ${p}-dsp pe_common)
    if(APPLE)
      pe_set_module(${t} ${p}.clap/Contents/MacOS ${p} clap/clap)
      set_target_properties(${t} PROPERTIES SUFFIX "")
      set(bundle ${CMAKE_CURRENT_BINARY_DIR}/bin/${p}.clap/Contents)
      set(INFO_PLIST_PROJECT_NAME ${p})
      configure_file(dpf/utils/plugin.bundle/Contents/Info.plist ${bundle}/Info.plist @ONLY)
      file(COPY dpf/utils/plugin.bundle/Contents/PkgInfo DESTINATION ${bundle})
    else()
      pe_set_module(${t} . ${p} clap/clap)
      set_target_properties(${t} PROPERTIES SUFFIX ".clap")
    endif()
  endif()

  if(NOT "lv2" IN_LIST PE_DPF_FORMATS)
    set(t ${p}-lv2) # the bundle: the sound side, the window's file and what the turtle writer adds
    add_library(${t} MODULE src/host/lv2/Lv2Plugin.cpp)
    pe_set_module(${t} ${p}.lv2 ${p}_dsp lv2/lv2-dsp)
    add_executable(${t}-turtle src/host/lv2/Lv2Turtle.cpp)
    foreach(x ${t} ${t}-turtle)
      target_include_directories(${x} PRIVATE third_party/lv2/include)
      target_link_libraries(${x} PRIVATE ${p}-dsp pe_common)
    endforeach()
    if(PE_UI)
      target_compile_definitions(${t}-turtle PRIVATE PE_LV2_UI)
      add_library(${t}-ui MODULE src/host/lv2/Lv2Ui.cpp)
      target_include_directories(${t}-ui PRIVATE third_party/lv2/include)
      pe_add_window(${t}-ui ${p})
      target_link_libraries(${t}-ui PRIVATE pe_common)
      pe_set_module(${t}-ui ${p}.lv2 ${p}_ui lv2/lv2-ui)
    endif()
    if(APPLE)
      set_target_properties(${t} PROPERTIES SUFFIX ".dylib")
      if(PE_UI)
        set_target_properties(${t}-ui PROPERTIES SUFFIX ".dylib")
      endif()
    endif()
    # a cross build runs it through CMAKE_CROSSCOMPILING_EMULATOR
    add_custom_command(TARGET ${t} POST_BUILD
      COMMAND ${t}-turtle ${CMAKE_CURRENT_BINARY_DIR}/bin/${p}.lv2 ${p} $<TARGET_FILE_SUFFIX:${t}>
      VERBATIM)
    add_dependencies(${t} ${t}-turtle)
  endif()
endforeach()

enable_testing()
# the Copy CLI line for named controls, for site/render.py (not shipped: outside bin/)
add_executable(settings_line tools/settings_line.cpp)
target_link_libraries(settings_line PRIVATE pe_common)

# offline hosts for the tests (not shipped: outside bin/), each where what it needs is there: the headers
# (submodules in third_party/), lilv for LV2's. tests/sessions/check.py runs them.
# Not in a cross build: they run on the machine that builds, and pkg-config finds that one's lilv
set(PE_TEST_HOSTS_DEFAULT ON)
if(CMAKE_CROSSCOMPILING)
  set(PE_TEST_HOSTS_DEFAULT OFF)
endif()
option(PE_TEST_HOSTS "Build the offline hosts the session tests use" ${PE_TEST_HOSTS_DEFAULT})
if(PE_TEST_HOSTS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include/clap/clap.h)
  foreach(p ${PE_PLUGINS})
    add_executable(${p}-presets tools/presets.cpp src/host/clap/ClapPlugin.cpp)
    target_include_directories(${p}-presets PRIVATE third_party/clap/include)
    target_compile_definitions(${p}-presets PRIVATE PE_WRAPPED_AU)
    target_link_libraries(${p}-presets PRIVATE ${p}-dsp pe_common)
  endforeach()
  add_executable(claphost tools/claphost.cpp)
  target_include_directories(claphost PRIVATE third_party/clap/include)
  target_link_libraries(claphost PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
  if(PE_UI AND UNIX AND NOT APPLE)
    find_package(X11)
    if(X11_FOUND)
      target_compile_definitions(claphost PRIVATE PE_HOST_X11)
      target_link_libraries(claphost PRIVATE X11::X11)
    endif()
  endif()
endif()
set(VST3_SDK ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3sdk)
set(PE_VST3_HOST_DEFAULT OFF)
if(UNIX AND NOT APPLE)
  set(PE_VST3_HOST_DEFAULT ON)
endif()
option(PE_VST3_HOST "Build the offline VST3 host the session tests use (tools/vst3host.cpp)" ${PE_VST3_HOST_DEFAULT})
if(PE_TEST_HOSTS AND PE_VST3_HOST AND EXISTS ${VST3_SDK}/public.sdk/source/vst/hosting/module.h)
  if(APPLE)
    enable_language(OBJCXX)
    set(module_source module_mac.mm)
    set_source_files_properties(${VST3_SDK}/public.sdk/source/vst/hosting/module_mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  elseif(WIN32)
    set(module_source module_win32.cpp)
  else()
    set(module_source module_linux.cpp)
  endif()
  set(hosting ${VST3_SDK}/public.sdk/source/vst/hosting)
  add_executable(vst3host tools/vst3host.cpp
    ${hosting}/${module_source} ${hosting}/module.cpp ${hosting}/hostclasses.cpp ${hosting}/pluginterfacesupport.cpp
    ${hosting}/eventlist.cpp ${hosting}/parameterchanges.cpp ${VST3_SDK}/public.sdk/source/common/commoniids.cpp
    ${VST3_SDK}/public.sdk/source/vst/utility/stringconvert.cpp ${VST3_SDK}/public.sdk/source/vst/vstinitiids.cpp
    ${VST3_SDK}/public.sdk/source/common/memorystream.cpp ${VST3_SDK}/public.sdk/source/common/commonstringconvert.cpp
    ${VST3_SDK}/pluginterfaces/base/coreiids.cpp ${VST3_SDK}/pluginterfaces/base/funknown.cpp
    ${VST3_SDK}/pluginterfaces/base/ustring.cpp ${VST3_SDK}/pluginterfaces/base/conststringtable.cpp)
  target_include_directories(vst3host SYSTEM PRIVATE ${VST3_SDK})
  target_compile_definitions(vst3host PRIVATE $<IF:$<CONFIG:Debug>,DEVELOPMENT=1,RELEASE=1>)
  target_link_libraries(vst3host PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
  if(PE_UI AND UNIX AND NOT APPLE)
    find_package(X11)
    if(X11_FOUND)
      target_compile_definitions(vst3host PRIVATE PE_HOST_X11)
      target_link_libraries(vst3host PRIVATE X11::X11)
    endif()
  endif()
  if(APPLE)
    target_link_libraries(vst3host PRIVATE "-framework Cocoa" "-framework CoreFoundation")
  elseif(WIN32)
    target_link_libraries(vst3host PRIVATE ole32 shell32)
  endif()
endif()
if(PE_TEST_HOSTS AND APPLE)
  add_executable(austate tools/austate.cpp)
  target_link_libraries(austate PRIVATE "-framework AudioToolbox" "-framework CoreFoundation")
endif()
if(PE_TEST_HOSTS AND UNIX AND NOT APPLE)
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(LILV QUIET lilv-0)
  endif()
  if(LILV_FOUND)
    add_executable(lv2render tools/lv2render.c)
    target_include_directories(lv2render PRIVATE ${LILV_INCLUDE_DIRS})
    target_link_directories(lv2render PRIVATE ${LILV_LIBRARY_DIRS})
    target_link_libraries(lv2render PRIVATE ${LILV_LIBRARIES})
    add_executable(lv2host tools/lv2host.cpp)
    target_include_directories(lv2host PRIVATE ${LILV_INCLUDE_DIRS})
    target_link_directories(lv2host PRIVATE ${LILV_LIBRARY_DIRS})
    target_link_libraries(lv2host PRIVATE Threads::Threads ${LILV_LIBRARIES} ${CMAKE_DL_LIBS})
    find_package(X11)
    if(PE_UI AND X11_FOUND)
      target_compile_definitions(lv2host PRIVATE PE_HOST_X11)
      target_link_libraries(lv2host PRIVATE X11::X11)
    endif()
  endif()
endif()

add_executable(ui_tests tests/ui_tests.cpp)
target_include_directories(ui_tests PRIVATE tests)
target_link_libraries(ui_tests PRIVATE pe_common)
target_compile_definitions(ui_tests PRIVATE PE_INSTRUMENTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../instruments")
target_compile_definitions(ui_tests PRIVATE PE_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
add_test(NAME ui_tests COMMAND ui_tests)

# the DSP side through its own interface (src/host/Plugin.hpp), as Dussek, without a plugin format
add_executable(dsp_tests tests/dsp_tests.cpp src/PianoPlugin.cpp)
target_include_directories(dsp_tests PRIVATE tests src/plugins/dussek)
target_link_libraries(dsp_tests PRIVATE pe_common)
target_compile_definitions(dsp_tests PRIVATE PE_INSTRUMENTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../instruments")
target_compile_definitions(dsp_tests PRIVATE PE_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
add_test(NAME dsp_tests COMMAND dsp_tests)

if(PE_UI)
  foreach(p ${PE_PLUGINS})
    target_link_libraries(${p}-ui PUBLIC pe_common)
  endforeach()
endif()
