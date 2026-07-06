#!/usr/bin/env bash
#
# Bind the emulated NVMe controller to vfio-pci so the userspace driver can claim
# it. Run INSIDE the guest, once per boot.
#
#   ./bind-vfio.sh [BDF]
#
# With no argument it auto-detects QEMU's emulated NVMe via sysfs (no pciutils
# dependency). The work needs root, so the script re-execs itself under sudo; the
# driver itself then also runs as root against /dev/vfio/<group>.
#
set -euo pipefail

# modprobe and the sysfs binds below need root. Re-exec under sudo if we aren't
# already root — the cloud image's default user has passwordless sudo, so this is
# seamless.
if [[ $EUID -ne 0 ]]; then
  exec sudo "$0" "$@"
fi

# QEMU's emulated NVMe controller identifies as vendor 0x1b36 (Red Hat / QEMU),
# device 0x0010.
want_vendor="0x1b36"
want_device="0x0010"

# Resolve the PCI address (BDF) to bind: the argument if given, else the single
# device matching QEMU's NVMe id, found by scanning sysfs.
find_bdf() {
  local d
  for d in /sys/bus/pci/devices/*; do
    if [[ "$(cat "$d/vendor")" == "$want_vendor" && "$(cat "$d/device")" == "$want_device" ]]; then
      basename "$d"
      return 0
    fi
  done
  return 1
}

bdf="${1:-$(find_bdf || true)}"
if [[ -z "$bdf" ]]; then
  echo "No emulated NVMe ($want_vendor:$want_device) found." >&2
  exit 1
fi
echo "Target NVMe: $bdf"

# Ensure the vfio-pci driver is available.
modprobe vfio-pci

dev="/sys/bus/pci/devices/$bdf"

# Detach the kernel nvme driver if it currently owns the device.
if [[ -e "$dev/driver" ]]; then
  cur="$(basename "$(readlink "$dev/driver")")"
  if [[ "$cur" != "vfio-pci" ]]; then
    echo "$bdf" > "$dev/driver/unbind"
  fi
fi

# Route the device to vfio-pci and bind it. The bind write is a no-op (and errors)
# if driver_override already triggered an autobind, hence the '|| true'.
echo vfio-pci > "$dev/driver_override"
echo "$bdf" > /sys/bus/pci/drivers/vfio-pci/bind 2>/dev/null || true

# Report the resulting IOMMU group / vfio node.
group="$(basename "$(readlink "$dev/iommu_group")")"
echo "Bound $bdf to vfio-pci (IOMMU group $group -> /dev/vfio/$group)"
ls -l "/dev/vfio/$group"
