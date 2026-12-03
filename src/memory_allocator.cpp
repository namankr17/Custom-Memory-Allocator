#include "memory_allocator.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <system_error>

struct alignas(std::max_align_t) MemoryAllocator::BlockHeader {
    std::size_t size;
    std::size_t previous_size;
    BlockHeader* next_free;
    BlockHeader* previous_free;
    void* user_pointer;
    bool is_free;
};

namespace {

constexpr std::size_t kGrowthChunk = 64 * 1024;
constexpr std::size_t kMinimumFreePayload = alignof(std::max_align_t);

bool is_power_of_two(std::size_t value) noexcept {
    return value != 0 && (value & (value - 1)) == 0;
}

bool checked_add(std::size_t left, std::size_t right, std::size_t& result) noexcept {
    if (left > (std::numeric_limits<std::size_t>::max)() - right) {
        return false;
    }
    result = left + right;
    return true;
}

bool round_up(
    std::size_t value,
    std::size_t alignment,
    std::size_t& result) noexcept {
    const std::size_t remainder = value % alignment;
    if (remainder == 0) {
        result = value;
        return true;
    }
    return checked_add(value, alignment - remainder, result);
}

bool align_address(
    std::uintptr_t address,
    std::size_t alignment,
    std::uintptr_t& result) noexcept {
    const std::uintptr_t remainder = address % alignment;
    const std::uintptr_t padding =
        remainder == 0 ? 0 : static_cast<std::uintptr_t>(alignment) - remainder;
    if (address > (std::numeric_limits<std::uintptr_t>::max)() - padding) {
        return false;
    }
    result = address + padding;
    return true;
}

} // namespace

MemoryAllocator::MemoryAllocator(
    std::size_t initial_capacity,
    std::size_t maximum_capacity) {
    SYSTEM_INFO system_info{};
    GetSystemInfo(&system_info);
    page_size_ = system_info.dwPageSize;

    if (page_size_ == 0 || maximum_capacity == 0) {
        throw std::invalid_argument("Allocator capacities must be non-zero.");
    }

    std::size_t rounded_maximum = 0;
    std::size_t rounded_initial = 0;
    if (!round_up(maximum_capacity, page_size_, rounded_maximum) ||
        !round_up(initial_capacity, page_size_, rounded_initial) ||
        rounded_initial > rounded_maximum) {
        throw std::invalid_argument("Allocator capacity is invalid or too large.");
    }

    region_ = VirtualAlloc(
        nullptr,
        rounded_maximum,
        MEM_RESERVE,
        PAGE_NOACCESS);
    if (region_ == nullptr) {
        throw std::system_error(
            static_cast<int>(GetLastError()),
            std::system_category(),
            "VirtualAlloc could not reserve the allocator region");
    }
    capacity_ = rounded_maximum;

    if (rounded_initial != 0 &&
        !VirtualAlloc(region_, rounded_initial, MEM_COMMIT, PAGE_READWRITE)) {
        const DWORD error = GetLastError();
        VirtualFree(region_, 0, MEM_RELEASE);
        region_ = nullptr;
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "VirtualAlloc could not commit the initial allocator region");
    }

    if (rounded_initial != 0) {
        committed_ = rounded_initial;
        auto* first = static_cast<BlockHeader*>(region_);
        first->size = committed_;
        first->previous_size = 0;
        first->next_free = nullptr;
        first->previous_free = nullptr;
        first->user_pointer = nullptr;
        first->is_free = true;
        free_list_ = first;
        last_block_ = first;
    }
}

MemoryAllocator::~MemoryAllocator() {
    if (region_ != nullptr) {
        VirtualFree(region_, 0, MEM_RELEASE);
    }
}

