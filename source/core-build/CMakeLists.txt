cmake_minimum_required(VERSION 3.24)
project(MakyouGenesisCore LANGUAGES C)

set(GENESIS_SOURCE "" CACHE PATH "Patched Genesis Plus GX source root")
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
set(core "${GENESIS_SOURCE}/core")
set(binding "${GENESIS_SOURCE}/libretro")
set(common "${binding}/libretro-common")
set(zlib "${binding}/deps/zlib-1.2.11")

set(core_dirs "${core}" "${core}/z80" "${core}/m68k" "${core}/ntsc"
    "${core}/sound" "${core}/sound/minimp3" "${core}/input_hw"
    "${core}/cd_hw" "${core}/cart_hw" "${core}/cart_hw/svp")
foreach(dir IN LISTS core_dirs)
    file(GLOB sources CONFIGURE_DEPENDS "${dir}/*.c")
    list(APPEND core_sources ${sources})
endforeach()

set(common_sources
    streams/file_stream.c streams/file_stream_transforms.c
    compat/fopen_utf8.c compat/compat_snprintf.c compat/compat_strl.c
    compat/compat_strcasestr.c compat/compat_posix_string.c encodings/encoding_utf.c
    file/file_path.c file/retro_dirent.c lists/string_list.c lists/dir_list.c
    memmap/memalign.c string/stdstring.c vfs/vfs_implementation.c)
list(TRANSFORM common_sources PREPEND "${common}/")

add_library(genesis_plus_gx_libretro SHARED
    ${core_sources} ${common_sources} "${binding}/libretro.c"
    "${zlib}/adler32.c" "${zlib}/crc32.c" "${zlib}/inffast.c"
    "${zlib}/inflate.c" "${zlib}/inftrees.c" "${zlib}/zutil.c")
target_include_directories(genesis_plus_gx_libretro PRIVATE
    ${core_dirs} "${binding}" "${common}/include" "${zlib}")
target_compile_definitions(genesis_plus_gx_libretro PRIVATE
    _CRT_SECURE_NO_WARNINGS _WINDOWS _USRDLL HAVE_STDINT_H HAVE_LROUND
    HAVE_ZLIB __LIBRETRO__ LSB_FIRST BYTE_ORDER=LITTLE_ENDIAN
    "INLINE=static __inline" USE_16BPP_RENDERING FRONTEND_SUPPORTS_RGB565
    M68K_OVERCLOCK_SHIFT=20 Z80_OVERCLOCK_SHIFT=20 HAVE_YM3438_CORE HAVE_OPLL_CORE)
target_compile_options(genesis_plus_gx_libretro PRIVATE /W0 /utf-8)
set_target_properties(genesis_plus_gx_libretro PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
