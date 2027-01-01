# Build and install etcd-cpp

The library exposes key-value operations, transactions and experimental
prefix watches over a single plaintext gRPC channel. Use a disposable local
endpoint. The public client does not yet support leases or authentication.
See the [local example](../README.md) for a complete application.

## Build

Use CMake 3.22+, Ninja and a C++20 compiler. The default configuration
requires installed gRPC 1.51.1 and Protobuf 3.21.12 exactly. These versions
reproduce the discovery baseline. They are not a production support policy.
Install the matching protoc and grpc_cpp_plugin for tests.

On Debian 12, install g++, cmake, ninja-build, pkg-config, libgrpc++-dev,
libprotobuf-dev, protobuf-compiler, protobuf-compiler-grpc, libssl-dev and
zlib1g-dev. On macOS install grpc, protobuf and ninja through Homebrew,
provide CMake and Apple Clang, and add `-DETCD_USE_SYSTEM_VERSIONS=ON`
to the library configure command. This opts out of the exact pins. Keep
the tools, headers and runtime from a single compatible installation.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/build/prefix"
```

Use `-DBUILD_SHARED_LIBS=ON` for a shared library. Static builds use
position-independent code and link the installed transport dependencies
through the exported CMake target. Keep those dependencies on the consumer's
search path. For shared builds the runtime loader must find them.

## Use the installed package

Add the install prefix to CMAKE_PREFIX_PATH and use these lines in a
consumer project with an existing target named example.

```cmake
find_package(etcdClient CONFIG REQUIRED)
target_link_libraries(example PRIVATE etcd::client)
```

```cpp
#include <etcd/client.hpp>

int main() {
  auto client = etcd::Client::insecure("127.0.0.1", 2379);
  client.close();
}
```

The host accepts ASCII DNS labels, including dotted IPv4 text. Resolution
belongs to gRPC. Schemes, paths, IPv6 literals and trailing dots are outside
this first interface. Ports range from 1 through 65535. Construction validates
syntax and allocates a channel without waiting for server readiness.
`is_open()` reports ownership only. Moving transfers ownership. A self-move
preserves it. Closing a moved-from or closed handle is harmless. Externally
serialize access when moving, closing or destroying a handle.

## Reproduce the checks

```sh
bash tests/package.sh -DBUILD_SHARED_LIBS=OFF
bash tests/package.sh -DBUILD_SHARED_LIBS=ON
python3 -m venv build/proof
build/proof/bin/pip install z3-solver==4.13.3.0
build/proof/bin/python verification/ownership.py
```

Each script run moves the installed tree and builds three standalone
consumers in separate directories using C++17, 20 and 23. CMake records
the compiler ID and version in each configure log. The loopback probe
generates a test-only service, exercises the private unary reactor with a
deadline, then checks reuse after expiry. It does not contact etcd.

The Z3 model tracks one arbitrary implementation object. Across construction,
moves, replacement, close and destruction, the owner count plus the release
count must equal one. The monitor model explores notification ordering and
spurious wakeups under a mutex with one waiter and one terminal callback.
Negative controls copy ownership, leak an overwritten object and notify
after unlocking. The models check safety of these abstract transitions.
They assume standard library ownership and mutex semantics and do not prove
the C++ implementation, gRPC progress or a bounded shutdown time.
