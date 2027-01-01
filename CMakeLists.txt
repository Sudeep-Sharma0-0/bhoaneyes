cmake_minimum_required(VERSION 3.20)

project(bhoaneyes LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(Protobuf REQUIRED)
find_package(gRPC CONFIG REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(OpenCV REQUIRED COMPONENTS core imgproc)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GSTREAMER REQUIRED IMPORTED_TARGET
  gstreamer-1.0
  gstreamer-app-1.0
  gstreamer-video-1.0
)

option(BHOANEYES_ENABLE_HAILO
       "Build Hailo-8 support when HailoRT is available" ON)
if(BHOANEYES_ENABLE_HAILO)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT HailoRT_DIR)
    find_package(HailoRT CONFIG QUIET PATHS /usr NO_DEFAULT_PATH)
  endif()
  if(NOT HailoRT_FOUND)
    find_package(HailoRT CONFIG QUIET)
  endif()
endif()

# ---------------------------------------------------------------------------
# Generated protobuf / gRPC code
# ---------------------------------------------------------------------------
set(PROTO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/proto")
set(GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(PROTO_FILE "${PROTO_DIR}/skeleton_telemetry.proto")
set(PROTO_SRCS
  "${GEN_DIR}/skeleton_telemetry.pb.cc"
  "${GEN_DIR}/skeleton_telemetry.grpc.pb.cc"
)
set(PROTO_HDRS
  "${GEN_DIR}/skeleton_telemetry.pb.h"
  "${GEN_DIR}/skeleton_telemetry.grpc.pb.h"
)

add_custom_command(
  OUTPUT ${PROTO_SRCS} ${PROTO_HDRS}
  COMMAND ${CMAKE_COMMAND} -E make_directory "${GEN_DIR}"
  COMMAND protobuf::protoc
    -I=${PROTO_DIR}
    --cpp_out=${GEN_DIR}
    --grpc_out=${GEN_DIR}
    --plugin=protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>
    ${PROTO_FILE}
  DEPENDS "${PROTO_FILE}" protobuf::protoc $<TARGET_FILE:gRPC::grpc_cpp_plugin>
  COMMENT "Generating keypoint telemetry protobuf/gRPC sources"
  VERBATIM
)

add_library(bhoaneyes_proto STATIC ${PROTO_SRCS} ${PROTO_HDRS})
target_include_directories(bhoaneyes_proto PUBLIC "${GEN_DIR}")
target_link_libraries(bhoaneyes_proto PUBLIC
  protobuf::libprotobuf
  gRPC::grpc++
)
set_source_files_properties(${PROTO_SRCS} PROPERTIES GENERATED TRUE)

# ---------------------------------------------------------------------------
# Shared primitives
# ---------------------------------------------------------------------------
add_library(bhoaneyes_common STATIC
  src/common/hex.cpp
  src/common/time.cpp
  src/common/uuid.cpp
  src/common/ed25519.cpp
  src/common/canonical.cpp
)
target_include_directories(
  bhoaneyes_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(bhoaneyes_common PUBLIC
  bhoaneyes_proto
  OpenSSL::Crypto
  Threads::Threads
)

# ---------------------------------------------------------------------------
# Edge transport
# ---------------------------------------------------------------------------
add_library(bhoaneyes_telemetry STATIC
  src/telemetry/batch_builder.cpp
  src/telemetry/telemetry_client.cpp
)
target_include_directories(
  bhoaneyes_telemetry PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(bhoaneyes_telemetry PUBLIC
  bhoaneyes_common
  bhoaneyes_proto
  gRPC::grpc++
)

# ---------------------------------------------------------------------------
# Camera capture and pose inference
# ---------------------------------------------------------------------------
add_library(bhoaneyes_capture STATIC src/capture/camera.cpp)
target_include_directories(bhoaneyes_capture PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(bhoaneyes_capture PUBLIC
  bhoaneyes_common
  PkgConfig::GSTREAMER
)

add_library(bhoaneyes_processing STATIC
  src/processing/letterbox.cpp
  src/processing/hailo_pose.cpp
  src/processing/frame_saver.cpp
)
target_include_directories(bhoaneyes_processing PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(bhoaneyes_processing PUBLIC
  bhoaneyes_capture
  opencv_core
  opencv_imgproc
)
if(TARGET HailoRT::libhailort)
  target_compile_definitions(bhoaneyes_processing PUBLIC
    BHOANEYES_HAVE_HAILO=1)
  target_link_libraries(bhoaneyes_processing PUBLIC HailoRT::libhailort)
  message(STATUS "HailoRT found: building with Hailo-8 support")
else()
  message(STATUS "HailoRT not found: building edge without live inference")
endif()

add_executable(bhoaneyes_edge
  src/edge/main.cpp
  src/edge/keypoint_source.cpp
)
target_link_libraries(bhoaneyes_edge PRIVATE
  bhoaneyes_telemetry
  bhoaneyes_processing
)

# ---------------------------------------------------------------------------
# Backend
# ---------------------------------------------------------------------------
add_library(bhoaneyes_server_core STATIC
  src/server/session_manager.cpp
  src/server/batch_store.cpp
  src/server/telemetry_service.cpp
)
target_include_directories(
  bhoaneyes_server_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(bhoaneyes_server_core PUBLIC
  bhoaneyes_common
  bhoaneyes_proto
  gRPC::grpc++
  SQLite::SQLite3
)

add_executable(bhoaneyes_backend src/server/main.cpp)
target_link_libraries(bhoaneyes_backend PRIVATE bhoaneyes_server_core)

# ---------------------------------------------------------------------------
# Identity tooling (edge side; the backend only reads the public key)
# ---------------------------------------------------------------------------
add_executable(bhoaneyes_keygen src/tools/keygen.cpp)
target_link_libraries(bhoaneyes_keygen PRIVATE bhoaneyes_common)

# ---------------------------------------------------------------------------
# Warnings for first-party sources
# ---------------------------------------------------------------------------
foreach(target bhoaneyes_common bhoaneyes_telemetry bhoaneyes_server_core
                bhoaneyes_capture bhoaneyes_processing
                bhoaneyes_edge bhoaneyes_backend bhoaneyes_keygen)
  target_compile_options(${target} PRIVATE -Wall -Wextra)
endforeach()
