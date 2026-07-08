#pragma once

#include <concepts>

namespace nvmelab {

// Per the NVMe base specification, the ranges are inclusive and listed high to low.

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
