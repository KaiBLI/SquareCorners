cmake_minimum_required(VERSION 3.9)
project(SquareCorners C CXX)

# The extension: flat 68K code wrapped in an 'INIT' resource by Rez.
add_executable(SquareCorners SquareCorners.c)
set_target_properties(SquareCorners PROPERTIES
    OUTPUT_NAME SquareCorners.flt
    COMPILE_FLAGS "-Os -Wall --param=min-pagesize=0"
    LINK_FLAGS "-Wl,--mac-flat -Wl,--gc-sections")
add_custom_command(
    OUTPUT SquareCorners.bin SquareCorners.dsk
    COMMAND ${REZ} -I${REZ_INCLUDE_PATH} ${CMAKE_CURRENT_SOURCE_DIR}/SquareCorners.r
            -o SquareCorners.bin --cc SquareCorners.dsk -t INIT -c SqCn
    DEPENDS SquareCorners SquareCorners.r)
add_custom_target(SquareCorners_INIT ALL DEPENDS SquareCorners.bin)

# The read-only diagnostic application.
add_application(CornerProbe CONSOLE CornerProbe.c)
