# Host unit tests: pure firmware code without HAL.
# Build from the firmware_h750 directory:
#   cmake --preset host
#   cmake --build --preset host
#   ctest --preset host

set(FW_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)

function(hsl_host_test name)
  add_executable(${name} ${ARGN})
  target_include_directories(${name} PRIVATE
    ${FW_ROOT}/Core/Inc
    ${FW_ROOT}/tests/third_party/minitest
  )
  if(MSVC)
    target_compile_options(${name} PRIVATE /W4 /WX /utf-8 /FS)
    target_compile_definitions(${name} PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(${name} PRIVATE -Wall -Wextra -Werror)
    target_link_libraries(${name} PRIVATE m)
  endif()
  add_test(NAME ${name} COMMAND ${name})
endfunction()

hsl_host_test(test_sensor_math
  test_sensor_math.c
  ${FW_ROOT}/Core/Src/sensor_math.c
)

hsl_host_test(test_comm_buffers
  test_comm_buffers.c
  ${FW_ROOT}/Core/Src/ringbuf.c
  ${FW_ROOT}/Core/Src/linebuf.c
)

hsl_host_test(test_sensors
  test_sensors.c
  ${FW_ROOT}/Core/Src/sensor_math.c
  ${FW_ROOT}/Core/Src/ds_sched.c
)

hsl_host_test(test_scpi
  test_scpi.c
  ${FW_ROOT}/Core/Src/scpi.c
)

hsl_host_test(test_cal_store
  test_cal_store.c
  ${FW_ROOT}/Core/Src/cal_store.c
)

hsl_host_test(test_led_logic
  test_led_logic.c
  ${FW_ROOT}/Core/Src/led_logic.c
)

hsl_host_test(test_pinsweep
  test_pinsweep.c
  ${FW_ROOT}/Core/Src/pinsweep.c
)
