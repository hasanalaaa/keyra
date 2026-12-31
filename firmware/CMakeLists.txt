cmake_minimum_required(VERSION 3.22)

# Keep sdkconfig inside each build dir: the dev and release profiles are built
# side by side (build/, build-release/) and must not overwrite each other.
set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
set(PROJECT_VER "0.4.7")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Opt-in, lab-only image family. Never ship this as a normal OTA.
option(KEYRA_PROVISIONED "Require an individual NVS identity and HTTPS" OFF)
if(KEYRA_PROVISIONED)
    project(keyra_tls)
    if(CONFIG_KEYRA_DEV_CDC)
        message(FATAL_ERROR "Provisioned boards require the release profile without debug CDC")
    endif()
else()
    project(keyra)
endif()
