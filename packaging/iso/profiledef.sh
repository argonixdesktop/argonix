#!/usr/bin/env bash
# shellcheck disable=SC2034
# Argonix's live image, for mkarchiso. scripts/iso.sh runs it
iso_name=argonix
iso_label="ARGONIX_$(date --date="@${SOURCE_DATE_EPOCH:-$(date +%s)}" +%Y%m)"
iso_publisher='Argonix'
iso_application='Argonix live system'
iso_version="$(date --date="@${SOURCE_DATE_EPOCH:-$(date +%s)}" +%Y.%m.%d)"
install_dir=argonix
arch=x86_64
bootmodes=('uefi.systemd-boot')
pacman_conf=pacman.conf
airootfs_image_type=squashfs
airootfs_image_tool_options=(-comp zstd -Xcompression-level "${ARGON_ISO_LEVEL:-15}" -b 1M)
file_permissions=(
  ["/etc/shadow"]="0:0:400"
  ["/etc/sudoers.d"]="0:0:750"
  ["/etc/sudoers.d/10-wheel"]="0:0:440"
)
