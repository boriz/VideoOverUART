cmake_minimum_required(VERSION 3.13)

include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(sink0290b_video C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

add_executable(sink0290b_video
    main.c
    ssd1680.c
)

pico_enable_stdio_usb(sink0290b_video 1)
pico_enable_stdio_uart(sink0290b_video 0)
pico_add_extra_outputs(sink0290b_video)

target_link_libraries(sink0290b_video
    pico_stdlib
    pico_multicore
    hardware_spi
)
