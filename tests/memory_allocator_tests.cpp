#include "memory_allocator.hpp"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>

namespace {

void test_allocation_and_alignment() {
    MemoryAllocator allocator(4096, 64 * 1024);
    auto* first = static_cast<unsigned char*>(allocator.allocate(37));
    auto* aligned = allocator.allocate(113, 64);
    auto* over_aligned = allocator.allocate(32, 4096);
    void* zero_size = allocator.allocate(0);

    assert(first != nullptr);
    assert(aligned != nullptr);
    assert(over_aligned != nullptr);
    assert(zero_size != nullptr);
    assert(reinterpret_cast<std::uintptr_t>(aligned) % 64 == 0);
    assert(reinterpret_cast<std::uintptr_t>(over_aligned) % 4096 == 0);

    std::memset(first, 0xA5, 37);
    for (int index = 0; index < 37; ++index) {
        assert(first[index] == 0xA5);
    }
}

void test_reuse_and_coalescing() {
    MemoryAllocator allocator(4096, 4096);
    void* first = allocator.allocate(512);
    void* second = allocator.allocate(512);
    void* third = allocator.allocate(512);
    assert(first != nullptr && second != nullptr && third != nullptr);

    assert(allocator.deallocate(first));
    assert(allocator.deallocate(second));
    void* combined = allocator.allocate(900);
    assert(combined != nullptr);

    assert(allocator.deallocate(combined));
    assert(allocator.deallocate(third));
    assert(allocator.allocate(3000) != nullptr);
}

void test_growth_and_capacity_limit() {
    MemoryAllocator allocator(0, 8192);
    assert(allocator.committed() == 0);

    void* allocation = allocator.allocate(6000);
    assert(allocation != nullptr);
    assert(allocator.committed() > 0);
    assert(allocator.committed() <= allocator.capacity());
    assert(allocator.allocate(6000) == nullptr);
}

void test_invalid_requests_and_free() {
    MemoryAllocator allocator(4096, 4096);
    assert(allocator.allocate(16, 3) == nullptr);
    assert(allocator.deallocate(nullptr));

    int outside = 0;
    assert(!allocator.deallocate(&outside));

    void* allocation = allocator.allocate(32);
    assert(allocation != nullptr);
    assert(!allocator.deallocate(static_cast<unsigned char*>(allocation) + 1));
    assert(allocator.deallocate(allocation));
    assert(!allocator.deallocate(allocation));
}

} // namespace

int main() {
    test_allocation_and_alignment();
    test_reuse_and_coalescing();
    test_growth_and_capacity_limit();
    test_invalid_requests_and_free();
    std::cout << "All memory allocator tests passed.\n";
}
