#pragma once

#include "bits.h"
#include "unique_mmap.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace nvmelab {

// NVMe Base Specification - 3.1.4 (Controller Properties)

struct controller_capabilities {
  uint64_t raw;

  // MQES [15:00] — Maximum Queue Entries Supported - 0-based
  auto mqes() const -> uint32_t { return bits(raw, 15, 0); }
  auto maximum_queue_entries() const -> uint32_t { return mqes() + 1; }

  // CQR [16] — Contiguous Queues Required
  auto cqr() const -> bool { return bits(raw, 16, 16); }
  auto contiguous_queues_required() const -> bool { return cqr(); }

  // TO [31:24] — Timeout - 500 ms units
  auto to() const -> uint32_t { return bits(raw, 31, 24); }
  auto timeout() const -> std::chrono::milliseconds { return std::chrono::milliseconds{to() * 500}; }

  // DSTRD [35:32] — Doorbell Stride - 2^(2 + DSTRD) bytes
  auto dstrd() const -> uint32_t { return bits(raw, 35, 32); }
  auto doorbell_stride() const -> std::size_t { return std::size_t{1} << (2 + dstrd()); }

  // CSS [44:37] — Command Sets Supported
  auto css() const -> uint32_t { return bits(raw, 44, 37); }
  auto supports_nvm_command_set() const -> bool { return bits(css(), 0, 0); }
  auto supports_io_command_set() const -> bool { return bits(css(), 6, 6); }
  auto supports_no_io_command_set() const -> bool { return bits(css(), 7, 7); }

  // MPSMIN [51:48] — Minimum Host Memory Page Size - 2^(12 + MPSMIN) bytes
  auto mpsmin() const -> uint32_t { return bits(raw, 51, 48); }
  auto minimum_memory_page_size() const -> std::size_t { return std::size_t{1} << (12 + mpsmin()); }

  // MPSMAX [55:52] — Maximum Host Memory Page Size - 2^(12 + MPSMAX) bytes
  auto mpsmax() const -> uint32_t { return bits(raw, 55, 52); }
  auto maximum_memory_page_size() const -> std::size_t { return std::size_t{1} << (12 + mpsmax()); }
};

struct controller_version {
  uint32_t raw;

  // MJR [31:16] — Major Version Number
  auto mjr() const -> uint32_t { return bits(raw, 31, 16); }
  auto major_version() const -> uint32_t { return mjr(); }

  // MNR [15:08] — Minor Version Number
  auto mnr() const -> uint32_t { return bits(raw, 15, 8); }
  auto minor_version() const -> uint32_t { return mnr(); }

  // TER [07:00] — Tertiary Version Number
  auto ter() const -> uint32_t { return bits(raw, 7, 0); }
  auto tertiary_version() const -> uint32_t { return ter(); }
};

class controller_registers {
public:
  explicit controller_registers(unique_mmap region) : region_(std::move(region)) { }

  controller_registers(controller_registers const&) = delete;
  controller_registers(controller_registers&&) = default;
  auto operator=(controller_registers const&) -> controller_registers& = delete;
  auto operator=(controller_registers&&) -> controller_registers& = default;

  auto cap() const -> controller_capabilities { return { read64(0x00) }; }
  auto vs() const -> controller_version { return { read32(0x08) }; }

private: // Accessors
  auto base() const -> volatile uint8_t* { return static_cast<volatile uint8_t*>(region_.get()); }

private: // Register Access
  auto read32(unsigned off) const -> uint32_t { return *reinterpret_cast<volatile uint32_t*>(base() + off); }
  auto write32(unsigned off, uint32_t value) -> void { *reinterpret_cast<volatile uint32_t*>(base() + off) = value; }

  auto read64(unsigned off) const -> uint64_t;
  auto write64(unsigned off, uint64_t value) -> void;

private: // Members
  unique_mmap region_;
};

inline auto controller_registers::read64(unsigned off) const -> uint64_t {
  // 64-bit registers are accessed as two 32-bit halves. The low dword first, the form the
  // spec sanctions and the form that some controllers require since a high-dword write can
  // be the latch.
  uint64_t lo = read32(off);
  uint64_t hi = read32(off + 4);
  return (hi << 32) | lo;
}

inline auto controller_registers::write64(unsigned off, uint64_t value) -> void {
  write32(off, static_cast<uint32_t>(value));
  write32(off + 4, static_cast<uint32_t>(value >> 32));
}

}
