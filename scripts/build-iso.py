#!/usr/bin/env python3
"""Build a minimal arm64 UEFI GRUB ISO for the Nura sm6225 spes test boot.

The El Torito EFI boot image and BOOTAA64.EFI are taken from the Alpine virt
ISO so that the resulting ISO uses a GRUB known to work on this phone's UEFI
chainload path.  Alpine's GRUB has an embedded early config that searches for
the exact ISO volume label "alpine-virt 3.25.1 aarch64" and then loads
/boot/grub/grub.cfg.  We therefore keep that volume label.
"""

import argparse
import io
import os
import sys

try:
    import pycdlib
except ImportError:
    sys.exit("pycdlib is required (see scripts/requirements.txt)")

ALPINE_LABEL = "alpine-virt 3.25.1 aarch64"


def read_file(path):
    with open(path, "rb") as fp:
        return fp.read()


def extract_alpine_efi_image(alpine_iso):
    iso = pycdlib.PyCdlib()
    iso.open(alpine_iso)
    try:
        efi_img = io.BytesIO()
        iso.get_file_from_iso_fp(efi_img, iso_path="/BOOT/GRUB/EFI.IMG;1")
        efi_img.seek(0)
        efi_bytes = efi_img.read()

        bootaa64 = io.BytesIO()
        iso.get_file_from_iso_fp(bootaa64, iso_path="/EFI/BOOT/BOOTAA64.EFI;1")
        bootaa64.seek(0)
        bootaa64_bytes = bootaa64.read()
    finally:
        iso.close()
    return efi_bytes, bootaa64_bytes


def build_iso(args):
    out_dir = os.path.abspath(args.out_dir)
    kernel = read_file(os.path.join(out_dir, "Image"))
    initrd = read_file(os.path.join(out_dir, "initramfs.cpio.gz"))
    dtb_path = os.path.join(out_dir, args.dtb)
    dtb = read_file(dtb_path)
    dtb_name = os.path.basename(dtb_path)

    efi_img, bootaa64 = extract_alpine_efi_image(args.alpine_iso)

    grub_cfg = (
        "set timeout=5\n"
        "set default=0\n"
        "\n"
        'menuentry "{menu_label}" {{\n'
        "    linux /boot/Image {cmdline}\n"
        "    devicetree /boot/{dtb}\n"
        "    initrd /boot/initramfs.cpio.gz\n"
        "}}\n"
    ).format(menu_label=args.menu_label, cmdline=args.cmdline, dtb=dtb_name).encode()

    iso = pycdlib.PyCdlib()
    iso.new(
        interchange_level=3,
        rock_ridge="1.09",
        vol_ident=args.label,
    )

    dirs = (
        ("/BOOT", "boot"),
        ("/BOOT/GRUB", "grub"),
        ("/EFI", "efi"),
        ("/EFI/BOOT", "boot"),
    )
    for iso_dir, rr_name in dirs:
        iso.add_directory(iso_dir, rr_name=rr_name)

    def add_bytes(data, iso_path, rr_name):
        iso.add_fp(io.BytesIO(data), len(data), iso_path, rr_name=rr_name)

    add_bytes(efi_img, "/BOOT/GRUB/EFI.IMG;1", "efi.img")
    add_bytes(bootaa64, "/EFI/BOOT/BOOTAA64.EFI;1", "bootaa64.efi")
    add_bytes(grub_cfg, "/BOOT/GRUB/GRUB.CFG;1", "grub.cfg")
    add_bytes(kernel, "/BOOT/IMAGE.BIN;1", "Image")
    add_bytes(dtb, "/BOOT/SPES.DTB;1", dtb_name)
    add_bytes(initrd, "/BOOT/INITRD.GZ;1", "initramfs.cpio.gz")

    iso.add_eltorito(
        "/BOOT/GRUB/EFI.IMG;1",
        bootcatfile="/BOOT.CAT;1",
        rr_bootcatname="boot.cat",
        platform_id=0xEF,
        efi=True,
    )

    output = os.path.abspath(args.output)
    os.makedirs(os.path.dirname(output) or ".", exist_ok=True)
    iso.write(output)
    iso.close()
    print(f"wrote {output} ({os.path.getsize(output)} bytes)")
    print(f"volume label: {args.label!r}")
    print(f"kernel cmdline: {args.cmdline}")
    print(f"dtb: {dtb_name} ({len(dtb)} bytes)")
    print(f"Image: {len(kernel)} bytes; initramfs: {len(initrd)} bytes")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out-dir", default="out", help="directory with Image, initramfs.cpio.gz and DTB")
    ap.add_argument("--alpine-iso", required=True, help="Alpine virt ISO providing GRUB EFI image")
    ap.add_argument("--output", required=True, help="output ISO path")
    ap.add_argument("--dtb", default="sm6225-xiaomi-spes-sm5602.dtb")
    ap.add_argument("--label", default=ALPINE_LABEL)
    ap.add_argument(
        "--menu-label",
        default="Nura Linux 7.2.9 - Redmi Note 11 (spes SM5602)",
        help="GRUB menuentry label",
    )
    ap.add_argument(
        "--cmdline",
        default="console=tty0 loglevel=8 clk_ignore_unused pd_ignore_unused pmos.nosplash",
    )
    build_iso(ap.parse_args())


if __name__ == "__main__":
    main()
