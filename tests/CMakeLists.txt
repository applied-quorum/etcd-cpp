add_executable(lifecycle consumer/main.cpp)
target_link_libraries(lifecycle PRIVATE etcd::client)
add_test(NAME lifecycle COMMAND lifecycle)

# Generate a test-only service with the same tools as the installed runtime.
add_custom_command(
  OUTPUT probe.pb.cc probe.pb.h probe.grpc.pb.cc probe.grpc.pb.h
  COMMAND protobuf::protoc
    --plugin=protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>
    --cpp_out=. --grpc_out=. -I "${CMAKE_CURRENT_SOURCE_DIR}" probe.proto
  DEPENDS probe.proto protobuf::protoc gRPC::grpc_cpp_plugin VERBATIM)
add_executable(reactor reactor.cpp probe.pb.cc probe.grpc.pb.cc)
target_include_directories(reactor PRIVATE ../src "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_features(reactor PRIVATE cxx_std_20)
target_link_libraries(reactor PRIVATE etcd::client gRPC::grpc++ protobuf::libprotobuf)
add_test(NAME reactor COMMAND reactor)
set_tests_properties(reactor lifecycle PROPERTIES TIMEOUT 20)

add_executable(cancellation ../verification/cancellation/reference.cpp)
target_compile_features(cancellation PRIVATE cxx_std_20)
target_link_libraries(cancellation PRIVATE Threads::Threads)
add_test(NAME cancellation COMMAND cancellation)
set_tests_properties(cancellation PROPERTIES TIMEOUT 30)

add_executable(deadline_dst ../verification/dst/deadline.cpp)
target_compile_features(deadline_dst PRIVATE cxx_std_20)
add_test(NAME deadline_dst COMMAND deadline_dst
  "${CMAKE_CURRENT_SOURCE_DIR}/../verification/dst/deadline.trace")
set_tests_properties(deadline_dst PROPERTIES TIMEOUT 30)

add_executable(store_dst ../verification/dst/store_test.cpp)
target_compile_features(store_dst PRIVATE cxx_std_20)
add_test(NAME store_dst COMMAND store_dst)

add_executable(transport_dst ../verification/dst/transport_test.cpp)
target_compile_features(transport_dst PRIVATE cxx_std_20)
add_test(NAME transport_dst COMMAND transport_dst)

add_executable(history_dst ../verification/dst/history.cpp)
target_compile_features(history_dst PRIVATE cxx_std_20)

add_executable(watch_gap watch_gap.cpp)
target_link_libraries(watch_gap PRIVATE etcd::client)
add_test(NAME watch_gap COMMAND watch_gap)

add_executable(guarded_put guarded_put.cpp)
target_link_libraries(guarded_put PRIVATE etcd::client)
add_test(NAME guarded_put COMMAND guarded_put)

add_executable(kv_dst ../verification/dst/kv.cpp)
target_compile_features(kv_dst PRIVATE cxx_std_20)
target_link_libraries(kv_dst PRIVATE etcd::client)
add_test(NAME kv_dst COMMAND kv_dst)

add_executable(kv_race kv_race.cpp)
target_include_directories(kv_race PRIVATE "${PROJECT_BINARY_DIR}")
target_link_libraries(kv_race PRIVATE etcd::client gRPC::grpc++ protobuf::libprotobuf)
add_test(NAME kv_race COMMAND kv_race)
set_tests_properties(kv_race PROPERTIES TIMEOUT 30)

add_executable(kv_member kv_member.cpp)
target_include_directories(kv_member PRIVATE "${PROJECT_BINARY_DIR}")
target_link_libraries(kv_member PRIVATE etcd::client gRPC::grpc++ protobuf::libprotobuf)
set(ETCD_TEST_BINARY "" CACHE FILEPATH "Optional disposable etcd 3.5.16 executable")
if(ETCD_TEST_BINARY)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(NAME kv_member COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../verification/dst/kv_member.py"
    "$<TARGET_FILE:kv_member>" "${ETCD_TEST_BINARY}")
  set_tests_properties(kv_member PROPERTIES TIMEOUT 50)
  add_test(NAME guarded_member COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../verification/dst/guarded_put.py"
    "$<TARGET_FILE:guarded_put>" "${ETCD_TEST_BINARY}")
  set_tests_properties(guarded_member PROPERTIES TIMEOUT 50)
  add_test(NAME watch_handoff COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../verification/recovery/handoff.py"
    "${ETCD_TEST_BINARY}")
  set_tests_properties(watch_handoff PROPERTIES TIMEOUT 50)
endif()

add_executable(watch_dst ../verification/dst/watch.cpp)
target_link_libraries(watch_dst PRIVATE etcd::client)
add_test(NAME watch_dst COMMAND watch_dst)

add_executable(watch_stream watch_stream.cpp)
target_include_directories(watch_stream PRIVATE "${PROJECT_BINARY_DIR}")
target_link_libraries(watch_stream PRIVATE etcd::client gRPC::grpc++ protobuf::libprotobuf)
add_test(NAME watch_stream COMMAND watch_stream)
set_tests_properties(watch_stream PROPERTIES TIMEOUT 30)

if(ETCD_TEST_BINARY)
  add_executable(watch_member watch_member.cpp)
  target_link_libraries(watch_member PRIVATE etcd::client Threads::Threads)
  add_test(NAME watch_member COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../verification/dst/watch_member.py"
    "$<TARGET_FILE:watch_member>" "${ETCD_TEST_BINARY}")
  set_tests_properties(watch_member PROPERTIES TIMEOUT 50)
endif()

add_executable(lease_dst ../verification/dst/lease.cpp)
target_compile_features(lease_dst PRIVATE cxx_std_17)
add_test(NAME lease_dst COMMAND lease_dst)

add_executable(trace_contract trace_contract.cpp)
target_compile_features(trace_contract PRIVATE cxx_std_17)
add_test(NAME trace_contract COMMAND trace_contract)

add_executable(scenario_dst scenario.cpp)
target_compile_features(scenario_dst PRIVATE cxx_std_20)
# Refresh replay identity when the simulation or the checked decisions change.
set(scenario_inputs "")
foreach(input IN ITEMS scenario.cpp trace.hpp ../src/lease_state.hpp
    ../src/unary_decision.hpp ../verification/dst/store.hpp ../verification/dst/scheduler.hpp)
  set(path "${CMAKE_CURRENT_SOURCE_DIR}/${input}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
  file(SHA256 "${path}" digest)
  string(APPEND scenario_inputs "${digest}")
endforeach()
string(SHA256 scenario_id "${scenario_inputs}:${CMAKE_CXX_FLAGS}")
set(toolchain "${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}-${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}")
target_compile_definitions(scenario_dst PRIVATE
  SCENARIO_BUILD="${toolchain}-$<CONFIG>-${scenario_id}")
add_test(NAME scenario_dst COMMAND "${CMAKE_COMMAND}"
  "-DRUNNER=$<TARGET_FILE:scenario_dst>" -P "${CMAKE_CURRENT_SOURCE_DIR}/scenario_test.cmake")
set_tests_properties(scenario_dst PROPERTIES TIMEOUT 30)
