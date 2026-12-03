#pragma once

#include <cstddef>

class MemoryAllocator final {
public:
    explicit MemoryAllocator(
        std::size_t initial_capacity = 64 * 1024,
        std::size_t maximum_capacity = 16 * 1024 * 1024);
    ~MemoryAllocator();

    MemoryAllocator(const MemoryAllocator&) = delete;
    MemoryAllocator& operator=(const MemoryAllocator&) = delete;
    MemoryAllocator(MemoryAllocator&&) = delete;
    MemoryAllocator& operator=(MemoryAllocator&&) = delete;

    // Returns nullptr for invalid alignment, exhaustion, or a commit failure.
    void* allocate(
        std::size_t size,
        std::size_t alignment = alignof(std::max_align_t)) noexcept;

    // A null pointer is a successful no-op. Returns false for pointers that
    // were not returned by this allocator or have already been deallocated.
    bool deallocate(void* pointer) noexcept;

    std::size_t capacity() const noexcept;
    std::size_t committed() const noexcept;

private:
    struct BlockHeader;

    bool grow(std::size_t minimum_bytes) noexcept;
    BlockHeader* find_free_block(
        std::size_t size,
        std::size_t alignment,
        std::size_t& allocation_size,
        void*& user_pointer) const noexcept;
    void add_free_block(BlockHeader* block) noexcept;
    void remove_free_block(BlockHeader* block) noexcept;

    void* region_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t committed_ = 0;
    std::size_t page_size_ = 0;
    BlockHeader* free_list_ = nullptr;
    BlockHeader* last_block_ = nullptr;
};
