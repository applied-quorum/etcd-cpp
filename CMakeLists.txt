cmake_minimum_required(VERSION 3.22)
project(etcd_client LANGUAGES CXX)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)
option(BUILD_SHARED_LIBS "Build shared libraries" OFF)
option(ETCD_USE_SYSTEM_VERSIONS "Use the platform's matching gRPC and Protobuf pair" OFF)
set(CMAKE_FIND_PACKAGE_PREFER_CONFIG ON)
if(NOT ETCD_USE_SYSTEM_VERSIONS)
  set(etcd_protobuf_pin 3.21.12 EXACT)
  set(etcd_grpc_pin 1.51.1 EXACT)
endif()
find_package(Threads REQUIRED)
find_package(Protobuf ${etcd_protobuf_pin} REQUIRED)
find_package(gRPC ${etcd_grpc_pin} CONFIG REQUIRED)
if(NOT TARGET gRPC::grpc++ OR NOT TARGET protobuf::libprotobuf)
  message(FATAL_ERROR "Install compatible gRPC and Protobuf C++ development packages")
endif()

add_custom_command(
  OUTPUT etcd_kv.pb.cc etcd_kv.pb.h etcd_kv.grpc.pb.cc etcd_kv.grpc.pb.h
  COMMAND protobuf::protoc
    --plugin=protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>
    --cpp_out=. --grpc_out=. -I "${CMAKE_CURRENT_SOURCE_DIR}/src" etcd_kv.proto
  DEPENDS src/etcd_kv.proto protobuf::protoc gRPC::grpc_cpp_plugin VERBATIM)
add_library(etcd_client src/watch.cpp src/client.cpp src/unary.cpp src/result.cpp src/operation.cpp
  etcd_kv.pb.cc etcd_kv.grpc.pb.cc)
target_include_directories(etcd_client PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
add_library(etcd::client ALIAS etcd_client)
set_target_properties(etcd_client PROPERTIES EXPORT_NAME client POSITION_INDEPENDENT_CODE ON)
target_compile_features(etcd_client PUBLIC cxx_std_17 PRIVATE cxx_std_20)
target_include_directories(etcd_client PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_link_libraries(etcd_client PRIVATE gRPC::grpc++ protobuf::libprotobuf)

string(REPLACE ";" " " etcd_protobuf_pin "${etcd_protobuf_pin}")
string(REPLACE ";" " " etcd_grpc_pin "${etcd_grpc_pin}")
set(pkgdir "${CMAKE_INSTALL_LIBDIR}/cmake/etcdClient")
configure_package_config_file(cmake/etcdClientConfig.cmake.in
  "${CMAKE_CURRENT_BINARY_DIR}/etcdClientConfig.cmake" INSTALL_DESTINATION "${pkgdir}")
install(TARGETS etcd_client EXPORT etcdClientTargets)
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(EXPORT etcdClientTargets NAMESPACE etcd:: DESTINATION "${pkgdir}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/etcdClientConfig.cmake"
  DESTINATION "${pkgdir}")
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
