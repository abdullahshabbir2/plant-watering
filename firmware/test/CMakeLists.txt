# Host unit tests for the platform independent firmware modules.
#
#   cmake -S firmware/test -B build/host-tests -G Ninja
#   cmake --build build/host-tests && ctest --test-dir build/host-tests --output-on-failure
#
# The same sources are compiled into the ESP32 image by ESP-IDF; here they are
# built with the host compiler, warnings as errors, ASan and UBSan.
cmake_minimum_required(VERSION 3.16)
project(plant_watering_host_tests C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
option(PW_SANITIZE "Build tests with ASan and UBSan" ON)
option(PW_COVERAGE "Build tests with gcov instrumentation" OFF)

include(FetchContent)
FetchContent_Declare(unity
  GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
  GIT_TAG v2.6.0
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(unity)

set(FW ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(COMP ${FW}/components)

add_library(fw_logic STATIC
  ${COMP}/sensors/median.c
  ${COMP}/sensors/calib_math.c
  ${COMP}/control/watering.c
  ${COMP}/control/pump_guard.c
  ${COMP}/storage/history_ring.c
  ${COMP}/net/captive_dns.c
  ${COMP}/net/http_util.c
  ${COMP}/core/settings_logic.c)
target_include_directories(fw_logic PUBLIC
  ${COMP}/sensors/include ${COMP}/control/include ${COMP}/storage/include
  ${COMP}/net/include ${COMP}/core/include)
target_compile_definitions(fw_logic PUBLIC SETTINGS_HOST_TEST=1)

set(PW_WARN -Wall -Wextra -Wpedantic -Werror -Wshadow -Wstrict-prototypes
            -Wmissing-prototypes -Wcast-align -Wformat=2)
target_compile_options(fw_logic PRIVATE ${PW_WARN})

if(PW_SANITIZE)
  target_compile_options(fw_logic PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer
                                         -fno-sanitize-recover=all)
  target_link_options(fw_logic PUBLIC -fsanitize=address,undefined)
endif()
if(PW_COVERAGE)
  target_compile_options(fw_logic PUBLIC --coverage -O0)
  target_link_options(fw_logic PUBLIC --coverage)
endif()

enable_testing()
foreach(t median calib watering pump_guard history_ring captive_dns http_util settings)
  add_executable(test_${t} test_${t}.c)
  target_link_libraries(test_${t} PRIVATE fw_logic unity)
  target_compile_options(test_${t} PRIVATE -Wall -Wextra -Werror)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()
