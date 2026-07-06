#!/usr/bin/env bash
#
# Boot the nvme-lab guest: a headless Ubuntu 26.04 VM that emulates a dedicated
# NVMe controller for our userspace driver to claim via VFIO. The guest stays up
# across edit/build/run cycles — you only re-run this to boot a fresh guest.
#
# First boot self-configures (SSH key + guest kernel cmdline) and reboots once;
# give it a minute before the first ssh.
#
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
img="$here/images"

# Bail early with a useful message if provisioning hasn't run.
for f in root.qcow2 seed.img nvme.img; do
  if [[ ! -f "$img/$f" ]]; then
    echo "Missing $img/$f — run guest/fetch.sh first." >&2
    exit 1
  fi
done

# Note on commenting: a backslash-continued command can't carry interspersed
# comments, so the QEMU arguments are assembled in an array where each flag can be
# documented on the line(s) above it.
args=(
  # Q35 chipset for PCIe topology and an emulated IOMMU. kernel-irqchip=split is
  # REQUIRED for the virtual IOMMU's interrupt remapping (intremap=on) below.
  -machine q35,accel=kvm,kernel-irqchip=split

  # Host CPU model, 4 vCPUs, 8 GiB RAM.
  -cpu host
  -smp 4
  -m 8G

  # Virtual Intel IOMMU with interrupt remapping — what lets the guest use full
  # VFIO and MSI-X for the NVMe device instead of the no-IOMMU fallback.
  -device intel-iommu,intremap=on

  # Boot disk: the cloud image overlay on virtio-blk. Behind the virtual IOMMU a
  # virtio device must use iommu_platform=on, and that feature requires a *modern*
  # (virtio-1.0) device — so disable-legacy=on, since the default is transitional
  # (legacy+modern) and can't advertise it. This is NOT the device we drive via VFIO.
  -drive if=none,id=root,format=qcow2,file="$img/root.qcow2"
  -device virtio-blk-pci,drive=root,iommu_platform=on,disable-legacy=on

  # cloud-init seed (NoCloud): injects the SSH key and guest kernel cmdline on first
  # boot.
  -drive if=none,id=seed,format=raw,file="$img/seed.img"
  -device virtio-blk-pci,drive=seed,iommu_platform=on,disable-legacy=on

  # A dedicated PCIe root port to host the NVMe controller, so it lands in its own
  # IOMMU group (which VFIO binds as a unit).
  -device pcie-root-port,id=rp0,chassis=1

  # The NVMe controller we actually drive. Raw backing file for host-side
  # inspectability; cache=none for honest Flush/FUA durability semantics.
  -drive if=none,id=nvme0,format=raw,file="$img/nvme.img",cache=none
  -device nvme,drive=nvme0,serial=nvmelab0,bus=rp0

  # User-mode networking with an SSH port-forward host:2222 -> guest:22. No bridge
  # or root needed.
  -netdev user,id=net0,hostfwd=tcp::2222-:22
  -device virtio-net-pci,netdev=net0,iommu_platform=on,disable-legacy=on

  # Headless: serial console multiplexed onto this terminal, no graphical window.
  -nographic

  # NVMe device tracing. pci_nvme_* covers MMIO register reads/writes, admin/IO
  # commands, queue setup, and errors; -D sends it to a file instead of the console.
  -trace 'pci_nvme_*'
  -D "$img/nvme-trace.log"
)

exec qemu-system-x86_64 "${args[@]}"
