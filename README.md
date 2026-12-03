# Custom Memory Allocator

A small, single-threaded variable-size allocator for Windows. It reserves a
bounded address range with `VirtualAlloc`, commits pages as allocations need
them, and manages the committed region with a first-fit free list. Freed
adjacent blocks are coalesced.

## Build and test

From a Visual Studio Developer PowerShell or another shell with CMake and MSVC:

```powershell
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

## Basic use

```cpp
#include "memory_allocator.hpp"

MemoryAllocator allocator(64 * 1024, 16 * 1024 * 1024);
void* memory = allocator.allocate(256, 64);
if (memory != nullptr) {
    // Use the memory.
    allocator.deallocate(memory);
}
```

The constructor throws if it cannot reserve or initially commit memory, or if
the capacities are invalid. `allocate` returns `nullptr` for invalid
alignments, exhaustion, or a later page-commit failure. `deallocate` returns
`false` for a pointer that was not returned by this allocator or was already
freed. The allocator releases its entire reserved region when it is destroyed,
so ensure no code continues to use its allocations afterward.

This initial version is not thread-safe. It does not call constructors or
destructors for objects placed in the allocated memory.
