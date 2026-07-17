#include "controller_register_file.h"
#include "dma_buffer.h"
#include "iova.h"
#include "syscall_error.h"
#include "unique_fd.h"
#include "unique_mmap.h"

#include <cerrno>
#include <chrono>
#include <expected>
#include <format>
#include <print>

#include <fcntl.h>
#include <linux/vfio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

using namespace nvmelab;

// The group is defined by this symlink: /sys/bus/pci/devices/0000:01:00.0/iommu_group.
// In the future, we will need write code to derive that.
constexpr char const* VFIO_GROUP{"/dev/vfio/7"};

constexpr int VFIO_MODEL{VFIO_TYPE1_IOMMU};

// Need to figure out how to derive this.
constexpr char const* NVME_DEVICE_PCI_ADDR{"0000:01:00.0"};

auto get_vfio_container() -> std::expected<unique_fd, failure> {
  static constexpr char const* VFIO_CONTAINER_PATH{"/dev/vfio/vfio"};

  auto fd = unique_fd(::open(VFIO_CONTAINER_PATH, O_RDWR));
  if (fd.get() < 0) {
    return std::unexpected(failure{std::format("open({})", VFIO_CONTAINER_PATH), syscall_error{errno}});
  }

  auto get_api_version = ::ioctl(fd.get(), VFIO_GET_API_VERSION);
  if (get_api_version != VFIO_API_VERSION) {
    return std::unexpected(failure{"VFIO_GET_API_VERSION", logical_error{"unexpected API version"}});
  }

  auto check_extension = ::ioctl(fd.get(), VFIO_CHECK_EXTENSION, VFIO_TYPE1_IOMMU);
  if (check_extension < 1) {
    return std::unexpected(failure{"VFIO_CHECK_EXTENSION", logical_error{"VFIO_TYPE1_IOMMU unsupported"}});
  }

  return fd;
}

auto get_vfio_group(char const* path) -> std::expected<unique_fd, failure> {
  auto fd = unique_fd(::open(path, O_RDWR));
  if (fd.get() < 0) {
    return std::unexpected(failure{std::format("open({})", path), syscall_error{errno}});
  }

  ::vfio_group_status vfio_group_status{};
  vfio_group_status.argsz = sizeof(vfio_group_status);
  auto get_group_status = ::ioctl(fd.get(), VFIO_GROUP_GET_STATUS, &vfio_group_status);
  if (get_group_status != 0) {
    return std::unexpected(failure{std::format("VFIO_GROUP_GET_STATUS({})", path), syscall_error{errno}});
  }

  auto viable = vfio_group_status.flags & VFIO_GROUP_FLAGS_VIABLE;
  if (!viable) {
    return std::unexpected(failure{std::format("group {}", path), logical_error{"not viable"}});
  }

  return fd;
}

auto set_vfio_group_container(unique_fd const& vfio_group, unique_fd const& vfio_container) -> std::expected<void, failure> {
  // Must be passed as a pointer to the integer.
  auto vfio_container_fd = vfio_container.get();
  auto set_group_result = ::ioctl(vfio_group.get(), VFIO_GROUP_SET_CONTAINER, &vfio_container_fd);
  if (set_group_result != 0) {
    return std::unexpected(failure{"VFIO_GROUP_SET_CONTAINER", syscall_error{errno}});
  }

  return {};
}

auto select_iommu_model(unique_fd const& vfio_container, int model) -> std::expected<void, failure> {
  // This must be done after we have set the container to a group. The kernel needs to know which hardware backs
  // the container, which it learns from the group.
  auto set_iommu_result = ::ioctl(vfio_container.get(), VFIO_SET_IOMMU, model);
  if (set_iommu_result != 0) {
    return std::unexpected(failure{"VFIO_SET_IOMMU", syscall_error{errno}});
  }

  return {};
}

auto get_device_fd(unique_fd const& group, char const* pci_addr) -> std::expected<unique_fd, failure> {
  auto fd = unique_fd(::ioctl(group.get(), VFIO_GROUP_GET_DEVICE_FD, pci_addr));
  if (fd.get() < 0) {
    return std::unexpected(failure{"VFIO_GROUP_GET_DEVICE_FD", syscall_error{errno}});
  }

  return fd;
}

auto map_device_bar0(unique_fd const& device) -> std::expected<unique_mmap, failure> {
  ::vfio_region_info vfio_region_info{};
  vfio_region_info.argsz = sizeof(vfio_region_info);
  vfio_region_info.index = VFIO_PCI_BAR0_REGION_INDEX;

  auto get_device_region_info_result = ::ioctl(device.get(), VFIO_DEVICE_GET_REGION_INFO, &vfio_region_info);
  if (get_device_region_info_result < 0) {
    return std::unexpected(failure{"VFIO_DEVICE_GET_REGION_INFO", syscall_error{errno}});
  }

  if (!(vfio_region_info.flags & VFIO_REGION_INFO_FLAG_MMAP)) {
    return std::unexpected(failure{"BAR0 region", logical_error{"not mmappable"}});
  }

  auto mapping = make_mmap(
    nullptr,
    vfio_region_info.size,
    PROT_READ | PROT_WRITE,
    MAP_SHARED,
    device.get(),
    vfio_region_info.offset
  );
  if (!mapping) {
    return std::unexpected(failure{"mmap BAR0", mapping.error()});
  }

  return std::move(*mapping);
}

