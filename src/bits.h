#pragma once

#include <concepts>

namespace nvmelab {

// Note: [lo, hi] are inclusive, and the arguments are listed hi then lo to match the
// NVMe Base Specification.

template <std::unsigned_integral T>
constexpr auto bits(T value, unsigned hi, unsigned lo) -> T {
  return (value >> lo) & ((T{1} << (hi - lo + 1)) - 1);
}

template <std::unsigned_integral T>
constexpr auto deposit(T value, unsigned hi, unsigned lo, T field) -> T {
  T const mask = (T{1} << (hi - lo + 1)) - 1;
  return (value & ~(mask << lo)) | ((field & mask) << lo);
}

}
