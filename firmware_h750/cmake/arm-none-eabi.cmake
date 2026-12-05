# Файл компилятора CMake: GNU Arm Embedded (arm-none-eabi-gcc), Cortex-M7 с FPU двойной точности.
#
# Каталог bin компилятора берётся (по порядку):
#   1) из переменной CMake ARM_TOOLCHAIN_DIR (её пишет tools/setup_dev.ps1 в CMakeUserPresets.json);
#   2) из переменной окружения ARM_TOOLCHAIN_DIR;
#   3) из PATH.

set(CMAKE_SYSTEM_NAME      Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

if(NOT ARM_TOOLCHAIN_DIR AND DEFINED ENV{ARM_TOOLCHAIN_DIR})
  set(ARM_TOOLCHAIN_DIR "$ENV{ARM_TOOLCHAIN_DIR}")
endif()
set(ARM_TOOLCHAIN_DIR "${ARM_TOOLCHAIN_DIR}" CACHE PATH "Каталог bin компилятора arm-none-eabi")

if(ARM_TOOLCHAIN_DIR)
  file(TO_CMAKE_PATH "${ARM_TOOLCHAIN_DIR}" _tc)
  set(_p "${_tc}/arm-none-eabi-")
else()
  set(_p "arm-none-eabi-")
endif()

if(CMAKE_HOST_WIN32)
  set(_x ".exe")
else()
  set(_x "")
endif()

set(CMAKE_C_COMPILER   "${_p}gcc${_x}")
set(CMAKE_ASM_COMPILER "${_p}gcc${_x}")
set(CMAKE_OBJCOPY      "${_p}objcopy${_x}" CACHE FILEPATH "")
set(CMAKE_SIZE         "${_p}size${_x}"    CACHE FILEPATH "")

# Проверочная сборка CMake без компоновки: у голого железа нет _exit и т. п.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