int main() {
  auto vfio_container_result = get_vfio_container();
  if (vfio_container_result.has_value()) {
    std::println("vfio container!");
  } else {
    std::println(stderr, "{}", message(vfio_container_result.error()));
    std::exit(1);
  }

  auto vfio_group_result = get_vfio_group(VFIO_GROUP);
  if (vfio_group_result.has_value()) {
    std::println("vfio group!");
  } else {
    std::println(stderr, "{}", message(vfio_group_result.error()));
    std::exit(1);
  }

  auto vfio_container = std::move(vfio_container_result.value());
  auto vfio_group = std::move(vfio_group_result.value());

  auto set_vfio_group_container_result = set_vfio_group_container(vfio_group, vfio_container);
  if (set_vfio_group_container_result.has_value()) {
    std::println("vfio set group container!");
  } else {
    std::println(stderr, "{}", message(set_vfio_group_container_result.error()));
    std::exit(1);
  }

  auto select_iommu_model_result = select_iommu_model(vfio_container, VFIO_MODEL);
  if (select_iommu_model_result.has_value()) {
    std::println("vfio selected model!");
  } else {
    std::println(stderr, "{}", message(select_iommu_model_result.error()));
    std::exit(1);
  }

  auto device_fd_result = get_device_fd(vfio_group, NVME_DEVICE_PCI_ADDR);
  if (device_fd_result.has_value()) {
    std::println("vfio device fd!");
  } else {
    std::println(stderr, "{}", message(device_fd_result.error()));
    std::exit(1);
  }

  auto device_fd = std::move(device_fd_result.value());

  auto device_bar0_map_result = map_device_bar0(device_fd);
  if (device_bar0_map_result.has_value()) {
    std::println("vfio device bar0 mapped!");
  } else {
    std::println(stderr, "{}", message(device_bar0_map_result.error()));
    std::exit(1);
  }

  auto controller_registers = controller_register_file(std::move(device_bar0_map_result.value()));

  // We're talking to the device!
  auto cap = controller_registers.cap();
  auto vs = controller_registers.vs();

  std::println();
  std::println("cap={:#x} vs={:#x}", cap.raw, vs.raw);

  // Raw fields, by spec acronym.
  std::println();
  std::println("vs:mjr={:#x} vs:mnr={:#x} vs:ter={:#x}", vs.mjr(), vs.mnr(), vs.ter());
  std::println("cap:mqes={:#x} cap:cqr={:#x} cap:to={:#x}", cap.mqes(), cap.cqr(), cap.to());
  std::println("cap:dstrd={:#x} cap:css={:#x}", cap.dstrd(), cap.css());
  std::println("cap:mpsmin={:#x} cap:mpsmax={:#x}", cap.mpsmin(), cap.mpsmax());

  // Interpreted values.
  std::println();
  std::println("nvme version {}.{}.{}", vs.major_version(), vs.minor_version(), vs.tertiary_version());
  std::println("maximum_queue_entries={}", cap.maximum_queue_entries());
  std::println("contiguous_queues_required={}", cap.contiguous_queues_required());
  std::println("timeout={}", cap.timeout());
  std::println("doorbell_stride={}B", cap.doorbell_stride());
  std::println(
    "supports_nvm_command_set={} supports_io_command_set={} supports_no_io_command_set={}",
    cap.supports_nvm_command_set(), cap.supports_io_command_set(), cap.supports_no_io_command_set()
  );
  std::println(
    "minimum_memory_page_size={}B maximum_memory_page_size={}B",
    cap.minimum_memory_page_size(), cap.maximum_memory_page_size()
  );
  std::println();

  // §3.5.1 — Memory-based Controller Initialization (PCIe)

  // Disable the controller. We need to do this to configure it.
  {
    // If the controller is enabled, disable it.
    auto cc = controller_registers.cc();
    if (cc.enabled()) {
      cc.set_enabled(false);
      controller_registers.write_cc(cc);
    }
  }

  // Wait for the controller to disable.
  auto controller_disable_timeout =
    std::chrono::steady_clock::now() + std::max(cap.timeout(), std::chrono::milliseconds(500));
  for (;;) {
    auto csts = controller_registers.csts();
    if (csts.controller_fatal_status()) {
      std::println(stderr, "{}", "controller failed");
      std::exit(1);
    }

    if (!csts.ready()) {
      break;
    }
  
    auto now = std::chrono::steady_clock::now();
    if (now > controller_disable_timeout) {
      std::println(stderr, "{}", "timed out waiting for controller to disable");
      std::exit(1);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }

  auto iova_alloc = iova_allocator{};
  auto admin_queue_dma_buffer_result = make_dma_buffer(
    vfio_container.get(), iova_alloc, 4096 * 2
  );
  if (admin_queue_dma_buffer_result.has_value()) {
    std::println("mapped dma buffer!");
  } else {
    std::println(stderr, "{}", message(admin_queue_dma_buffer_result.error()));
    std::exit(1);
  }

  return 0;
}
