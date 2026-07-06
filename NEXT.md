# NEXT — first driver milestone: the VFIO handshake to BAR0

> Written by Claude (working notes / roadmap). It describes the steps; you write the
> code. Delete or fold into the README once the milestone lands.

## The goal of this milestone

Get from "a device bound to `vfio-pci`" to "I can read the NVMe controller's registers,"
and prove it by reading and decoding two registers out of BAR0:

- **VS** (Version) at BAR0 offset `0x08`
- **CAP** (Controller Capabilities) at BAR0 offset `0x00`

If those come back sane (e.g. version `1.4.0`, a non-zero max-queue-entries), the whole
VFIO chain — container, IOMMU group, device fd, BAR0 mmap — is working end to end. That
is the milestone. **No DMA, no queues, no commands yet** — we're only touching MMIO
registers, which need no IOMMU mapping. DMA mapping arrives in the *next* milestone when
we build the admin queue.

## The device's coordinates

Two values identify our device; both were discovered when we bound it:

- **IOMMU group**: `7` → the node is `/dev/vfio/7`
- **PCI address**: `0000:01:00.0` → the string you pass to `GET_DEVICE_FD`

Don't hard-code group `7` long-term (it can move). For now a constant is fine; later we
resolve it from the PCI address via
`/sys/bus/pci/devices/0000:01:00.0/iommu_group` (it's a symlink whose basename is the
group number). One thing at a time — hard-code today, resolve later.

## The handshake, step by step

You've done **step 1**. Steps 2–6 are below. Each is one `ioctl`. The ordering is not
arbitrary — see "Ordering rules" at the end.

### 1. Open the container — *done*

`open("/dev/vfio/vfio")`, check `VFIO_GET_API_VERSION == VFIO_API_VERSION`, check
`VFIO_CHECK_EXTENSION(VFIO_TYPE1_IOMMU)`. This fd *is* the container: an empty IOMMU
address space you'll drop a group into.

### 2. Open the group and check it's viable

- `open("/dev/vfio/7")` → the group fd.
- `ioctl(group, VFIO_GROUP_GET_STATUS, &status)` where `status` is a
  `struct vfio_group_status` (remember the `argsz` idiom — see below).
- Check `status.flags & VFIO_GROUP_FLAGS_VIABLE`.

**Viable** means every device in the group is bound to `vfio-pci` (or to nothing) — i.e.
no other driver is still holding a sibling device. Because we put the NVMe alone on its
own root port, its group has exactly one device, so binding it made the group viable. If
this flag is clear, the bind didn't take (or something else is in the group).

### 3. Add the group to the container

- `ioctl(group, VFIO_GROUP_SET_CONTAINER, &container_fd)` — note you pass a **pointer to
  the int fd**, not the fd itself.

This attaches the group's address space to the container. Until you do this, the
container is empty and step 4 will fail.

### 4. Select the IOMMU model

- `ioctl(container, VFIO_SET_IOMMU, VFIO_TYPE1_IOMMU)`.

This finalizes the container's IOMMU backend (Type1 = the standard x86 path we checked
for in step 1). It only works *after* a group is in the container — the kernel needs to
know which IOMMU hardware backs the container, and it learns that from the group.

### 5. Get the device fd

- `ioctl(group, VFIO_GROUP_GET_DEVICE_FD, "0000:01:00.0")` — the argument is the PCI
  address **as a C string**. Returns a new fd representing the device itself.

From here on you talk to the *device* fd, not the group or container. This fd is how you
enumerate regions (BARs, config space) and, later, set up interrupts.

### 6. Find BAR0 and map it

- `ioctl(device, VFIO_DEVICE_GET_REGION_INFO, &reg)` where `reg` is a
  `struct vfio_region_info` with `reg.index = VFIO_PCI_BAR0_REGION_INDEX` set before the
  call (again: `argsz` too).
