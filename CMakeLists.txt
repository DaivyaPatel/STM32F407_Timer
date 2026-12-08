cmake_minimum_required(VERSION 3.20)
project(tim3_pwm_capture LANGUAGES C)

option(TIM3_BUILD_STM32F407 "Build a Cortex-M4 driver library with CMSIS" OFF)

add_library(tim3_capture STATIC src/tim3_capture.c)
target_include_directories(tim3_capture PUBLIC include PRIVATE src)
set_target_properties(tim3_capture PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)

function(enable_project_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX)
    elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Werror)
    endif()
endfunction()

enable_project_warnings(tim3_capture)

if(TIM3_BUILD_STM32F407)
    set(STM32F4_DEVICE_INCLUDE "" CACHE PATH "Directory containing stm32f407xx.h")
    set(CMSIS_CORE_INCLUDE "" CACHE PATH "Directory containing core_cm4.h")
    if(NOT EXISTS "${STM32F4_DEVICE_INCLUDE}/stm32f407xx.h" OR
       NOT EXISTS "${CMSIS_CORE_INCLUDE}/core_cm4.h")
        message(FATAL_ERROR "Set STM32F4_DEVICE_INCLUDE and CMSIS_CORE_INCLUDE to the CMSIS header directories")
    endif()
    target_sources(tim3_capture PRIVATE src/tim3_stm32f407.c)
    target_include_directories(tim3_capture SYSTEM PRIVATE "${STM32F4_DEVICE_INCLUDE}" "${CMSIS_CORE_INCLUDE}")
else()
    enable_testing()
    target_sources(tim3_capture PRIVATE host/tim3_model.c)
    target_include_directories(tim3_capture PRIVATE host)
    target_compile_definitions(tim3_capture PRIVATE TIM3_HOST_MODEL)

    add_executable(tim3_capture_tests tests/test_capture.c)
    target_link_libraries(tim3_capture_tests PRIVATE tim3_capture)
    target_include_directories(tim3_capture_tests PRIVATE host)
    set_target_properties(tim3_capture_tests PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
    enable_project_warnings(tim3_capture_tests)

    foreach(scenario clean wrap mid_pulse duty_change pending routing limits clock empty_irq late_capture
                     cycle_transitions invalid_cycles period_alias snapshot model_time model_latches overcapture
                     overcapture_windows dual_overcapture unobserved_edge_pair missed_fall missed_rise freshness)
        add_test(NAME ${scenario} COMMAND tim3_capture_tests ${scenario})
    endforeach()
endif()
