#pragma once

#include <cstddef>
#include <cstdint>

namespace nvmelab {

// Round value up to the next multiple of alignment, which must be a power of two.
constexpr auto align_up(uint64_t value, uint64_t alignment) -> uint64_t {
  return (value + (alignment - 1)) & ~(alignment - 1);
}

class iova_allocator {
public:
  iova_allocator() : next_(0x10000) { }

  explicit iova_allocator(uint64_t base) : next_(base) { }

  auto allocate(std::size_t size, uint64_t alignment = 4096) -> uint64_t;

private:
  uint64_t next_;
};

inline auto iova_allocator::allocate(std::size_t size, uint64_t alignment) -> uint64_t {
  next_ = align_up(next_, alignment);
  auto iova = next_;
  next_ += size;
  return iova;
}

}