- From the result you need three fields:
  - `reg.size` — how many bytes BAR0 is (NVMe BAR0 is typically 16 KiB).
  - `reg.offset` — the offset to pass to `mmap` *on the device fd* (it is **not** zero;
    VFIO encodes the region into the device fd's address space).
  - `reg.flags` — confirm `VFIO_REGION_INFO_FLAG_MMAP` is set (BAR0 is mappable).
- `mmap(nullptr, reg.size, PROT_READ | PROT_WRITE, MAP_SHARED, device_fd, reg.offset)`.

The returned pointer is BAR0 — the controller's register block — living directly in your
address space. Reads and writes to it are MMIO to the device.

## The `argsz` idiom (the one non-obvious thing)

Every VFIO struct-carrying ioctl starts with a `__u32 argsz` field. You must set it to
`sizeof(the struct)` *before* the call. It's how the kernel versions these structs: it
compares your `argsz` to what it knows and only touches fields you're big enough to
hold. Forget it and the ioctl returns `EINVAL`. Pattern:

```cpp
struct vfio_group_status status = {};
status.argsz = sizeof(status);
if (::ioctl(group_fd, VFIO_GROUP_GET_STATUS, &status) < 0) {
  return std::unexpected(std::format("VFIO_GROUP_GET_STATUS: {}", std::strerror(errno)));
}
```

For `GET_REGION_INFO` you set **two** fields before calling — `argsz` and `index`:

```cpp
struct vfio_region_info reg = {};
reg.argsz = sizeof(reg);
reg.index = VFIO_PCI_BAR0_REGION_INDEX;
// ioctl fills in size, offset, flags
```

## Reading and decoding CAP + VS

BAR0 registers are little-endian and width-sensitive. Read them through a `volatile`
pointer so the compiler can't fold, cache, or reorder the loads — these are device reads,
not memory. CAP is 64-bit; VS is 32-bit.

```cpp
auto* bar0 = static_cast<volatile uint8_t*>(mapping);
uint64_t cap = *reinterpret_cast<volatile uint64_t*>(bar0 + 0x00);
uint32_t vs  = *reinterpret_cast<volatile uint32_t*>(bar0 + 0x08);
```

**VS (0x08)** — three bytes packed as major.minor.tertiary:

| Field | Bits  | Meaning |
|-------|-------|---------|
| MJR   | 31:16 | major version |
| MNR   | 15:8  | minor version |
| TER   | 7:0   | tertiary (usually 0) |

QEMU commonly reports `0x00010400` → **1.4.0**. Good sanity check value.

**CAP (0x00)** — the fields that matter to us soon (there are more):

| Field  | Bits  | Meaning / why we care |
|--------|-------|-----------------------|
| MQES   | 15:0  | Max Queue Entries Supported, **0-based** (add 1). Caps SQ/CQ depth. |
| CQR    | 16    | Contiguous Queues Required — must queue memory be physically contiguous. |
| TO     | 31:24 | Timeout, in **500 ms** units — how long to wait for `CSTS.RDY` at init. |
| DSTRD  | 35:32 | Doorbell Stride — doorbell spacing is `2^(2+DSTRD)` bytes. Needed to compute doorbell offsets. |
| CSS    | 44:37 | Command Sets Supported — bit 37 = the NVM command set. |
| MPSMIN | 51:48 | Min host page size = `2^(12+MPSMIN)`. Bounds the page size you tell the controller. |
| MPSMAX | 55:52 | Max host page size, same encoding. |

For this milestone, just printing MQES, TO, DSTRD, and MPSMIN/MAX decoded is plenty — it
proves you can not only read BAR0 but interpret it, and every one of those values feeds
the controller-init sequence in the next milestone.

## Ordering rules (why the steps can't be reshuffled)

1. Container before group-into-container: **SET_CONTAINER** needs an open container.
2. Group-in-container before **SET_IOMMU**: the kernel learns the IOMMU hardware from the
   group.
3. **SET_IOMMU** before **GET_DEVICE_FD**: no device fd until the container's IOMMU is
   live.
4. Everything before **mmap**: you need the device fd and its region info first.

Get the order wrong and you'll see `EINVAL`/`EBADF` — not a crash, just a failed ioctl.
Your `std::expected` error strings will tell you exactly which step tripped, which is why
threading a clear message through each one pays off here.

## What "done" looks like

Running the lab on the guest prints a decoded VS and a few decoded CAP fields, e.g.:

```
NVMe version 1.4.0
CAP: MQES=2047  TO=15 (7500 ms)  DSTRD=0 (4-byte)  MPSMIN=4096  MPSMAX=... CSS: NVM
```

That's the whole VFIO plumbing verified. Next milestone: DMA-map a buffer
(`VFIO_IOMMU_MAP_DMA`), create the admin queue pair, ring CC/AQA/ASQ/ACQ, wait for
`CSTS.RDY`, and issue `IDENTIFY`.

## Open questions to raise as they come up

- Resolving the group number from the PCI address instead of hard-coding.
- Whether to introduce a tiny `mmio` read/write helper now or wait.
- Where the register-decode constants should live (a `src/nvme_regs.hpp`?).
