#pragma once

#include "bits.h"
#include "iova.h"

#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace nvmelab {

// §3.1.4 - Controller Properties

// CAP — Controller Capabilities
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

// VS — Version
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

// CC — Controller Configuration
struct controller_configuration {
  uint32_t raw;

  // EN [00] — Enable
  auto en() const -> bool { return bits(raw, 0, 0); }
  auto enabled() const -> bool { return en(); }
  auto set_enabled(bool on) -> controller_configuration&;

  // CSS [06:04] — I/O Command Set Selected
  auto css() const -> uint32_t { return bits(raw, 6, 4); }

  // MPS [10:07] — Memory Page Size - 2^(12 + MPS) bytes
  auto mps() const -> uint32_t { return bits(raw, 10, 7); }
  auto memory_page_size() const -> std::size_t { return std::size_t{1} << (12 + mps()); }
  auto set_memory_page_size(std::size_t bytes) -> controller_configuration&;

  // IOSQES [19:16] — I/O Submission Queue Entry Size - 2^IOSQES bytes
  auto iosqes() const -> uint32_t { return bits(raw, 19, 16); }
  auto io_submission_queue_entry_size() const -> std::size_t { return std::size_t{1} << iosqes(); }
  auto set_io_submission_queue_entry_size(std::size_t bytes) -> controller_configuration&;

  // IOCQES [23:20] — I/O Completion Queue Entry Size - 2^IOCQES bytes
  auto iocqes() const -> uint32_t { return bits(raw, 23, 20); }
  auto io_completion_queue_entry_size() const -> std::size_t { return std::size_t{1} << iocqes(); }
  auto set_io_completion_queue_entry_size(std::size_t bytes) -> controller_configuration&;
};

// CSTS — Controller Status
struct controller_status {
  uint32_t raw;

  // RDY [00] — Ready
  auto rdy() const -> bool { return bits(raw, 0, 0); }
  auto ready() const -> bool { return rdy(); }

  // CFS [01] — Controller Fatal Status
  auto cfs() const -> bool { return bits(raw, 1, 1); }
  auto controller_fatal_status() const -> bool { return cfs(); }
};

// AQA — Admin Queue Attributes
struct admin_queue_attributes {
  uint32_t raw;

  // ASQS [11:00] — Admin Submission Queue Size - 0-based
  auto asqs() const -> uint32_t { return bits(raw, 11, 0); }
  auto admin_submission_queue_size() const -> uint32_t { return asqs() + 1; }
  auto set_admin_submission_queue_size(uint32_t entries) -> admin_queue_attributes&;

  // ACQS [27:16] — Admin Completion Queue Size - 0-based
  auto acqs() const -> uint32_t { return bits(raw, 27, 16); }
  auto admin_completion_queue_size() const -> uint32_t { return acqs() + 1; }
  auto set_admin_completion_queue_size(uint32_t entries) -> admin_queue_attributes&;
};

// ASQ — Admin Submission Queue Base Address
struct admin_submission_queue_base {
  uint64_t raw;

  // ASQB [63:12] — Admin Submission Queue Base - 4 KiB aligned IOVA, low 12 bits reserved
  auto asqb() const -> uint64_t { return bits(raw, 63, 12); }
  auto address() const -> iova_t { return asqb() << 12; }
  auto set_address(iova_t iova) -> admin_submission_queue_base&;
};

// ACQ — Admin Completion Queue Base Address
struct admin_completion_queue_base {
  uint64_t raw;

  // ACQB [63:12] — Admin Completion Queue Base - 4 KiB aligned IOVA, low 12 bits reserved
  auto acqb() const -> uint64_t { return bits(raw, 63, 12); }
  auto address() const -> iova_t { return acqb() << 12; }
  auto set_address(iova_t iova) -> admin_completion_queue_base&;
};

// Setters are defined out of line to keep the layouts above readable. Each one inverts
// the transform its cooked getter applies: bytes/entries in, spec-encoded field out.

inline auto controller_configuration::set_enabled(bool on) -> controller_configuration& {
  raw = deposit(raw, 0, 0, uint32_t{on});
  return *this;
}

inline auto controller_configuration::set_memory_page_size(std::size_t bytes) -> controller_configuration& {
  raw = deposit(raw, 10, 7, uint32_t(std::countr_zero(bytes) - 12));
  return *this;
}

inline auto controller_configuration::set_io_submission_queue_entry_size(std::size_t bytes) -> controller_configuration& {
  raw = deposit(raw, 19, 16, uint32_t(std::countr_zero(bytes)));
  return *this;
}

inline auto controller_configuration::set_io_completion_queue_entry_size(std::size_t bytes) -> controller_configuration& {
  raw = deposit(raw, 23, 20, uint32_t(std::countr_zero(bytes)));
  return *this;
}

inline auto admin_queue_attributes::set_admin_submission_queue_size(uint32_t entries) -> admin_queue_attributes& {
  raw = deposit(raw, 11, 0, entries - 1);
  return *this;
}

inline auto admin_queue_attributes::set_admin_completion_queue_size(uint32_t entries) -> admin_queue_attributes& {
  raw = deposit(raw, 27, 16, entries - 1);
  return *this;
}

inline auto admin_submission_queue_base::set_address(iova_t iova) -> admin_submission_queue_base& {
  raw = deposit(raw, 63, 12, iova >> 12);
  return *this;
}

inline auto admin_completion_queue_base::set_address(iova_t iova) -> admin_completion_queue_base& {
  raw = deposit(raw, 63, 12, iova >> 12);
  return *this;
}

}