void* MemoryAllocator::allocate(std::size_t size, std::size_t alignment) noexcept {
    if (!is_power_of_two(alignment)) {
        return nullptr;
    }
    if (size == 0) {
        size = 1;
    }

    std::size_t requested_growth = 0;
    if (!checked_add(sizeof(BlockHeader), sizeof(BlockHeader*), requested_growth) ||
        !checked_add(requested_growth, alignment - 1, requested_growth) ||
        !checked_add(requested_growth, size, requested_growth) ||
        !round_up(requested_growth, alignof(BlockHeader), requested_growth)) {
        return nullptr;
    }

    for (;;) {
        std::size_t allocation_size = 0;
        void* user_pointer = nullptr;
        BlockHeader* block =
            find_free_block(size, alignment, allocation_size, user_pointer);
        if (block != nullptr) {
            remove_free_block(block);

            const std::size_t remainder = block->size - allocation_size;
            const std::size_t minimum_split =
                sizeof(BlockHeader) + kMinimumFreePayload;
            if (remainder >= minimum_split) {
                auto* remainder_block = reinterpret_cast<BlockHeader*>(
                    reinterpret_cast<std::byte*>(block) + allocation_size);
                remainder_block->size = remainder;
                remainder_block->previous_size = allocation_size;
                remainder_block->next_free = nullptr;
                remainder_block->previous_free = nullptr;
                remainder_block->user_pointer = nullptr;
                remainder_block->is_free = true;

                auto* next_block = reinterpret_cast<BlockHeader*>(
                    reinterpret_cast<std::byte*>(remainder_block) + remainder);
                if (reinterpret_cast<std::byte*>(next_block) <
                    static_cast<std::byte*>(region_) + committed_) {
                    next_block->previous_size = remainder;
                } else {
                    last_block_ = remainder_block;
                }
                block->size = allocation_size;
                add_free_block(remainder_block);
            } else {
                allocation_size = block->size;
                auto* next_block = reinterpret_cast<BlockHeader*>(
                    reinterpret_cast<std::byte*>(block) + block->size);
                if (reinterpret_cast<std::byte*>(next_block) <
                    static_cast<std::byte*>(region_) + committed_) {
                    next_block->previous_size = block->size;
                }
            }

            block->is_free = false;
            block->user_pointer = user_pointer;
            block->next_free = nullptr;
            block->previous_free = nullptr;
            auto* prefix = static_cast<std::byte*>(user_pointer) - sizeof(BlockHeader*);
            std::memcpy(prefix, &block, sizeof(block));
            return user_pointer;
        }

        if (!grow(requested_growth)) {
            return nullptr;
        }
    }
}

bool MemoryAllocator::deallocate(void* pointer) noexcept {
    if (pointer == nullptr) {
        return true;
    }

    const auto region_start = reinterpret_cast<std::uintptr_t>(region_);
    const auto committed_end = region_start + committed_;
    const auto user_address = reinterpret_cast<std::uintptr_t>(pointer);
    if (user_address < region_start + sizeof(BlockHeader) + sizeof(BlockHeader*) ||
        user_address >= committed_end) {
        return false;
    }

    BlockHeader* candidate = nullptr;
    const auto* prefix = static_cast<const std::byte*>(pointer) - sizeof(BlockHeader*);
    std::memcpy(&candidate, prefix, sizeof(candidate));

    const auto candidate_address = reinterpret_cast<std::uintptr_t>(candidate);
    if (candidate_address < region_start ||
        candidate_address >= committed_end ||
        candidate_address % alignof(BlockHeader) != 0) {
        return false;
    }

    auto* block = static_cast<BlockHeader*>(region_);
    auto* const end = static_cast<std::byte*>(region_) + committed_;
    while (reinterpret_cast<std::byte*>(block) < end) {
        if (block->size < sizeof(BlockHeader) ||
            block->size % alignof(BlockHeader) != 0 ||
            block->size > static_cast<std::size_t>(end -
                reinterpret_cast<std::byte*>(block))) {
            return false;
        }
        if (block == candidate) {
            if (block->is_free || block->user_pointer != pointer) {
                return false;
            }
            break;
        }
        block = reinterpret_cast<BlockHeader*>(
            reinterpret_cast<std::byte*>(block) + block->size);
    }
    if (reinterpret_cast<std::byte*>(block) >= end) {
        return false;
    }

    block->is_free = true;
    block->user_pointer = nullptr;

    if (block->previous_size != 0) {
        auto* previous = reinterpret_cast<BlockHeader*>(
            reinterpret_cast<std::byte*>(block) - block->previous_size);
        if (previous->is_free) {
            remove_free_block(previous);
            previous->size += block->size;
            block = previous;
        }
    }

    auto* next = reinterpret_cast<BlockHeader*>(
        reinterpret_cast<std::byte*>(block) + block->size);
    if (reinterpret_cast<std::byte*>(next) < end && next->is_free) {
        remove_free_block(next);
        block->size += next->size;
    }

    if (reinterpret_cast<std::byte*>(block) + block->size == end) {
        last_block_ = block;
    } else {
        next = reinterpret_cast<BlockHeader*>(
            reinterpret_cast<std::byte*>(block) + block->size);
        next->previous_size = block->size;
    }
    add_free_block(block);
    return true;
}

