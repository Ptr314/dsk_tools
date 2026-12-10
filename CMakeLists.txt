cmake_minimum_required(VERSION 3.16)

project(dsk_tools VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Enable Objective-C++ only on macOS
if(APPLE)
    enable_language(OBJCXX)
endif()

# The part that needs no loaders, images, file systems or viewers (dsk_tools/core.h):
# a program that only wants the helpers or the track decoders links this alone
add_library(dsk_tools_core STATIC
    include/dsk_tools/core.h            src/disk_codecs.cpp
                                        src/hfe.cpp
                                        src/rx50.cpp
                                        src/track_formats.cpp
    src/definitions.h
    src/utils.h                         src/utils.cpp
                                        src/errors.cpp
    src/bit_enums.h
    src/host_helpers.h                  src/host_helpers.cpp
    src/charmaps.h                      src/charmaps.cpp
)

add_library(${PROJECT_NAME} STATIC
    include/dsk_tools/dsk_tools.h       src/dsk_tools.cpp
    src/bas_tokens.h
                                        src/agat_charconv.cpp

    src/loaders/loader.h                src/loaders/loader.cpp
    src/loaders/loader_raw.h            src/loaders/loader_raw.cpp
    src/loaders/loader_aim.h            src/loaders/loader_aim.cpp
    src/loaders/loader_hxc_hfe.h        src/loaders/loader_hxc_hfe.cpp
    src/loaders/loader_fil.h            src/loaders/loader_fil.cpp
    src/loaders/loader_nib.h            src/loaders/loader_nib.cpp
    src/loaders/loader_mfm.h            src/loaders/loader_mfm.cpp
    src/loaders/loader_nic.h            src/loaders/loader_nic.cpp
    src/loaders/loader_hxc_mfm.h        src/loaders/loader_hxc_mfm.cpp
    src/loaders/loader_imd.h            src/loaders/loader_imd.cpp

    src/images/disk_image.h             src/images/disk_image.cpp
    src/images/image_agat140.h          src/images/image_agat140.cpp
    src/images/image_agat840.h          src/images/image_agat840.cpp
    src/images/image_agat880.h          src/images/image_agat880.cpp
    src/images/image_fil.h              src/images/image_fil.cpp

    src/writers/writer.h                src/writers/writer.cpp
    src/writers/writer_hxc_hfe.h        src/writers/writer_hxc_hfe.cpp
    src/writers/writer_mfm.h            src/writers/writer_mfm.cpp
    src/writers/writer_hxc_mfm.h        src/writers/writer_hxc_mfm.cpp
    src/writers/writer_raw.h            src/writers/writer_raw.cpp

    src/filesystems/filesystem.h        src/filesystems/filesystem.cpp
    src/filesystems/fs_dos33.h          src/filesystems/fs_dos33.cpp
    src/filesystems/fs_spriteos.h       src/filesystems/fs_spriteos.cpp
    src/filesystems/fs_prodos.h         src/filesystems/fs_prodos.cpp
    src/filesystems/fs_onix.h           src/filesystems/fs_onix.cpp
    src/filesystems/fs_cpm.h            src/filesystems/fs_cpm.cpp
    src/filesystems/fs_fil.h            src/filesystems/fs_fil.cpp
    src/filesystems/fs_host.h           src/filesystems/fs_host.cpp
    src/filesystems/fs_fat.h            src/filesystems/fs_fat.cpp
    src/filesystems/fs_rt11.h           src/filesystems/fs_rt11.cpp
    src/filesystems/fs_files11.h        src/filesystems/fs_files11.cpp
    src/filesystems/rx50_volume.h       src/filesystems/rx50_volume.cpp
    src/filesystems/fs_mkdos.h          src/filesystems/fs_mkdos.cpp

    src/viewers/viewer.h
    src/viewers/viewer_selectors.h
                                        src/viewers/register_viewers.cpp

    src/viewers/viewer_binary.h         src/viewers/viewer_binary.cpp
    src/viewers/viewer_text.h           src/viewers/viewer_text.cpp

    src/viewers/viewer_basic.h          src/viewers/viewer_basic.cpp
    src/viewers/viewer_basic_agat.h     src/viewers/viewer_basic_agat.cpp
    src/viewers/viewer_basic_apple.h    src/viewers/viewer_basic_apple.cpp
    src/viewers/viewer_basic_vector.h    src/viewers/viewer_basic_vector.cpp
    src/viewers/viewer_basic_mbasic.h   src/viewers/viewer_basic_mbasic.cpp
    src/viewers/viewer_basic_bbc.h      src/viewers/viewer_basic_bbc.cpp

    src/viewers/viewer_pics.h           src/viewers/viewer_pics.cpp
    src/viewers/viewer_pics_agat.h
    src/viewers/agat/agat_common.h
    src/viewers/agat/agat_base.h        src/viewers/agat/agat_base.cpp
    src/viewers/agat/agat_16color.h     src/viewers/agat/agat_16color.cpp
    src/viewers/agat/agat_4color.h      src/viewers/agat/agat_4color.cpp
    src/viewers/agat/agat_mono.h        src/viewers/agat/agat_mono.cpp
    src/viewers/agat/agat_apple.h       src/viewers/agat/agat_apple.cpp
    src/viewers/agat/agat_text.h        src/viewers/agat/agat_text.cpp
    src/viewers/agat/agat_fonts.h
    src/viewers/agat/agat_font.h        src/viewers/agat/agat_font.cpp
    src/viewers/agat/agat_font_bft.h    src/viewers/agat/agat_font_bft.cpp
    src/viewers/viewer_pics_vector.h    src/viewers/viewer_pics_vector.cpp
    src/viewers/agat/agat_binary.h      src/viewers/agat/agat_binary.cpp
    src/filesystems/fs_iskra226.h       src/filesystems/fs_iskra226.cpp
    src/viewers/viewer_basic_iskra226.h src/viewers/viewer_basic_iskra226.cpp

    # Detokenizer taken from the Iskra-226 emulator: https://github.com/Ptr314/Iskra-226
    # Do not edit here, re-extract with its tools/detok_min.py instead.
    src/viewers/iskra226/number.h       src/viewers/iskra226/number.cpp
    src/viewers/iskra226/names.h        src/viewers/iskra226/names.cpp
    src/viewers/iskra226/program.h      src/viewers/iskra226/program.cpp
    src/viewers/iskra226/expr.h         src/viewers/iskra226/expr.cpp
    src/viewers/iskra226/byte_source.h  src/viewers/iskra226/byte_source.cpp
    src/viewers/iskra226/detokenize.h   src/viewers/iskra226/detokenize.cpp

    src/converters/converter.h          src/converters/converter.cpp
    src/converters/aim2hfe.h            src/converters/aim2hfe.cpp

)

# Platform-specific compilation settings
if(APPLE)
    # macOS needs to enable Objective-C++ compilation for host_helpers
    set_source_files_properties(src/host_helpers.cpp PROPERTIES LANGUAGE OBJCXX)
    # NSFileManager/NSString; a build without Qt does not bring Foundation in
    target_link_libraries(dsk_tools_core PRIVATE "-framework Foundation")
endif()

if(WIN32)
    # host_helpers removes folders with SHFileOperationW
    target_link_libraries(dsk_tools_core PRIVATE shell32)
endif()

target_link_libraries(${PROJECT_NAME} PUBLIC dsk_tools_core)

# Put every function and every variable into its own section, so that a linker
# with --gc-sections / -dead_strip / /OPT:REF can drop the unused ones
foreach(target dsk_tools_core ${PROJECT_NAME})
    if(MSVC)
        target_compile_options(${target} PRIVATE $<$<CONFIG:Release>:/Gy /Gw>)
    else()
        target_compile_options(${target} PRIVATE $<$<CONFIG:Release>:-ffunction-sections -fdata-sections>)
    endif()
endforeach()

target_include_directories(dsk_tools_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/
)

target_include_directories(${PROJECT_NAME} PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/loaders/
    ${CMAKE_CURRENT_SOURCE_DIR}/src/images/
    ${CMAKE_CURRENT_SOURCE_DIR}/src/writers/
    ${CMAKE_CURRENT_SOURCE_DIR}/src/filesystems/
)

set_source_files_properties(include/dsk_tools/dsk_tools.h PROPERTIES COMPILE_FLAGS "-Wno-unused-include")

option(ENABLE_DSK_TOOLS "Enable command line tools" ON)

if(ENABLE_DSK_TOOLS)
    add_subdirectory(utils)
endif()

option(ENABLE_DSK_TESTS "Build the tests in tools/" OFF)

if(ENABLE_DSK_TESTS)
    enable_testing()
    add_subdirectory(tools)
endif()
