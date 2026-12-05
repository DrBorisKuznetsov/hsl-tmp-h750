# HSL-TMP — прошивка для WeAct MiniSTM32H7xx (STM32H750VBT6)
#
# Сборка из каталога firmware_h750:
#   cmake --preset debug     (или release)
#   cmake --build --preset debug
# Результат: build/<preset>/hsl_tmp_h750.elf, .hex, .bin, .map

cmake_minimum_required(VERSION 3.22)

# Модульные тесты на ПК (пресет host, MSVC): отдельный проект без компилятора ARM
option(HSL_HOST_TESTS "Собрать модульные тесты для ПК вместо прошивки" OFF)
if(HSL_HOST_TESTS)
  project(hsl_tmp_host_tests LANGUAGES C)
  enable_testing()
  add_subdirectory(tests/host)
  return()
endif()

if(NOT CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/cmake/arm-none-eabi.cmake")
endif()

project(hsl_tmp_h750 LANGUAGES C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# --- Источники -------------------------------------------------------------

set(HAL ${CMAKE_CURRENT_SOURCE_DIR}/Drivers/STM32H7xx_HAL_Driver/Src)
set(USB ${CMAKE_CURRENT_SOURCE_DIR}/Middlewares/ST/STM32_USB_Device_Library)

file(GLOB APP_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/Core/Src/*.c
  ${CMAKE_CURRENT_SOURCE_DIR}/USB_DEVICE/*.c
)

set(HAL_SOURCES
  ${HAL}/stm32h7xx_hal.c
  ${HAL}/stm32h7xx_hal_cortex.c
  ${HAL}/stm32h7xx_hal_rcc.c
  ${HAL}/stm32h7xx_hal_rcc_ex.c
  ${HAL}/stm32h7xx_hal_gpio.c
  ${HAL}/stm32h7xx_hal_pwr.c
  ${HAL}/stm32h7xx_hal_pwr_ex.c
  ${HAL}/stm32h7xx_hal_flash.c
  ${HAL}/stm32h7xx_hal_flash_ex.c
  ${HAL}/stm32h7xx_hal_dma.c
  ${HAL}/stm32h7xx_hal_dma_ex.c
  ${HAL}/stm32h7xx_hal_mdma.c
  ${HAL}/stm32h7xx_hal_exti.c
  ${HAL}/stm32h7xx_hal_hsem.c
  ${HAL}/stm32h7xx_hal_pcd.c
  ${HAL}/stm32h7xx_hal_pcd_ex.c
  ${HAL}/stm32h7xx_ll_usb.c
  ${HAL}/stm32h7xx_hal_adc.c
  ${HAL}/stm32h7xx_hal_adc_ex.c
)

set(USB_SOURCES
  ${USB}/Core/Src/usbd_core.c
  ${USB}/Core/Src/usbd_ctlreq.c
  ${USB}/Core/Src/usbd_ioreq.c
  ${USB}/Class/CDC/Src/usbd_cdc.c
)

set(STARTUP ${CMAKE_CURRENT_SOURCE_DIR}/startup_stm32h750xx.s)
set(LDSCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/STM32H750VBTx_FLASH.ld)

add_executable(${PROJECT_NAME} ${APP_SOURCES} ${HAL_SOURCES} ${USB_SOURCES} ${STARTUP})
set_target_properties(${PROJECT_NAME} PROPERTIES SUFFIX ".elf")

target_include_directories(${PROJECT_NAME} PRIVATE
  Core/Inc
  USB_DEVICE
  Drivers/STM32H7xx_HAL_Driver/Inc
  Drivers/CMSIS/Device/ST/STM32H7xx/Include
  Drivers/CMSIS/Include
  ${USB}/Core/Inc
  ${USB}/Class/CDC/Inc
)

target_compile_definitions(${PROJECT_NAME} PRIVATE USE_HAL_DRIVER STM32H750xx
  $<$<CONFIG:Debug>:HSL_DEBUG_CMDS>)   # отладочные команды (DBG:HANG) — только в debug

# --- Версия сборки из git (для *IDN? и отчётов; пока только как макрос) ------

find_package(Git QUIET)
set(FW_GIT "nogit")
if(GIT_FOUND)
  execute_process(
    COMMAND ${GIT_EXECUTABLE} describe --always --dirty --tags
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE _git OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET RESULT_VARIABLE _rc)
  if(_rc EQUAL 0 AND _git)
    set(FW_GIT "${_git}")
  endif()
endif()
target_compile_definitions(${PROJECT_NAME} PRIVATE FW_GIT="${FW_GIT}")
message(STATUS "HSL-TMP: git ${FW_GIT}")

# --- Параметры компилятора и компоновщика ---------------------------------

set(MCU_FLAGS -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard)

target_compile_options(${PROJECT_NAME} PRIVATE
  ${MCU_FLAGS}
  -Wall
  -ffunction-sections -fdata-sections
  $<$<CONFIG:Debug>:-Og -g3>
  $<$<CONFIG:Release>:-Os -g3>
  $<$<COMPILE_LANGUAGE:ASM>:-x assembler-with-cpp>
)

target_link_options(${PROJECT_NAME} PRIVATE
  ${MCU_FLAGS}
  -T${LDSCRIPT}
  -specs=nano.specs -specs=nosys.specs
  -u _printf_float
  -Wl,--gc-sections
  -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.map,--cref
  -Wl,--print-memory-usage
  -Wl,--no-warn-rwx-segments
)
target_link_libraries(${PROJECT_NAME} PRIVATE m)
set_property(TARGET ${PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS ${LDSCRIPT})

# Наш код (Core/, USB_DEVICE/) — с -Wextra; HAL и библиотека USB ST — только -Wall
set_source_files_properties(${APP_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wextra")

# --- HEX, BIN и размер ------------------------------------------------------

add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:${PROJECT_NAME}> ${PROJECT_NAME}.hex
  COMMAND ${CMAKE_OBJCOPY} -O binary -S $<TARGET_FILE:${PROJECT_NAME}> ${PROJECT_NAME}.bin
  COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${PROJECT_NAME}>
  WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
  BYPRODUCTS ${PROJECT_NAME}.hex ${PROJECT_NAME}.bin ${PROJECT_NAME}.map
)
