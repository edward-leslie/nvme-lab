#pragma once

#include <cstddef>
#include <cstdint>

namespace nvmelab {

using iova_t = uint64_t;

// Round value up to the next multiple of alignment, which must be a power of two.
constexpr auto align_up(iova_t value, uint64_t alignment) -> uint64_t {
  return (value + (alignment - 1)) & ~(alignment - 1);
}

class iova_allocator {
public:
  iova_allocator() : next_(0x10000) { }

  explicit iova_allocator(iova_t base) : next_(base) { }

  auto allocate(std::size_t size, iova_t alignment = 4096) -> iova_t;

private:
  iova_t next_;
};

inline auto iova_allocator::allocate(std::size_t size, iova_t alignment) -> iova_t {
  next_ = align_up(next_, alignment);
  auto iova = next_;
  next_ += size;
  return iova;
}

}
