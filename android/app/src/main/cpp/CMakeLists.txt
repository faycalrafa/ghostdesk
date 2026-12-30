# liblo.so: shared/reach and shared/third_party behind the JNI of reach/ReachNative.kt.
cmake_minimum_required(VERSION 3.22)
project(lo C)

set(CMAKE_C_STANDARD 11)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../../../../shared" "${CMAKE_CURRENT_BINARY_DIR}/shared")

add_library(lo SHARED lo_jni.c lo_jni_net.c lo_jni_wire.c lo_jni_relay.c)
target_compile_options(lo PRIVATE -Wall -Wextra -Werror -fvisibility=hidden)
target_link_libraries(lo PRIVATE lo_reach)
# A host build for the JVM interop test (.blocks/net-e2e.py --android) takes jni.h from the JDK.
if(NOT ANDROID)
  find_package(JNI REQUIRED)
  target_include_directories(lo PRIVATE ${JNI_INCLUDE_DIRS})
  target_compile_definitions(lo PRIVATE _GNU_SOURCE)
endif()
# Devices with 16 KB memory pages.
target_link_options(lo PRIVATE -Wl,-z,max-page-size=16384 -Wl,--gc-sections)
