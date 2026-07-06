# `nvme-lab`

Laboratory for learning how to interact with hardware on Linux, using VFIO and NVMe.

The driver targets an NVMe controller emulated by QEMU and runs inside a Linux guest
(bound to `vfio-pci`, with a virtual IOMMU and hugepages). Developed on Linux, built
with Meson.

## Roadmap

The target is a small command-line tool that writes a record — a string, a timestamp,
and a checksum — into a page of the device, then reads it back and verifies it *across a
guest shutdown and restart*. That proves the whole stack end to end: durable data
through a driver we wrote, surviving power-off to power-on.

Milestones toward it:

- [x] **VFIO + registers** — claim the device, map BAR0, decode `CAP`/`VS`.
- [ ] **Admin queue** — DMA-map memory, initialize the controller, run `IDENTIFY`.
- [ ] **I/O queues** — create an I/O submission/completion queue pair.
- [ ] **Read & write** — move a block to and from a namespace LBA.
- [ ] **Durability** — `Flush`/`FUA`, and confirm a write survives a restart.
- [ ] **The tool** — `nvme-lab write <page> <text>` / `read <page>`, wrapping the
  string in a timestamp + checksum record so its integrity is verifiable.

## Prerequisites

A **C++23** compiler (any recent GCC or Clang), plus:

| Software | Tested version |
|----------|----------------|
| QEMU     | 10.2.1         |
| Meson    | 1.10.1         |
| Ninja    | 1.13.2         |

On Debian/Ubuntu:

```sh
sudo apt install qemu-system-x86 build-essential meson ninja-build cloud-image-utils
```

## Building

```sh
meson setup build
meson compile -C build
```

All build artifacts go under `build/`; remove it with `rm -rf build`.

## The sandbox guest

The driver runs inside a headless Ubuntu VM that emulates a dedicated NVMe
controller for it to claim via VFIO. The scripts live in `guest/`.

### How it works

**KVM.** The guest is a real Linux VM that QEMU builds and KVM accelerates. KVM is
Linux's in-kernel hypervisor: it runs the guest's instructions directly on the CPU's
virtualization hardware (VT-x) instead of emulating them, so the guest runs
near-native speed. QEMU provides the virtual *devices* around that CPU — including
the emulated NVMe controller we drive. (Opening `/dev/kvm` requires membership in the
`kvm` group — the one-time permission gotcha.)

**The machine (`run.sh`).** QEMU assembles a virtual PC from flags. The ones that
matter:

- `-machine q35,accel=kvm,kernel-irqchip=split` — a modern PCIe chipset,
  hardware-accelerated via KVM, with a *split* interrupt controller (required so the
  virtual IOMMU can remap interrupts).
- `-device intel-iommu,intremap=on` — a *virtual* IOMMU. On real hardware the IOMMU
  is what makes it safe to hand a device to userspace: it constrains which memory the
  device's DMA can reach. The guest needs one for VFIO to work.
- The NVMe controller on its **own PCIe root port** (`pcie-root-port` + `-device
  nvme`), so the IOMMU places it in its own isolation group — VFIO claims a whole
  group at once, so the device must be alone in one.
- virtio disks and NIC carry `iommu_platform=on,disable-legacy=on`, because a virtio
  device behind an IOMMU must use the modern (virtio-1.0) DMA path.

**The disk.** A *cloud image* is a pre-installed Ubuntu disk with no installer — it
configures itself on first boot. `fetch.sh` downloads the immutable base once, then
creates `root.qcow2` as a **copy-on-write overlay**: writes land in the overlay, and
deleting it resets the OS to pristine without re-downloading.

**First-boot config (cloud-init).** Cloud images self-configure via cloud-init, which
reads a *seed* built with `cloud-localds`. Our seed (`cloud-init/`) carries our SSH
public key (cloud images have no console password) and a GRUB drop-in adding
`intel_iommu=on` + the hugepage reservation to the guest kernel command line. Since a
kernel cmdline only applies after a reboot, first boot configures itself and
**reboots once** automatically; the second boot comes up with IOMMU + hugepages
active.

**VFIO.** On boot the kernel's `nvme` driver claims the controller. `bind-vfio.sh`
detaches it and binds **`vfio-pci`**, exposing the device to userspace as
`/dev/vfio/<group>`. From there the driver maps the controller's registers (BAR0) and
sets up DMA, with the IOMMU guaranteeing the device only touches memory we map for
it. Re-run `bind-vfio.sh` once per guest boot.

### Setup (one-time)

```sh
# Allow your user to open /dev/kvm, then start a fresh shell with the group active.
sudo usermod -aG kvm "$USER"
newgrp kvm

# Download the cloud image and build the overlay root disk, the raw NVMe backing
# file, a dedicated SSH key, and the cloud-init seed (all under guest/images/).
guest/fetch.sh
```

### Run

```sh
guest/run.sh
```

Boot it in its own terminal (the serial console takes it over). First boot
self-configures and reboots once — give it a minute.

### SSH alias (one-time)

Add a host alias so `ssh` and `rsync` know the connection details — standard SSH
config, no project tooling:

```
# ~/.ssh/config
Host nvme-lab
  HostName localhost
  Port 2222
  User ubuntu
  IdentityFile ~/nvme-lab/guest/images/lab_key
  StrictHostKeyChecking no
  UserKnownHostsFile /dev/null
```

### Deploy and run

Two plain commands — `rsync` copies, `ssh` runs; nothing is built or hidden:

```sh
# Deploy: copy the built binary (and the bind script) into the guest.
rsync build/hello-nvme guest/bind-vfio.sh nvme-lab:
# Run: the VFIO device node is root-only, hence sudo.
ssh nvme-lab sudo ./hello-nvme
```

The guest stays up across edits — re-copy the fresh binary and run it again, no reboot
needed. For an interactive shell (dmesg, poking around): `ssh nvme-lab`.

### Bind the NVMe for VFIO (once per boot)

The `rsync` above copies `bind-vfio.sh` in; run it once after each boot:

```sh
ssh nvme-lab ./bind-vfio.sh    # auto-elevates via sudo; auto-detects the NVMe
```

### Reset

- OS to pristine: delete `guest/images/root.qcow2`, re-run `guest/fetch.sh`.
- NVMe data: restore `guest/images/nvme.img` from a golden copy.
- Everything: `rm -rf guest/images && guest/fetch.sh`.
