#pragma once

#include <utility>

#include <unistd.h>

namespace nvmelab {

using fd_t = int;

class unique_fd {
public:
  unique_fd() = default;

  explicit unique_fd(fd_t fd) : fd_(fd) { }

  ~unique_fd() { if (fd_ > -1) { ::close(get()); } }

  unique_fd(unique_fd const&) = delete;
  auto operator=(unique_fd const&) -> unique_fd& = delete;

  unique_fd(unique_fd&&) noexcept;
  auto operator=(unique_fd&&) noexcept -> unique_fd&;

  auto get() const -> fd_t { return fd_; }

private:
  fd_t fd_ = -1;
};

inline unique_fd::unique_fd(unique_fd&& other) noexcept :
  fd_(std::exchange(other.fd_, -1))
{ }

inline auto unique_fd::operator=(unique_fd&& other) noexcept -> unique_fd& {
  std::swap(fd_, other.fd_);
  return *this;
}

}
