cmake_minimum_required(VERSION 3.5)
project(PipsIsland C)
add_application(PipsIsland CREATOR PipI game.c engine.c sound.c game.r levels.r icons.r)
target_compile_options(PipsIsland PRIVATE -O3 -fomit-frame-pointer -m68020 -mtune=68020 -Wall -Wno-pointer-sign)
