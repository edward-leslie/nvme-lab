# NEXT — the admin queue: DMA, controller init, and IDENTIFY

> Written by Claude (working notes / roadmap). It describes the steps; you write the
> code. Delete or fold into the README once the milestone lands.

## Where this sits

You can map BAR0 and read/decode registers (CAP, VS). The end goal is reading and
writing data, but that's several milestones out. The path:

- **Data I/O** needs an **I/O queue pair** (SQ + CQ).
- I/O queues are **created by admin commands** — so you need an admin queue first.
- The admin queue needs the **controller initialized** and enabled.
- Controller init needs **DMA memory** for the queues to live in.

So this milestone is **the admin queue**: DMA-map memory, initialize the controller to
`CSTS.RDY=1`, and issue your first command (`IDENTIFY`) to prove it works. The only new
concept is DMA; the rest is registers.

## The one new mechanic: DMA through the IOMMU

An NVMe queue is just a chunk of *host* memory that the controller reads and writes on
its own, over PCIe — that's DMA. With VFIO the device sits behind an IOMMU, so the
controller can't touch host memory until you explicitly grant it a window. You do that
with one ioctl on the **container** fd:

- `ioctl(container, VFIO_IOMMU_MAP_DMA, &map)` where `map` is a
  `struct vfio_iommu_type1_dma_map` (argsz idiom applies):
  - `flags = VFIO_DMA_MAP_FLAG_READ | VFIO_DMA_MAP_FLAG_WRITE`
  - `vaddr` — the **host** virtual address of your buffer (from `mmap`).
  - `iova` — the **I/O virtual address** the device will use to name that memory. *You
    choose it* (you own the IOMMU address space for this container). Pick a base and go
    up; simplest is to make `iova` track your allocations from 0.
  - `size` — length, page-multiple.

The crucial mental shift: from here on, **anything you hand the controller is an IOVA,
not a host pointer.** The admin queue base addresses (`ASQ`/`ACQ`) and every data
pointer (PRP) you give the device are IOVAs. Your CPU dereferences the `vaddr`; the
device dereferences the `iova`; the IOMMU maps one to the other.

A nice consequence: NVMe wants queues *physically contiguous* (`CAP.CQR`), but under the
IOMMU "contiguous" means contiguous in **IOVA** space. One `MAP_DMA` over a contiguous
IOVA range satisfies that even if the host physical pages are scattered — the IOMMU
hides the fragmentation.

Allocate the buffer with a page-aligned `mmap` (anonymous). For the admin queues a page
or two is plenty; the hugepages you reserved matter later for big data buffers, not now.
This is the natural place for a small RAII type — a `dma_buffer` that owns the `mmap`
*and* does `MAP_DMA`/`UNMAP_DMA`, mirroring `unique_mmap`/`unique_fd`. Worth building.

## New registers to add

Same two-name convention as CAP/VS. `write32`/`write64` already exist for these.

| Offset | Reg | Width | Key fields |
|--------|-----|-------|-----------|
| `0x14` | CC   | 32 | EN [0], CSS [6:4], MPS [10:7], IOSQES [19:16], IOCQES [23:20] |
| `0x1C` | CSTS | 32 | RDY [0], CFS [1] (controller fatal) |
| `0x24` | AQA  | 32 | ASQS [11:0], ACQS [27:16] — admin SQ/CQ sizes, **0-based** |
| `0x28` | ASQ  | 64 | admin SQ base **IOVA** (4 KiB aligned; low 12 bits reserved) |
| `0x30` | ACQ  | 64 | admin CQ base **IOVA** (4 KiB aligned) |

You'll write CC/AQA/ASQ/ACQ and poll CSTS. `IOSQES`/`IOCQES` only matter once you make
I/O queues — the admin queue's entry sizes are fixed (SQ 64 B, CQ 16 B) — but many init
paths set them now anyway (`IOSQES=6`, `IOCQES=4`, i.e. `2^6=64`, `2^4=16`).

## The init sequence (NVMe Base Spec 3.5.1)

Order matters; a wrong step yields `CSTS.CFS=1` or a stuck `RDY`.

