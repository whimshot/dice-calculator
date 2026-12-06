# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Initialise pico_sdk from installed location
# (note this can come from environment, CMake cache etc)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pimoroni_pico_plus2_w_rp2350 CACHE STRING "Board type")

# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(dice-calculator C CXX ASM)

# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()

# Add executable. Default name is the project name, version 0.1

add_executable(dice-calculator
        picocalc_ui.c 
        dice.c
        read_line.c
        third_party/picocalc-text-starter/drivers/audio.c
        third_party/picocalc-text-starter/drivers/audio.h
        third_party/picocalc-text-starter/drivers/clib.c
        third_party/picocalc-text-starter/drivers/diskio.c
        third_party/picocalc-text-starter/drivers/display.c
        third_party/picocalc-text-starter/drivers/display.h
        third_party/picocalc-text-starter/drivers/filesystem.c
        third_party/picocalc-text-starter/drivers/filesystem.h
        third_party/picocalc-text-starter/drivers/font-5x10.c
        third_party/picocalc-text-starter/drivers/font-8x10.c
        third_party/picocalc-text-starter/drivers/font.h
        third_party/picocalc-text-starter/drivers/keyboard.c
        third_party/picocalc-text-starter/drivers/keyboard.h
        third_party/picocalc-text-starter/drivers/lcd.c
        third_party/picocalc-text-starter/drivers/lcd.h
        third_party/picocalc-text-starter/drivers/onboard_led.c
        third_party/picocalc-text-starter/drivers/onboard_led.h
        third_party/picocalc-text-starter/drivers/picocalc.c
        third_party/picocalc-text-starter/drivers/picocalc.h
        third_party/picocalc-text-starter/drivers/sdcard.c
        third_party/picocalc-text-starter/drivers/sdcard.h
        third_party/picocalc-text-starter/drivers/southbridge.c
        third_party/picocalc-text-starter/drivers/southbridge.h
        third_party/picocalc-extras/screenshot/lcdshot.c
        third_party/picocalc-extras/screenshot/lcdshot.h
)

if(PICO_BOARD STREQUAL "pico2" OR PICO_BOARD STREQUAL "pimoroni_pico_plus2_rp2350")
    list(APPEND SOURCES screenshot/lcdshot.c screenshot/lcdshot.h)
endif()

# ChaN's FatFs (http://elm-chan.org/fsw/ff/) for the SD card. The Pico SDK
# carries a copy for TinyUSB. ff.h includes "ffconf.h" from its own
# directory, so the sources are copied into the build tree beside our
# drivers/fatfs/ffconf.h rather than compiled in place (which would find
# TinyUSB's configuration).
set(FATFS_SRC ${PICO_SDK_PATH}/lib/tinyusb/lib/fatfs/source)
set(FATFS_DIR ${CMAKE_BINARY_DIR}/fatfs)
foreach(f ff.c ff.h ffunicode.c diskio.h)
    if (NOT EXISTS ${FATFS_SRC}/${f})
        message(FATAL_ERROR "FatFs ${f} not found in ${FATFS_SRC}")
    endif()
    configure_file(${FATFS_SRC}/${f} ${FATFS_DIR}/${f} COPYONLY)
endforeach()
configure_file(third_party/picocalc-text-starter/drivers/fatfs/ffconf.h ${FATFS_DIR}/ffconf.h COPYONLY)

add_library(fatfs STATIC
        ${FATFS_DIR}/ff.c
        ${FATFS_DIR}/ffunicode.c
        )
target_include_directories(fatfs PUBLIC ${FATFS_DIR})

pico_set_program_name(dice-calculator "Simple Dice Roll Calculator")
pico_set_program_version(dice-calculator "1.0.2")

# Generate PIO header
pico_generate_pio_header(${PROJECT_NAME} ${CMAKE_CURRENT_LIST_DIR}/third_party/picocalc-text-starter/drivers/audio.pio)

# Modify the below lines to enable/disable output over UART/USB
pico_enable_stdio_uart(dice-calculator 0)
pico_enable_stdio_usb(dice-calculator 1)

# Add the standard library to the build
target_link_libraries(dice-calculator
        pico_stdlib
)

# Add the standard include files to the build
target_include_directories(dice-calculator PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/third_party/picocalc-shell
        ${CMAKE_CURRENT_LIST_DIR}/third_party/picocalc-extras/
        ${CMAKE_CURRENT_LIST_DIR}/third_party/picocalc-text-starter/
)

# Add any user requested libraries
target_link_libraries(dice-calculator 
        fatfs
        hardware_clocks        
        hardware_gpio
        hardware_i2c
        hardware_pio
        hardware_powman
        hardware_spi
        pico_float
        pico_printf
        pico_rand
        pico_status_led
        pico_stdlib
)

pico_add_extra_outputs(dice-calculator)

