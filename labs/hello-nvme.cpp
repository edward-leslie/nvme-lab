#include "controller_registers.h"
#include "unique_fd.h"
#include "unique_mmap.h"

#include <cerrno>
#include <cstring>
#include <expected>
#include <format>
#include <print>
#include <string>

#include <fcntl.h>
#include <linux/vfio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

using namespace nvmelab;

// The group is defined by this symlink: /sys/bus/pci/devices/0000:01:00.0/iommu_group.
// In the future, we will need write code to derive that.
constexpr char const* VFIO_GROUP{"/dev/vfio/7"};

constexpr int VFIO_MODEL{VFIO_TYPE1_IOMMU};

// Need to figure out how to derive this.
constexpr char const* NVME_DEVICE_PCI_ADDR{"0000:01:00.0"};

using error_message_t = std::string;

auto get_vfio_container() -> std::expected<unique_fd, error_message_t>  {
  static constexpr char const* VFIO_CONTAINER_PATH{"/dev/vfio/vfio"};

  auto fd = unique_fd(::open(VFIO_CONTAINER_PATH, O_RDWR));
  if (fd.get() < 0) {
    return std::unexpected(std::format(
      "get_vfio_container - open({}) failed; {}", VFIO_CONTAINER_PATH, std::strerror(errno)
    ));
  }

  auto get_api_version = ::ioctl(fd.get(), VFIO_GET_API_VERSION);
  if (get_api_version != VFIO_API_VERSION) {
    return std::unexpected("get_vfio_container - get_api_version != VFIO_API_VERSION");
  }

  auto check_extension = ::ioctl(fd.get(), VFIO_CHECK_EXTENSION, VFIO_TYPE1_IOMMU);
  if (check_extension < 1) {
    return std::unexpected("get_vfio_container - check_extension(VFIO_TYPE1_IOMMU) is 0");
  }

  return fd;
}

auto get_vfio_group(char const* path) -> std::expected<unique_fd, error_message_t> {
  auto fd = unique_fd(::open(path, O_RDWR));
  if (fd.get() < 0) {
    return std::unexpected(std::format(
      "get_vfio_group - open({}) failed; {}", path, std::strerror(errno)
    ));
  }

  ::vfio_group_status vfio_group_status{};
  vfio_group_status.argsz = sizeof(vfio_group_status);
  auto get_group_status = ::ioctl(fd.get(), VFIO_GROUP_GET_STATUS, &vfio_group_status);
  if (get_group_status != 0) {
    return std::unexpected(std::format(
      "get_vfio_group - get_group_status failed for {}; {}", path, std::strerror(errno)
    ));
  }

  auto viable = vfio_group_status.flags & VFIO_GROUP_FLAGS_VIABLE;
  if (!viable) {
    return std::unexpected(std::format(
      "get_vfio_group - VFIO_GROUP_GET_STATUS not viable for {}", path
    ));
  }

  return fd;
}

auto set_vfio_group_container(unique_fd const& vfio_group, unique_fd const& vfio_container) -> std::expected<void, error_message_t> {
  // Must be passed as a pointer to the integer.
  auto vfio_container_fd = vfio_container.get();
  auto set_group_result = ::ioctl(vfio_group.get(), VFIO_GROUP_SET_CONTAINER, &vfio_container_fd);
  if (set_group_result != 0) {
    return std::unexpected(std::format(
      "set_vfio_group_container - VFIO_GROUP_SET_CONTAINER failed; {}", std::strerror(errno)
    ));
  }

  return {};
}

auto select_iommu_model(unique_fd const& vfio_container, int model) -> std::expected<void, error_message_t> {
  // This must be done after we have set the container to a group. The kernel needs to know which hardware backs
  // the container, which it learns from the group.
  auto set_iommu_result = ::ioctl(vfio_container.get(), VFIO_SET_IOMMU, model);
  if (set_iommu_result != 0) {
    return std::unexpected(std::format(
      "select_iommu_model - VFIO_SET_IOMMU failed; {}", std::strerror(errno)
    ));
  }

  return {};
}

