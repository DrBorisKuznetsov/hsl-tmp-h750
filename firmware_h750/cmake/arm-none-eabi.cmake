# CMake toolchain file: GNU Arm Embedded (arm-none-eabi-gcc), Cortex-M7 with double-precision FPU.
#
# The compiler bin directory is taken from (in order):
#   1) CMake variable ARM_TOOLCHAIN_DIR (e.g. from CMakeUserPresets.json);
#   2) environment variable ARM_TOOLCHAIN_DIR;
#   3) PATH.

set(CMAKE_SYSTEM_NAME      Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

if(NOT ARM_TOOLCHAIN_DIR AND DEFINED ENV{ARM_TOOLCHAIN_DIR})
  set(ARM_TOOLCHAIN_DIR "$ENV{ARM_TOOLCHAIN_DIR}")
endif()
set(ARM_TOOLCHAIN_DIR "${ARM_TOOLCHAIN_DIR}" CACHE PATH "arm-none-eabi compiler bin directory")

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

# CMake compiler check without linking: bare metal has no _exit etc.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
