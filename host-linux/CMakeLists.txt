cmake_minimum_required(VERSION 3.20)
project(desk2xr-host LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(JPEG REQUIRED)
find_package(Threads REQUIRED)

pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0 glib-2.0 gobject-2.0 gio-unix-2.0)
pkg_check_modules(AVCODEC REQUIRED IMPORTED_TARGET libavcodec libavutil libswscale)
pkg_check_modules(PULSE QUIET IMPORTED_TARGET libpulse-simple libpulse)
pkg_check_modules(QRENCODE QUIET IMPORTED_TARGET libqrencode)
pkg_check_modules(LIBVA QUIET IMPORTED_TARGET libva libva-drm)
pkg_check_modules(LIBDRM QUIET IMPORTED_TARGET libdrm)

add_executable(desk2xr-host
    src/main.cpp
    src/config.cpp
    src/watchdog.cpp
    src/input_crypto.cpp
    src/discovery.cpp
    src/mutter_backend.cpp
    src/video_encoder.cpp
    src/audio_pipeline.cpp
    src/clipboard_sync.cpp
    src/gamepad_uinput.cpp
    src/uhid_adb.cpp
    src/kb_bridge.cpp
    src/updater.cpp
    src/gui_linux.cpp
    src/xr_media_hub_linux.cpp
    src/http_server.cpp
    src/self_test.cpp
)

target_include_directories(desk2xr-host PRIVATE src ../host-common ${JPEG_INCLUDE_DIRS})
target_compile_options(desk2xr-host PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)

target_link_libraries(desk2xr-host PRIVATE
    PkgConfig::PIPEWIRE
    PkgConfig::GIO
    PkgConfig::AVCODEC
    OpenSSL::SSL
    OpenSSL::Crypto
    ${JPEG_LIBRARIES}
    Threads::Threads
)

if(PULSE_FOUND)
    target_compile_definitions(desk2xr-host PRIVATE HAVE_PULSE=1)
    target_link_libraries(desk2xr-host PRIVATE PkgConfig::PULSE)
endif()

if(QRENCODE_FOUND)
    target_compile_definitions(desk2xr-host PRIVATE HAVE_QRENCODE=1)
    target_link_libraries(desk2xr-host PRIVATE PkgConfig::QRENCODE)
endif()

if(LIBVA_FOUND AND LIBDRM_FOUND)
    target_compile_definitions(desk2xr-host PRIVATE HAVE_VAAPI=1)
    target_link_libraries(desk2xr-host PRIVATE PkgConfig::LIBVA PkgConfig::LIBDRM)
endif()
