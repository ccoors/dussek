# The VST3 and the AudioUnit: our CLAP behind clap-wrapper (third_party/clap-wrapper). Its sources are listed here and
# not built by its own CMake files, which want a newer CMake than the release's container has and write what we
# write ourselves (the bundles, the AudioUnit's plist and entry point).
#   pe_vst3_wrapper   a static library: the wrapper and the VST3 SDK's part it stands on
#   pe_au_wrapper     macOS: Apple's AudioUnitSDK, and what the wrapper's AudioUnit shares
# What is wrong in the wrapper is mended by patches/clap-wrapper/*.patch, on a copy in the build folder: the submodule
# stays as it was released. A patch that no longer applies stops the build.
set(TP ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
set(CLAP_WRAPPER ${CMAKE_CURRENT_BINARY_DIR}/clap-wrapper)
if(NOT EXISTS ${TP}/clap-wrapper/src/wrapasvst3.cpp OR NOT EXISTS ${TP}/vst3sdk/public.sdk/source/main/pluginfactory.cpp)
  message(FATAL_ERROR "clap-wrapper or the VST3 SDK is missing: run `just dpf`")
endif()

file(GLOB _patches CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/patches/clap-wrapper/*.patch)
list(SORT _patches)
file(GLOB_RECURSE _wrapper_files ${TP}/clap-wrapper/src/*)
set(_stamp "")
foreach(f ${_patches} ${_wrapper_files})
  file(SHA256 ${f} _h)
  string(APPEND _stamp ${_h})
endforeach()
string(SHA256 _stamp "${_stamp}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_patches})
set(_done "")
if(EXISTS ${CLAP_WRAPPER}/stamp)
  file(READ ${CLAP_WRAPPER}/stamp _done)
endif()
if(NOT _done STREQUAL _stamp)
  find_package(Git REQUIRED)
  file(REMOVE_RECURSE ${CLAP_WRAPPER})
  file(COPY ${TP}/clap-wrapper/src ${TP}/clap-wrapper/include ${TP}/clap-wrapper/libs ${TP}/clap-wrapper/LICENSE DESTINATION ${CLAP_WRAPPER})
  foreach(f ${_patches})
    # GIT_DIR: a folder that is no repository, else git takes ours and passes over what lies in an ignored folder.
    # --ignore-whitespace: a checkout with Windows' line ends
    execute_process(COMMAND ${CMAKE_COMMAND} -E env GIT_DIR=${CLAP_WRAPPER}/none GIT_WORK_TREE=${CLAP_WRAPPER}
                            ${GIT_EXECUTABLE} apply --ignore-whitespace --whitespace=nowarn ${f}
      WORKING_DIRECTORY ${CLAP_WRAPPER} RESULT_VARIABLE _r ERROR_VARIABLE _e)
    if(NOT _r EQUAL 0)
      message(FATAL_ERROR "clap-wrapper: ${f} does not apply\n${_e}")
    endif()
  endforeach()
  file(WRITE ${CLAP_WRAPPER}/stamp ${_stamp})
endif()

if(APPLE)
  enable_language(OBJC OBJCXX)
  set(_os MAC)
  set(_os_source macos.mm)
  set(_sdk_main macmain.cpp)
elseif(WIN32)
  set(_os WIN)
  set(_os_source windows.cpp)
  set(_sdk_main dllmain.cpp)
else()
  set(_os LIN)
  set(_os_source linux.cpp)
  set(_sdk_main linuxmain.cpp)
endif()

# what both formats take of the wrapper
function(pe_wrapper_common t)
  target_sources(${t} PRIVATE ${CLAP_WRAPPER}/src/clap_proxy.cpp ${CLAP_WRAPPER}/src/detail/shared/sha1.cpp
    ${CLAP_WRAPPER}/src/detail/shared/util.cpp ${CLAP_WRAPPER}/src/detail/clap/fsutil.cpp
    ${CLAP_WRAPPER}/src/detail/clap/preset_discovery.cpp ${CLAP_WRAPPER}/src/detail/os/${_os_source})
  # the CLAP is in the same file: its entry is linked, not looked up
  target_compile_definitions(${t} PUBLIC ${_os}=1 STATICALLY_LINKED_CLAP_ENTRY=1 CLAP_WRAPPER_LOGLEVEL=0 "CLAP_WRAPPER_VERSION=\"0.18.0\"")
  target_include_directories(${t} SYSTEM PUBLIC ${CLAP_WRAPPER}/src ${CLAP_WRAPPER}/include ${CLAP_WRAPPER}/libs/fmt
    ${CLAP_WRAPPER}/libs/psl ${TP}/clap/include)
  if(APPLE)
    target_sources(${t} PRIVATE ${CLAP_WRAPPER}/src/detail/clap/mac_helpers.mm)
    target_compile_definitions(${t} PUBLIC MACOS_USE_STD_FILESYSTEM)
    target_link_libraries(${t} PUBLIC "-framework Foundation" "-framework CoreFoundation" "-framework AppKit")
  endif()
  target_link_libraries(${t} PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
  set_target_properties(${t} PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
  if(CMAKE_COMPILER_IS_GNUCXX)
    target_compile_options(${t} PRIVATE -fno-gnu-unique)
  endif()
endfunction()

if(NOT "vst3" IN_LIST PE_DPF_FORMATS)
  set(_v ${TP}/vst3sdk)
  set(_p ${_v}/public.sdk/source)
  file(GLOB _base ${_v}/base/source/*.cpp ${_v}/base/thread/source/*.cpp ${_p}/common/*.cpp ${_v}/pluginterfaces/base/*.cpp)
  set(_vst ${_p}/vst)
  add_library(pe_vst3_wrapper STATIC EXCLUDE_FROM_ALL ${_base} ${_p}/main/pluginfactory.cpp ${_p}/main/moduleinit.cpp
    ${_vst}/vstinitiids.cpp ${_vst}/vstnoteexpressiontypes.cpp ${_vst}/vstsinglecomponenteffect.cpp ${_vst}/vstaudioeffect.cpp
    ${_vst}/vstcomponent.cpp ${_vst}/vstcomponentbase.cpp ${_vst}/vstbus.cpp ${_vst}/vstparameters.cpp ${_vst}/utility/stringconvert.cpp
    ${CLAP_WRAPPER}/src/wrapasvst3.cpp ${CLAP_WRAPPER}/src/wrapasvst3_entry.cpp
    ${CLAP_WRAPPER}/src/detail/vst3/parameter.cpp ${CLAP_WRAPPER}/src/detail/vst3/plugview.cpp ${CLAP_WRAPPER}/src/detail/vst3/process.cpp
    ${CLAP_WRAPPER}/src/detail/vst3/categories.cpp ${CLAP_WRAPPER}/src/detail/vst3/channelmap.cpp)
  pe_wrapper_common(pe_vst3_wrapper)
  target_compile_definitions(pe_vst3_wrapper PUBLIC RELEASE=1 CLAP_WRAPPER_BUILD_FOR_VST3=1 CLAP_SUPPORTS_ALL_NOTE_EXPRESSIONS=0)
  target_include_directories(pe_vst3_wrapper SYSTEM PUBLIC ${_v} ${_v}/public.sdk ${_v}/pluginterfaces)
  if(WIN32)
    target_link_libraries(pe_vst3_wrapper PUBLIC ole32 shell32 uuid)
  endif()
  # a module's own: what the host calls (a static library's would not be linked in)
  set(PE_VST3_ENTRY ${CLAP_WRAPPER}/src/wrapasvst3_export_entry.cpp ${_p}/main/${_sdk_main})
endif()

if(APPLE AND NOT "au" IN_LIST PE_DPF_FORMATS)
  set(_a ${TP}/AudioUnitSDK)
  if(NOT EXISTS ${_a}/src/AudioUnitSDK/AUBase.cpp)
    message(FATAL_ERROR "Apple's AudioUnitSDK is missing: run `just dpf`")
  endif()
  # the wrapper's build helper writes the entry points here; ours are src/host/au/AuEntry.mm, one per plugin
  file(WRITE ${CLAP_WRAPPER}/generated/generated_entrypoints.hxx "#include \"detail/auv2/auv2_base_classes.h\"\n")
  file(GLOB _sdk ${_a}/src/AudioUnitSDK/*.cpp)
  add_library(pe_au_wrapper STATIC EXCLUDE_FROM_ALL ${_sdk} ${CLAP_WRAPPER}/src/wrapasauv2.cpp
    ${CLAP_WRAPPER}/src/detail/auv2/auv2_shared.mm ${CLAP_WRAPPER}/src/detail/auv2/process.cpp ${CLAP_WRAPPER}/src/detail/auv2/parameter.cpp)
  pe_wrapper_common(pe_au_wrapper)
  target_include_directories(pe_au_wrapper SYSTEM PUBLIC ${_a}/include ${CLAP_WRAPPER}/generated)
  target_link_libraries(pe_au_wrapper PUBLIC "-framework AudioToolbox" "-framework CoreMIDI")
endif()
