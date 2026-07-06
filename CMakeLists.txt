cmake_minimum_required(VERSION 3.20)
project(yopp VERSION 0.1.0 LANGUAGES CXX)

option(YOPP_BUILD_EXAMPLES "Build yopp example apps" ON)
option(YOPP_BUILD_TOOLS "Build the yopp CLI" ON)

add_library(yopp STATIC
  src/graphics/canvas.cpp
  src/ui/view.cpp
  src/ui/widgets.cpp
  src/ui/animation.cpp
  src/app/app.cpp
  src/term/terminal.cpp
)
target_compile_features(yopp PUBLIC cxx_std_20)
target_include_directories(yopp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# Platform backend — exactly one is compiled in.
if(WIN32)
  target_sources(yopp PRIVATE
    src/platform/win32/win32_platform.cpp
    src/platform/win32/win32_dispatch.cpp
    src/platform/win32/win32_http.cpp
    src/platform/win32/win32_services.cpp
    src/platform/win32/win32_image.cpp
    src/platform/win32/win32_dialogs.cpp
    src/platform/win32/win32_tray.cpp
    src/platform/win32/win32_pty.cpp
    src/platform/win32/win32_gpu_canvas.cpp
  )
  target_link_libraries(yopp PUBLIC user32 gdi32 winhttp advapi32 shell32 ole32
                                    windowscodecs imm32 uuid d2d1 dwrite)
elseif(UNIX AND NOT APPLE)
  # Linux backend: Xlib window (native X11 or via XWayland) + FreeType text.
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(X11 REQUIRED x11)
  pkg_check_modules(FREETYPE REQUIRED freetype2)
  pkg_check_modules(FONTCONFIG REQUIRED fontconfig)
  target_sources(yopp PRIVATE
    src/platform/linux/linux_platform.cpp
    src/platform/linux/linux_dispatch.cpp
    src/platform/linux/linux_gpu_canvas.cpp
    src/platform/linux/linux_services.cpp
  )
  target_include_directories(yopp PRIVATE
    ${X11_INCLUDE_DIRS} ${FREETYPE_INCLUDE_DIRS} ${FONTCONFIG_INCLUDE_DIRS})
  target_link_libraries(yopp PUBLIC
    ${X11_LIBRARIES} ${FREETYPE_LIBRARIES} ${FONTCONFIG_LIBRARIES} pthread)
  set(YOPP_LINUX TRUE)
else()
  message(FATAL_ERROR
    "yopp has no platform backend for this OS yet. "
    "See docs/ARCHITECTURE.md for the porting guide.")
endif()

if(MSVC)
  target_compile_options(yopp PRIVATE /W4)
else()
  target_compile_options(yopp PRIVATE -Wall -Wextra)
endif()

if(YOPP_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

# The CLI uses Win32 APIs and the fs service directly; not ported to Linux yet.
if(YOPP_BUILD_TOOLS AND NOT YOPP_LINUX)
  add_subdirectory(tools)
endif()
