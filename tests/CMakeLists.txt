cmake_minimum_required(VERSION 3.20)
project(hzmod2026_tests C)
set(CMAKE_C_STANDARD 17)

add_executable(test_codec
    test_codec.c
    ../sysmodule/src/codec_tile.c
)
target_include_directories(test_codec PRIVATE ../sysmodule/include)
target_compile_options(test_codec PRIVATE -O3 -Wall -Wextra -Werror)

enable_testing()
add_test(NAME hz26_codec_and_protocol COMMAND test_codec)
