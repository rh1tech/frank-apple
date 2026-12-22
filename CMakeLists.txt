cmake_minimum_required(VERSION 3.19)

# Any frank-sdk board with video and 8 MB of PSRAM: M1 M2 PB NA NB FZ FN Z0 OP AF OL
set(FRANK_BOARD "M2" CACHE STRING "frank-sdk board ID")
string(TOUPPER "${FRANK_BOARD}" FRANK_BOARD)
if(FRANK_BOARD STREQUAL "PC")   # Olimex PICO-PC: frank-sdk's OP since PC went to another board
    set(FRANK_BOARD OP CACHE STRING "frank-sdk board ID" FORCE)
endif()
# The USB ports (frank-blood's choice). Where the native port is the only USB
# host (M1, M2, PB, OP, NA, NB, OL) it stays the keyboard and gamepad host: no
# console on M1/M2/PB/OP (their UART pins are the PS/2 mouse's), the UART on
# NA/NB/OL. -DFRANK_CONSOLE=usb gives a bench build (no USB input then).
# Z0, FN, FZ, AF keep frank-sdk's choice: on Z0 both USB ports are hosts and
# there is no console (-DFRANK_CONSOLE=usb: the console on the native port,
# the keyboard on PIO-USB); on FN, FZ and AF the console on the native port,
# the keyboard on PIO-USB.
if(NOT DEFINED FRANK_CONSOLE)
    if(FRANK_BOARD MATCHES "^(M1|M2|PB|OP)$")
        set(FRANK_CONSOLE none CACHE STRING "Console: usb, uart or none")
    elseif(FRANK_BOARD MATCHES "^(NA|NB|TW|OL)$")
        set(FRANK_CONSOLE uart CACHE STRING "Console: usb, uart or none")
    endif()
endif()
if(NOT DEFINED FRANK_USB_HOST AND FRANK_BOARD MATCHES "^(M1|M2|PB|OP|NA|NB|TW|OL)$")
    if(FRANK_CONSOLE STREQUAL "usb")
        set(FRANK_USB_HOST none CACHE STRING "USB host: native, pio or none")
    else()
        set(FRANK_USB_HOST native CACHE STRING "USB host: native, pio or none")
    endif()
endif()
set(FRANK_VIDEO_OUT "hdmi" CACHE STRING "Video output: hdmi, vga, composite or cvbs")
set(APPLE_CPU_MHZ "252" CACHE STRING "CPU clock in MHz")
if(FRANK_VIDEO_OUT STREQUAL "cvbs")
    # the one-pin composite (PB): 315 exact; 444 and 501 within 1.1 kHz on
    # the subcarrier (frank-sdk cvbs.c)
    set(APPLE_CPU_MHZ 501)
    set(FRANK_CPU_MHZ ${APPLE_CPU_MHZ})   # or frank-sdk sets its own 315
endif()
# frank-sdk encodes composite on core 1 at 504 MHz only (docs/gotchas/composite-504-only.md)
if(FRANK_VIDEO_OUT STREQUAL "composite" AND APPLE_CPU_MHZ LESS 504)
    message(STATUS "frank-apple: composite runs at 504 MHz")
    set(APPLE_CPU_MHZ 504)
endif()
if(APPLE_CPU_MHZ GREATER_EQUAL 500)   # 504, and the one-pin composite's 501
    set(APPLE_VREG VREG_VOLTAGE_1_65)
elseif(APPLE_CPU_MHZ GREATER_EQUAL 378)
    set(APPLE_VREG VREG_VOLTAGE_1_50)
else()
    set(APPLE_VREG VREG_VOLTAGE_1_10)
endif()

include(frank-sdk/cmake/board.cmake)
if(FRANK_BOARD_VIDEO_BACKEND STREQUAL "")
    message(FATAL_ERROR "frank-apple: ${FRANK_BOARD} has no video output")
endif()
include(frank-sdk/pico_sdk_import.cmake)
project(frank-apple C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()
add_subdirectory(frank-sdk)

add_executable(frank-apple
    src/main.c src/mii_65c02.c src/mii_bank.c src/mii_video.c
    src/mii_rom.c src/mii.c src/mii_rom_iiee.c src/mii_rom_iiee_video.c
    src/disk_loader.c src/mii_analog.c
    src/mii_slot.c src/mii_dd_stub.c src/mii_floppy.c src/mii_disk2.c
    src/mii_dsk.c src/mii_nib.c src/mii_woz.c src/mii_vcd_stub.c
    src/mii_rom_disk2_p5.c src/mii_smartport.c src/mii_audio_i2s.c
    src/mii_audio.c src/frank_video_adapter.c src/frank_input_adapter.c
    src/apple_settings.c src/speed_text.c src/console_upload.c
    # the menus (src/ui, frank-build's and frank-idtech1's, in the Apple's
    # look): the welcome screen, the disk browser, the menu over the paused
    # Apple, the settings; their screen the emulator's SRAM (apple_mem.c)
    src/apple_mem.c src/apple_menu.c src/ui_hal_pico.c
    src/ui/gfx.c src/ui/palette.c src/ui/fonts.c src/ui/pixfont.c
    src/ui/theme.c src/ui/ui_core.c src/ui/appleinfo.c src/ui/browser_view.c
    src/ui/browser.c src/ui/settings_ui.c src/ui/ingame.c src/ui/welcome.c
)
# its row functions run from SRAM: no loops turned into calls of flash's memcpy
set_source_files_properties(src/frank_video_adapter.c PROPERTIES COMPILE_OPTIONS "-fno-tree-loop-distribute-patterns")
# PIO HDMI: the Apple's picture in frank-sdk's pairs mode (frank_video_adapter.c)
set(APPLE_PAIRS 0)
if(FRANK_VIDEO_OUT STREQUAL "hdmi" AND FRANK_HDMI_BACKEND STREQUAL "pio")
    set(APPLE_PAIRS 1)
endif()
target_include_directories(frank-apple PRIVATE src src/ui)
target_compile_definitions(frank-apple PRIVATE
    CPU_CLOCK_MHZ=${APPLE_CPU_MHZ}
    FRANK_CPU_MHZ=${APPLE_CPU_MHZ} FRANK_VREG=${APPLE_VREG}
    APPLE_BOARD_ID="${FRANK_BOARD}"
    FRANK_VIDEO_MAX_W=640   # frank-sdk's line buffers, no wider
    FRANK_VIDEO_PAIRS=${APPLE_PAIRS}
    PSRAM_MAX_FREQ_MHZ=133 MII_65C02_DIRECT_ACCESS=1 MII_RP2350=1
    FEATURE_AUDIO_FRANK=1 ENABLE_PS2_KEYBOARD=1 ENABLE_DEBUG_LOGS=0
)
# PIO-USB (the keyboard on FZ and AF) takes SRAM of its own: frank-sdk's audio
# ring at half size there, 23 ms (frank-blood's choice)
if(FRANK_USB_HOST STREQUAL "pio" OR (NOT DEFINED FRANK_USB_HOST AND FRANK_BOARD MATCHES "^(FZ|AF|FN|Z0)$"))
    target_compile_definitions(frank-apple PRIVATE FRANK_AUDIO_RING=1024)
endif()
target_compile_options(frank-apple PRIVATE -O3 -ffunction-sections -fdata-sections -fno-strict-aliasing)
target_link_libraries(frank-apple
    frank_video frank_audio frank_storage frank_input
    pico_stdlib pico_multicore hardware_dma hardware_pio hardware_spi hardware_pwm
)
frank_firmware(frank-apple NAME frank-apple)