1. **Disable.** If `CC.EN=1`, clear it, then poll until `CSTS.RDY=0`. (Fresh from a VFIO
   reset it may already be 0 — check, don't assume.)
2. **Allocate + zero** the admin SQ and admin CQ in DMA memory. Zeroing the CQ matters:
   the phase bits must start at 0 (see below).
3. **AQA** = admin SQ size and CQ size, both 0-based (e.g. 63 for a 64-entry queue).
4. **ASQ** = IOVA of the admin SQ base. **ACQ** = IOVA of the admin CQ base.
5. **CC** = set `MPS` (your host page size exponent, within `CAP.MPSMIN..MPSMAX` — for
   4 KiB, `MPS=0`), `CSS=0` (NVM command set), then set `EN=1`. Write it as one 32-bit
   value.
6. **Wait** for `CSTS.RDY=1`, polling up to `CAP.TO × 500 ms` (your `timeout()`). If
   `CSTS.CFS` goes high instead, the controller rejected your config — recheck steps 3–5.

**Checkpoint:** `RDY=1` is a real milestone. It means your DMA mapping and register
programming are correct enough that the controller accepted the config and came alive.
The `pci_nvme_*` trace on the host will show the whole handshake. Worth stopping to
savor before the command below.

## Doorbells

Submitting or completing is a memory write to a doorbell register at `0x1000+`:

- SQ *Tail* doorbell for queue `y`: `0x1000 + (2y) * stride`
- CQ *Head* doorbell for queue `y`: `0x1000 + (2y + 1) * stride`
- `stride = 4 << CAP.DSTRD` (your `doorbell_stride()`). Admin queue is `y=0`, so on
  QEMU (DSTRD=0): SQ0 tail at `0x1000`, CQ0 head at `0x1004`.

## Issuing IDENTIFY (the first admin command)

The admin SQ is an array of 64-byte Submission Queue Entries (16 dwords). To issue
`IDENTIFY` (Identify Controller):

- Build the SQE at the SQ tail: opcode `0x06` in CDW0 [7:0]; a Command Identifier you
  pick in CDW0 [31:16]; **PRP1** (dwords 6–7) = IOVA of a zeroed 4 KiB buffer to receive
  the 4096-byte result; PRP2 = 0 (the result fits in one page); CDW10 [7:0] = `CNS=0x01`
  (Identify Controller).
- Advance the SQ tail (wrap at queue size) and **ring the SQ0 tail doorbell** with the
  new tail value.
- **Poll the CQ** at your CQ head for a completion whose **phase bit** matches what you
  expect (see below). The 16-byte CQE's DW3 has: Command Identifier [15:0], Phase [16],
  Status [31:17]. Check status is success and the CID matches.
- Advance the CQ head and **ring the CQ0 head doorbell**.
- Parse the buffer: the Identify Controller structure has the model number, serial
  number, and firmware revision as ASCII fields near the front — print them.

**The phase bit.** The CQ starts zeroed. Each pass around the queue the controller writes
completions with an inverting phase tag: first lap phase=1, next lap phase=0, and so on.
You track the phase you expect (starts at 1) and flip it every time the head wraps. A
completion is "new" when its phase bit equals your expected phase — that's how you detect
a completion without an interrupt.

## Gotchas

- **IOVAs, not host pointers**, in ASQ/ACQ/PRP1. This is the #1 mistake — a host `vaddr`
  in a device field silently DMAs into the wrong place (or faults the IOMMU).
- **4 KiB alignment** for queues and the IDENTIFY buffer; ASQ/ACQ ignore the low 12 bits.
- **Zero the CQ** before enabling, or the phase protocol starts wrong.
- **SQE dwords are little-endian** — you're on x86, so native writes are fine, but be
  deliberate about field packing.
- **Poll with a timeout**, never spin forever; a wrong SQE can mean no completion ever.
- **`argsz`** on the DMA map struct, same as every VFIO ioctl.

## What "done" looks like

Running on the guest, after the register dump you already print:

```
controller ready (CSTS.RDY=1)
identify: model=<...> serial=nvmelab0 fw=<...>
```

That serial (`nvmelab0`) is the one you set in `run.sh`'s `-device nvme,serial=...`, so
it's a satisfying end-to-end proof: your command crossed the IOMMU, the controller
executed it, DMA'd the answer back, and you read it.

## Then-next (not this milestone)

Create an I/O CQ and I/O SQ (`CREATE I/O CQ`/`SQ` admin commands), then issue `READ`/
`WRITE` against the namespace with data buffers behind PRPs — that's the actual data
path.

## Open questions to raise as they come up

- A `dma_buffer` RAII type (owns `mmap` + `MAP_DMA`/`UNMAP_DMA`), and how it hands out
  both its host pointer and its IOVA.
- How to lay out the queue structs (SQE/CQE) — plain structs vs the `bits`/`deposit`
  field style; command building is where `deposit()` finally earns its place.
- IOVA allocation: hard-code a base for now, or a tiny bump allocator.
- Interrupt-driven completions (MSI-X → eventfd) vs polling — polling first.
