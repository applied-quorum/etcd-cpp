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
