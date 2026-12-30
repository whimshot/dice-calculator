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

set(TARGET_DEVICE PicoCalc CACHE STRING "Targeted Device (PicoCalc | MacroPad)")

# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(DiceCalc C CXX ASM)

# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()

set(DICE_SOURCE_FILES
    dice_expr.c
    dice_expr.h
    detail_table.c
    detail.c
)

set(TINYEXPR_SOURCE_FILES
    external/tinyexpr/tinyexpr.c
    external/tinyexpr/tinyexpr.h
)

set(TINY_REGEX_C_SOURCE_FILES
    external/tiny-regex-c/re.c
    external/tiny-regex-c/re.h
)

set(PICOCALC_UI_SOURCE_FILES
    PicoCalc/picocalc.c 
    PicoCalc/read_line.c
    PicoCalc/help.c
    PicoCalc/history.c
)

set(PICOCALC_TEXT_STARTER_SOURCE_FILES
    external/picocalc-text-starter/drivers/audio.c
    external/picocalc-text-starter/drivers/audio.h
    external/picocalc-text-starter/drivers/clib.c
    external/picocalc-text-starter/drivers/diskio.c
    external/picocalc-text-starter/drivers/display.c
    external/picocalc-text-starter/drivers/display.h
    external/picocalc-text-starter/drivers/filesystem.c
    external/picocalc-text-starter/drivers/filesystem.h
    external/picocalc-text-starter/drivers/font-5x10.c
    external/picocalc-text-starter/drivers/font-8x10.c
    external/picocalc-text-starter/drivers/font.h
    external/picocalc-text-starter/drivers/keyboard.c
    external/picocalc-text-starter/drivers/keyboard.h
    external/picocalc-text-starter/drivers/lcd.c
    external/picocalc-text-starter/drivers/lcd.h
    external/picocalc-text-starter/drivers/onboard_led.c
    external/picocalc-text-starter/drivers/onboard_led.h
    external/picocalc-text-starter/drivers/picocalc.c
    external/picocalc-text-starter/drivers/picocalc.h
    external/picocalc-text-starter/drivers/sdcard.c
    external/picocalc-text-starter/drivers/sdcard.h
    external/picocalc-text-starter/drivers/southbridge.c
    external/picocalc-text-starter/drivers/southbridge.h
)

set(PICOCALC_EXTRAS_SOURCE_FILES
    external/picocalc-extras/screenshot/lcdshot.c
    external/picocalc-extras/screenshot/lcdshot.h
)

set(MACROPAD_UI_SOURCE_FILES
    MacroPad/macropad.c
)

file(GLOB U8G2_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/external/u8g2/csrc/*.c")

# Add executable. Default name is the project name, version 0.1

# Builds for the PicoCalc
if( PICO_BOARD STREQUAL "pico" OR
    PICO_BOARD STREQUAL "pico_w" OR
    PICO_BOARD STREQUAL "pico2" OR
    PICO_BOARD STREQUAL "pico2_w" OR
    PICO_BOARD STREQUAL "pimoroni_pico_plus2_rp2350" OR
    PICO_BOARD STREQUAL "pimoroni_pico_plus2_w_rp2350")
    add_executable(DiceCalc
            ${PICOCALC_UI_SOURCE_FILES}
            ${DICE_SOURCE_FILES}
            ${TINYEXPR_SOURCE_FILES}
            ${TINY_REGEX_C_SOURCE_FILES}
            ${PICOCALC_TEXT_STARTER_SOURCE_FILES}
            ${PICOCALC_EXTRAS_SOURCE_FILES}
)
endif()

# Builds for the Adafruit MacroPad 2040
if( PICO_BOARD STREQUAL "adafruit_macropad_rp2040")
    add_executable(DiceCalc
            ${MACROPAD_UI_SOURCE_FILES}
            ${DICE_SOURCE_FILES}
            ${TINYEXPR_SOURCE_FILES}
            ${TINY_REGEX_C_SOURCE_FILES}
            ${U8G2_SOURCES}
    )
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
configure_file(external/picocalc-text-starter/drivers/fatfs/ffconf.h ${FATFS_DIR}/ffconf.h COPYONLY)

add_library(fatfs STATIC
        ${FATFS_DIR}/ff.c
        ${FATFS_DIR}/ffunicode.c
        )
target_include_directories(fatfs PUBLIC ${FATFS_DIR})

pico_set_program_name(DiceCalc "DiceCalc")
pico_set_program_version(DiceCalc "2.0.5")

target_compile_definitions(DiceCalc PRIVATE PICO_STACK_SIZE=0x1000)

# Generate PIO header
pico_generate_pio_header(${PROJECT_NAME} ${CMAKE_CURRENT_LIST_DIR}/external/picocalc-text-starter/drivers/audio.pio)
# Generate ws2812.pio.h from ws2812.pio into the build directory
pico_generate_pio_header(${PROJECT_NAME} ${CMAKE_CURRENT_LIST_DIR}/MacroPad/ws2812.pio)

# Modify the below lines to enable/disable output over UART/USB
pico_enable_stdio_uart(DiceCalc 0)
pico_enable_stdio_usb(DiceCalc 1)

# Add the standard library to the build
target_link_libraries(DiceCalc
        pico_stdlib
)

# Add the standard include files to the build
target_include_directories(DiceCalc PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/PicoCalc/
        ${CMAKE_CURRENT_LIST_DIR}/MacroPad/
        ${CMAKE_CURRENT_LIST_DIR}/external/picocalc-shell/include/
        ${CMAKE_CURRENT_LIST_DIR}/external/picocalc-extras/
        ${CMAKE_CURRENT_LIST_DIR}/external/picocalc-text-starter/
        ${CMAKE_CURRENT_LIST_DIR}/external/u8g2/csrc/
        ${CMAKE_CURRENT_LIST_DIR}/external/tinyexpr/
        ${CMAKE_CURRENT_LIST_DIR}/external/tiny-regex-c/
)

# Add any user requested libraries
if( PICO_BOARD STREQUAL "pico2" OR
    PICO_BOARD STREQUAL "pico2_w" OR
    PICO_BOARD STREQUAL "pimoroni_pico_plus2_rp2350" OR
    PICO_BOARD STREQUAL "pimoroni_pico_plus2_w_rp2350")
    target_link_libraries(DiceCalc 
            fatfs
            hardware_clocks        
            hardware_gpio
            hardware_i2c
            hardware_pio
            hardware_powman
            hardware_spi
            hardware_watchdog
            pico_float
            pico_printf
            pico_rand
            pico_status_led
            pico_stdlib
    )
endif()

if( PICO_BOARD STREQUAL "pico" OR
    PICO_BOARD STREQUAL "pico_w")
    target_link_libraries(DiceCalc 
            fatfs
            hardware_clocks        
            hardware_gpio
            hardware_i2c
            hardware_pio
            hardware_spi
            hardware_watchdog
            pico_float
            pico_printf
            pico_rand
            pico_status_led
            pico_stdlib
    )
endif()

if( PICO_BOARD STREQUAL "adafruit_macropad_rp2040")
    target_link_libraries(DiceCalc 
            pico_stdlib
            hardware_pio
            hardware_spi
            pico_rand
    )
endif()

pico_add_extra_outputs(DiceCalc)

