# Builds libtavern.so; build_android.ps1 calls this once for every kind of processor. FREETYPE: a folder with the sources of FreeType 2.
cmake_minimum_required(VERSION 3.22)
project(tavern C CXX)
set(CMAKE_CXX_STANDARD 17)
set(F ${FREETYPE}/src)
add_library(ft STATIC ${F}/autofit/autofit.c ${F}/base/ftbase.c ${F}/base/ftbitmap.c ${F}/base/ftdebug.c ${F}/base/ftglyph.c ${F}/base/ftinit.c ${F}/base/ftmm.c ${F}/base/ftsystem.c
    ${F}/cff/cff.c ${F}/gzip/ftgzip.c ${F}/psaux/psaux.c ${F}/pshinter/pshinter.c ${F}/psnames/psnames.c ${F}/sfnt/sfnt.c ${F}/smooth/smooth.c ${F}/truetype/truetype.c)
target_include_directories(ft PUBLIC ${FREETYPE}/include PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_definitions(ft PRIVATE FT2_BUILD_LIBRARY FT_CONFIG_OPTION_SYSTEM_ZLIB FT_CONFIG_MODULES_H=<ftmodules.h>)
set(S ${CMAKE_SOURCE_DIR}/../src)
add_library(tavern SHARED ${S}/galaxy.cpp ${S}/host.cpp ${S}/host_data.cpp ${S}/battle.cpp ${S}/battle_fx.cpp ${S}/brain.cpp ${S}/scene.cpp ${S}/render.cpp ${S}/ui.cpp ${S}/sound.cpp ${S}/game.cpp ${S}/main_android.cpp)
# char is signed everywhere else, and the numbers must come out the same
target_compile_options(tavern PRIVATE -O2 -g -w -fsigned-char -fno-omit-frame-pointer -funwind-tables -fvisibility=hidden -ffunction-sections -fdata-sections)
target_link_options(tavern PRIVATE -Wl,--gc-sections -Wl,-z,max-page-size=16384 -Wl,--no-undefined)
target_link_libraries(tavern ft z EGL GLESv3 android log aaudio dl)