auto get_device_fd(unique_fd const& group, char const* pci_addr) -> std::expected<unique_fd, error_message_t> {
  auto fd = unique_fd(::ioctl(group.get(), VFIO_GROUP_GET_DEVICE_FD, pci_addr));
  if (fd.get() < 0) {
    return std::unexpected(std::format(
      "get_device_fd - VFIO_GROUP_GET_DEVICE_FD failed; {}", std::strerror(errno)
    ));
  }

  return fd;
}

auto map_device_bar0(unique_fd const& device) -> std::expected<unique_mmap, error_message_t> {
  ::vfio_region_info vfio_region_info{};
  vfio_region_info.argsz = sizeof(vfio_region_info);
  vfio_region_info.index = VFIO_PCI_BAR0_REGION_INDEX;

  auto get_device_region_info_result = ::ioctl(device.get(), VFIO_DEVICE_GET_REGION_INFO, &vfio_region_info);
  if (get_device_region_info_result < 0) {
    return std::unexpected(std::format(
      "map_device_bar0 - VFIO_DEVICE_GET_REGION_INFO failed; {}", std::strerror(errno)
    ));
  }

  if (!(vfio_region_info.flags & VFIO_REGION_INFO_FLAG_MMAP)) {
    return std::unexpected(std::format(
      "map_device_bar0 - VFIO_DEVICE_GET_REGION_INFO not mmapable"
    ));
  }

  auto* ptr = ::mmap(
    nullptr,
    vfio_region_info.size,
    PROT_READ | PROT_WRITE,
    MAP_SHARED,
    device.get(),
    vfio_region_info.offset
  );
  if (ptr == MAP_FAILED) {
    return std::unexpected(std::format(
      "map_device_bar0 - mmap failed; {}", std::strerror(errno)
    ));
  }

  return unique_mmap(ptr, vfio_region_info.size);
}

int main() {
  auto vfio_container_result = get_vfio_container();
  if (vfio_container_result.has_value()) {
    std::println("vfio container!");
  } else {
    std::println(stderr, "failed to get vfio container; {}", vfio_container_result.error());
    std::exit(1);
  }
  
  auto vfio_group_result = get_vfio_group(VFIO_GROUP);
  if (vfio_group_result.has_value()) {
    std::println("vfio group!");
  } else {
    std::println(stderr, "failed to get vfio group; {}", vfio_group_result.error());
    std::exit(1);
  }

  auto vfio_container = std::move(vfio_container_result.value());
  auto vfio_group = std::move(vfio_group_result.value());

  auto set_vfio_group_container_result = set_vfio_group_container(vfio_group, vfio_container);
  if (set_vfio_group_container_result.has_value()) {
    std::println("vfio set group container!");
  } else {
    std::println(stderr, "failed to set vfio group container; {}", set_vfio_group_container_result.error());
    std::exit(1);
  }

  auto select_iommu_model_result = select_iommu_model(vfio_container, VFIO_MODEL);
  if (select_iommu_model_result.has_value()) {
    std::println("vfio selected model!");
  } else {
    std::println(stderr, "failed to select vfio model; {}", select_iommu_model_result.error());
    std::exit(1);
  }

  auto device_fd_result = get_device_fd(vfio_group, NVME_DEVICE_PCI_ADDR);
  if (device_fd_result.has_value()) {
    std::println("vfio device fd!");
  } else {
    std::println(stderr, "failed to get device fd; {}", device_fd_result.error());
    std::exit(1);
  }

  auto device_fd = std::move(device_fd_result.value());
  
  auto device_bar0_map_result = map_device_bar0(device_fd);
  if (device_bar0_map_result.has_value()) {
    std::println("vfio device bar0 mapped!");
  } else {
    std::println(stderr, "failed to map device bar0; {}", device_bar0_map_result.error());
    std::exit(1);
  }

  auto ctrl_regs = controller_registers(std::move(device_bar0_map_result.value()));
  
  // We're talking to the device!
  auto cap = ctrl_regs.cap();
  auto vs = ctrl_regs.vs();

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

  return 0;
}
