#pragma once

#include "controller_properties.h"
#include "unique_mmap.h"

#include <cstdint>
#include <utility>

namespace nvmelab {

class controller_registers {
public:
  explicit controller_registers(unique_mmap region) : region_(std::move(region)) { }

  controller_registers(controller_registers const&) = delete;
  controller_registers(controller_registers&&) = default;
  auto operator=(controller_registers const&) -> controller_registers& = delete;
  auto operator=(controller_registers&&) -> controller_registers& = default;

  auto cap() const -> controller_capabilities { return { read64(0x00) }; }
  auto vs() const -> controller_version { return { read32(0x08) }; }
  auto cc() const -> controller_configuration { return { read32(0x14) }; }
  auto csts() const -> controller_status { return { read32(0x1c) }; }
  auto aqa() const -> admin_queue_attributes { return { read32(0x24) }; }
  auto asq() const -> admin_submission_queue_base { return { read64(0x28) }; }
  auto acq() const -> admin_completion_queue_base { return { read64(0x30) }; }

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
