#pragma once

#include "iova.h"
#include "syscall_error.h"
#include "unique_mmap.h"
#include "unique_fd.h"

#include <expected>
#include <utility>

#include <linux/vfio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

namespace nvmelab {

class dma_buffer {
public:
  dma_buffer() = default;

  dma_buffer(
    unique_mmap host,
    iova_t iova,
    fd_t container
  );

  ~dma_buffer();

  dma_buffer(dma_buffer const&) = delete;
  dma_buffer(dma_buffer&&) noexcept;
  auto operator=(dma_buffer const&) -> dma_buffer& = delete;
  auto operator=(dma_buffer&&) noexcept -> dma_buffer&;

  auto host() const -> void* { return host_.get(); }
  auto iova() const -> iova_t { return iova_; }
  auto size() const -> std::size_t { return host_.size(); }

private:
  unique_mmap host_;
  iova_t iova_{0};
  fd_t container_{-1};
};

inline auto make_dma_buffer(fd_t container, iova_allocator& iova_alloc, std::size_t size)
  -> std::expected<dma_buffer, failure>
{
  // Must be page-aligned!
  size = align_up(size, 4096);

  auto host_result = make_mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_SHARED, -1, 0);
  if (!host_result.has_value()) {
    return std::unexpected(failure{"make_dma_buffer - mmap", host_result.error()});
  }

  auto host = std::move(host_result.value());
  auto iova = iova_alloc.allocate(size);

  ::vfio_iommu_type1_dma_map map{};
  map.argsz = sizeof(map);
  map.flags = VFIO_DMA_MAP_FLAG_READ | VFIO_DMA_MAP_FLAG_WRITE;
  map.vaddr = reinterpret_cast<uint64_t>(host.get());
  map.iova = iova;
  map.size = size;

  auto map_result = ::ioctl(container, VFIO_IOMMU_MAP_DMA, &map);
  if (map_result != 0) {
    return std::unexpected(failure{"VFIO_IOMMU_MAP_DMA", syscall_error{errno}});
  }

  return dma_buffer{std::move(host), iova, container};
}

inline dma_buffer::dma_buffer(
  unique_mmap host,
  iova_t iova,
  fd_t container
) :
  host_(std::move(host)),
  iova_(iova),
  container_(container)
{ }

inline dma_buffer::~dma_buffer() {
  if (!host_.valid()) {
    return;
  }

  ::vfio_iommu_type1_dma_unmap unmap{};
  unmap.argsz = sizeof(unmap);
  unmap.iova = iova_;
  unmap.size = host_.size();
  ::ioctl(container_, VFIO_IOMMU_UNMAP_DMA, &unmap);
}

inline dma_buffer::dma_buffer(dma_buffer&& other) noexcept :
  host_(std::move(other.host_)),
  iova_(other.iova_),
  container_(other.container_)
{ }

inline auto dma_buffer::operator=(dma_buffer&& other) noexcept -> dma_buffer& {
  std::swap(host_, other.host_);
  std::swap(iova_, other.iova_);
  std::swap(container_, other.container_);
  return *this;
}

}
