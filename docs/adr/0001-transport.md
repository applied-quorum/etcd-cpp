# ADR 0001 · Isolate native gRPC

**Selected for initial design.** This records a planning decision. Community ratification is pending.

The production adapter will use gRPC C++ and Protobuf. Protocol state machines consume typed events and own deadlines. Generated types stay private. The deterministic simulator implements the same boundary.

The JSON gateway adds translation and complicates stream parity. Implementing HTTP/2 directly increases protocol maintenance. Revisit CompletionQueue and then an alternative transport only after comparable profiles identify a material bottleneck. Verify the simulator-only build without transport dependencies.
