#pragma once

#include <cstddef>
#include <utility>

#include <sys/mman.h>

namespace nvmelab {

class unique_mmap {
public:
  unique_mmap() = default;

  unique_mmap(void* addr, std::size_t len) : addr_(addr), len_(len) { }
  ~unique_mmap() { if (valid()) { ::munmap(addr_, len_); } }

  unique_mmap(unique_mmap const&) = delete;
  unique_mmap(unique_mmap&&) noexcept;
  auto operator=(unique_mmap const&) -> unique_mmap& = delete;
  auto operator=(unique_mmap&&) noexcept -> unique_mmap&;

  auto get() const -> void* { return addr_; }
  auto size() const -> std::size_t { return len_; }

  auto valid() const -> bool { return addr_ != nullptr && addr_ != MAP_FAILED; }

private:
  void* addr_ = nullptr;
  std::size_t len_ = 0;
};

inline unique_mmap::unique_mmap(unique_mmap&& other) noexcept :
  addr_(std::exchange(other.addr_, nullptr)),
  len_(std::exchange(other.len_, 0))
{ }

inline auto unique_mmap::operator=(unique_mmap&& other) noexcept -> unique_mmap& {
  std::swap(addr_, other.addr_);
  std::swap(len_, other.len_);
  return *this;
}

}
