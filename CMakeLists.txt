cmake_minimum_required(VERSION 3.16)
project(launcher CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Prefer CMake config packages (Homebrew's sdl2/sdl2_image/sdl2_ttf/sdl2_mixer
# ship them), so pkg-config is not required. Fall back to pkg-config on systems
# that provide the libraries without CMake configs.
find_package(SDL2 CONFIG QUIET)
find_package(SDL2_image CONFIG QUIET)
find_package(SDL2_ttf CONFIG QUIET)
find_package(SDL2_mixer CONFIG QUIET)

# Phase 1: main.cpp + the menu and view panels. Restore the full list as more
# sources land: src/ui.cpp src/rom.cpp src/cover.cpp
add_executable(launcher src/main.cpp src/menu.cpp src/view.cpp)

if (SDL2_FOUND AND SDL2_image_FOUND AND SDL2_ttf_FOUND AND SDL2_mixer_FOUND)
    target_link_libraries(launcher PRIVATE
        SDL2::SDL2
        SDL2::SDL2main
        SDL2_image::SDL2_image
        SDL2_ttf::SDL2_ttf
        SDL2::SDL2_mixer
    )
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2 REQUIRED sdl2)
    pkg_check_modules(SDL2_IMAGE REQUIRED sdl2_image)
    pkg_check_modules(SDL2_TTF REQUIRED sdl2_ttf)
    pkg_check_modules(SDL2_MIXER REQUIRED sdl2_mixer)
    target_include_directories(launcher PRIVATE
        ${SDL2_INCLUDE_DIRS} ${SDL2_IMAGE_INCLUDE_DIRS} ${SDL2_TTF_INCLUDE_DIRS}
        ${SDL2_MIXER_INCLUDE_DIRS})
    target_link_directories(launcher PRIVATE
        ${SDL2_LIBRARY_DIRS} ${SDL2_IMAGE_LIBRARY_DIRS} ${SDL2_TTF_LIBRARY_DIRS}
        ${SDL2_MIXER_LIBRARY_DIRS})
    target_link_libraries(launcher PRIVATE SDL2 SDL2_image SDL2_ttf SDL2_mixer SDL2main)
endif()