std::size_t MemoryAllocator::capacity() const noexcept {
    return capacity_;
}

std::size_t MemoryAllocator::committed() const noexcept {
    return committed_;
}

bool MemoryAllocator::grow(std::size_t minimum_bytes) noexcept {
    if (committed_ >= capacity_) {
        return false;
    }

    std::size_t amount = (std::max)(minimum_bytes, kGrowthChunk);
    if (!round_up(amount, page_size_, amount)) {
        return false;
    }
    amount = (std::min)(amount, capacity_ - committed_);
    if (amount < minimum_bytes || amount == 0) {
        return false;
    }

    auto* const new_region = static_cast<std::byte*>(region_) + committed_;
    if (VirtualAlloc(new_region, amount, MEM_COMMIT, PAGE_READWRITE) == nullptr) {
        return false;
    }

    auto* new_block = reinterpret_cast<BlockHeader*>(new_region);
    new_block->size = amount;
    new_block->previous_size = last_block_ == nullptr ? 0 : last_block_->size;
    new_block->next_free = nullptr;
    new_block->previous_free = nullptr;
    new_block->user_pointer = nullptr;
    new_block->is_free = true;
    committed_ += amount;

    if (last_block_ != nullptr && last_block_->is_free) {
        remove_free_block(last_block_);
        last_block_->size += new_block->size;
        new_block = last_block_;
    } else {
        last_block_ = new_block;
    }
    add_free_block(new_block);
    return true;
}

MemoryAllocator::BlockHeader* MemoryAllocator::find_free_block(
    std::size_t size,
    std::size_t alignment,
    std::size_t& allocation_size,
    void*& user_pointer) const noexcept {
    for (BlockHeader* block = free_list_; block != nullptr; block = block->next_free) {
        const auto block_start = reinterpret_cast<std::uintptr_t>(block);
        const auto prefix_size = sizeof(BlockHeader) + sizeof(BlockHeader*);
        if (block_start >
            (std::numeric_limits<std::uintptr_t>::max)() - prefix_size) {
            continue;
        }
        const std::uintptr_t payload_start = block_start + prefix_size;

        std::uintptr_t aligned_payload = 0;
        if (!align_address(payload_start, alignment, aligned_payload) ||
            aligned_payload > (std::numeric_limits<std::uintptr_t>::max)() - size) {
            continue;
        }

        const auto block_end = block_start + block->size;
        const auto allocation_end = aligned_payload + size;
        std::size_t rounded_size = 0;
        if (allocation_end > block_end ||
            !round_up(
                static_cast<std::size_t>(allocation_end - block_start),
                alignof(BlockHeader),
                rounded_size) ||
            rounded_size > block->size) {
            continue;
        }

        allocation_size = rounded_size;
        user_pointer = reinterpret_cast<void*>(aligned_payload);
        return block;
    }
    return nullptr;
}

void MemoryAllocator::add_free_block(BlockHeader* block) noexcept {
    block->is_free = true;
    block->previous_free = nullptr;
    block->next_free = free_list_;
    if (free_list_ != nullptr) {
        free_list_->previous_free = block;
    }
    free_list_ = block;
}

void MemoryAllocator::remove_free_block(BlockHeader* block) noexcept {
    if (block->previous_free != nullptr) {
        block->previous_free->next_free = block->next_free;
    } else {
        free_list_ = block->next_free;
    }
    if (block->next_free != nullptr) {
        block->next_free->previous_free = block->previous_free;
    }
    block->next_free = nullptr;
    block->previous_free = nullptr;
}
