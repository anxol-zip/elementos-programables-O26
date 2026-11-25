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
cmake_minimum_required(VERSION 3.13)

# Placa: Pico 2 W (RP2350, nucleo ARM). Para la Pico original usar
# PICO_BOARD=pico y PICO_PLATFORM=rp2040.
set(PICO_BOARD pico2_w CACHE STRING "Board type")
set(PICO_PLATFORM rp2350-arm-s CACHE STRING "Pico platform")

include(pico_sdk_import.cmake)

# FreeRTOS-Kernel: se toma de la variable de entorno FREERTOS_KERNEL_PATH o,
# si no existe, de lib/FreeRTOS-Kernel dentro de este proyecto.
# Se usa el fork de Raspberry Pi (github.com/raspberrypi/FreeRTOS-Kernel),
# que trae los ports de RP2040 y RP2350.
if (DEFINED ENV{FREERTOS_KERNEL_PATH} AND NOT FREERTOS_KERNEL_PATH)
    set(FREERTOS_KERNEL_PATH $ENV{FREERTOS_KERNEL_PATH})
endif()
if (NOT FREERTOS_KERNEL_PATH)
    set(FREERTOS_KERNEL_PATH ${CMAKE_CURRENT_LIST_DIR}/lib/FreeRTOS-Kernel)
endif()

# El port depende del chip
if (PICO_PLATFORM STREQUAL "rp2040")
    set(FREERTOS_PORT_DIR RP2040)
elseif (PICO_PLATFORM STREQUAL "rp2350-riscv")
    set(FREERTOS_PORT_DIR RP2350_RISC-V)
else()
    set(FREERTOS_PORT_DIR RP2350_ARM_NTZ)
endif()

set(FREERTOS_IMPORT ${FREERTOS_KERNEL_PATH}/portable/ThirdParty/GCC/${FREERTOS_PORT_DIR}/FreeRTOS_Kernel_import.cmake)
if (NOT EXISTS ${FREERTOS_IMPORT})
    message(FATAL_ERROR "No se encontro FreeRTOS-Kernel con el port ${FREERTOS_PORT_DIR} en '${FREERTOS_KERNEL_PATH}'. "
                        "Definir FREERTOS_KERNEL_PATH o clonar el kernel en lib/FreeRTOS-Kernel (ver README).")
endif()

project(FreeRTOS_Monitoreo C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

include(${FREERTOS_IMPORT})

add_executable(FreeRTOS_Monitoreo src/main.c)

# FreeRTOSConfig.h vive en include/
target_include_directories(FreeRTOS_Monitoreo PRIVATE ${CMAKE_CURRENT_LIST_DIR}/include)

target_compile_options(FreeRTOS_Monitoreo PRIVATE -Wall -Wextra)

target_link_libraries(FreeRTOS_Monitoreo
    pico_stdlib
    hardware_gpio
    hardware_irq
    FreeRTOS-Kernel
    FreeRTOS-Kernel-Heap4
)

pico_enable_stdio_usb(FreeRTOS_Monitoreo 1)
pico_enable_stdio_uart(FreeRTOS_Monitoreo 0)

pico_add_extra_outputs(FreeRTOS_Monitoreo)
