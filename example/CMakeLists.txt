cmake_minimum_required(VERSION 3.16)

# Demo-only network helper that ships with ESP-IDF. The real product keeps its
# own Wi-Fi setup and does not need this line.
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../components
    $ENV{IDF_PATH}/examples/common_components/protocol_examples_common)

# The project name is stored inside the signed image. signed_ota refuses any image
# whose name differs, so one product can never install another product's firmware.
if(NOT DEFINED PRODUCT)
    set(PRODUCT "demo-device")
endif()
if(NOT DEFINED PROJECT_VER)
    set(PROJECT_VER "1.0.0")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(${PRODUCT})
