#!/usr/bin/env bash
#
# One-time provisioning for the nvme-lab guest. Idempotent: each artifact is only
# created if missing, so re-running is safe. Re-run after editing cloud-init/ to
# rebuild the seed (delete images/seed.img first to force it).
#
#   - download the Ubuntu 26.04 cloud image (immutable base)
#   - create an overlay root disk on top of it
#   - create the raw NVMe backing file we drive via VFIO
#   - generate a dedicated SSH key and build the cloud-init seed
#
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
img="$here/images"
mkdir -p "$img"

# cloud-localds (from the cloud-image-utils package) builds the NoCloud seed.
if ! command -v cloud-localds >/dev/null; then
  echo "Missing cloud-localds. Install it: sudo apt install cloud-image-utils" >&2
  exit 1
fi

# The released 26.04 (Resolute) server cloud image. curl -L follows the redirect
# from the version path to the codename path.
base_url="https://cloud-images.ubuntu.com/releases/26.04/release/ubuntu-26.04-server-cloudimg-amd64.img"
base="$img/ubuntu-26.04-base.img"

# Download the immutable base image once.
if [[ ! -f "$base" ]]; then
  echo "Downloading base cloud image..."
  curl -L --fail -o "$base" "$base_url"
fi

# Overlay root disk (8 GiB) backed by the immutable base. cloud-init grows the
# root filesystem to fill it on first boot. Delete root.qcow2 to reset the OS.
root="$img/root.qcow2"
if [[ ! -f "$root" ]]; then
  qemu-img create -f qcow2 -F qcow2 -b "$base" "$root" 8G
fi

# Raw NVMe backing file (1 GiB) — the device the driver targets. Raw so LBA N sits
# at byte N*lba_size in the file, inspectable with hexdump from the host.
nvme="$img/nvme.img"
if [[ ! -f "$nvme" ]]; then
  qemu-img create -f raw "$nvme" 1G
fi

# A dedicated SSH key for the lab, kept out of git. Avoids touching personal keys
# and is reproducible.
key="$img/lab_key"
if [[ ! -f "$key" ]]; then
  ssh-keygen -t ed25519 -N "" -C "nvme-lab" -f "$key"
fi

# Build the cloud-init seed, substituting our public key into a copy of user-data.
# '#' is a safe sed delimiter here: SSH keys are base64 + the comment, no '#'.
seed="$img/seed.img"
if [[ ! -f "$seed" ]]; then
  pub="$(cat "$key.pub")"
  tmp_user="$(mktemp)"
  sed "s#__LAB_SSH_PUBKEY__#${pub}#" "$here/cloud-init/user-data" > "$tmp_user"
  cloud-localds "$seed" "$tmp_user" "$here/cloud-init/meta-data"
  rm -f "$tmp_user"
fi

echo "Provisioning complete. Next: guest/run.sh"
