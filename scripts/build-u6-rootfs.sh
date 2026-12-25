#!/bin/bash
# Build the U6 full Nura/Phosh rootfs (aarch64) on an x86_64 host with
# qemu-user binfmt registered. Must be run as root (or as uid 0 in a user
# namespace) because apk v3 and chroot package scripts need root.
#
# Required environment:
#   ROOTFS          target rootfs directory (will be removed/recreated)
#   APK_STATIC      path to x86_64 apk-tools-static binary (3.0.15-r0)
# Optional:
#   U6_DIR          default: <repo>/u6
#   KERNEL_RELEASE  default: 7.4.0-sm6225
#   SKIP_INTEGRATION=1  only build/configure the userspace (no modules/fw/init)
#   KERNEL_ARTIFACT_DIR  directory with kernel-release.txt + modules-*.tar.zst
#   FIRMWARE_REPO_DIR    extracted firmware-xiaomi-spes repo (contains qcom/...)
#   FOCALTECH_FILE       focaltech_ts_fw_samsung.bin
#   FOCALTECH_SHA256     expected focaltech sha256

set -euo pipefail

: "${ROOTFS:?ROOTFS is required}"
: "${APK_STATIC:?APK_STATIC is required}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(dirname "$SCRIPT_DIR")"
U6_DIR="${U6_DIR:-$REPO_ROOT/u6}"
KERNEL_RELEASE="${KERNEL_RELEASE:-7.4.0-sm6225}"
SKIP_INTEGRATION="${SKIP_INTEGRATION:-0}"
FOCALTECH_SHA256="${FOCALTECH_SHA256:-69cc26c9111effb16caf8fb5b3784979e8aea99501c790815dc24f902a936df1}"
WORLD_FILE="$U6_DIR/world"
REPOS_FILE="$U6_DIR/repositories"
KEY_DIR="$U6_DIR/keys"
DEVICEINFO="$U6_DIR/deviceinfo"
GREETD_CONFIG="$U6_DIR/greetd-config.toml"
MACHINE_INFO="$U6_DIR/machine-info"
TEST_USER_PASSWORD="nura"

log() { printf '==> %s\n' "$*"; }

runchroot() {
  env -i \
    PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
    HOME=/root TERM=linux \
    chroot "$ROOTFS" "$@"
}

# Create device nodes. FAKE_DEV_NODES=1 is only for local unprivileged
# user-namespace testing where mknod is blocked; CI runs as real root.
make_node() {
  local path="$1" mode="$2" type="$3" major="$4" minor="$5"
  if mknod -m "$mode" "$path" "$type" "$major" "$minor" 2>/dev/null; then
    return 0
  fi
  if [ "${FAKE_DEV_NODES:-0}" = "1" ]; then
    : > "$path"
    chmod "$mode" "$path"
    case "$path" in
      */random|*/urandom) head -c 65536 /dev/urandom > "$path"; chmod "$mode" "$path" ;;
      */zero) head -c 1048576 /dev/zero > "$path"; chmod "$mode" "$path" ;;
    esac
    return 0
  fi
  echo "ERROR: mknod failed for $path (set FAKE_DEV_NODES=1 only for local tests)" >&2
  return 1
}

prepare_rootfs() {
  rm -rf "$ROOTFS"
  mkdir -p "$ROOTFS"/{proc,sys,dev,run,tmp,mnt,root,etc/apk/keys,usr/share/deviceinfo}
  chmod 1777 "$ROOTFS/tmp"
  chmod 700 "$ROOTFS/root"
  mkdir -p "$ROOTFS/dev/pts" "$ROOTFS/dev/shm"
  chmod 755 "$ROOTFS/dev/pts"
  chmod 1777 "$ROOTFS/dev/shm"

  # Minimal device nodes so package scripts can redirect to /dev/null etc.
  make_node "$ROOTFS/dev/console" 600 c 5 1
  make_node "$ROOTFS/dev/null" 666 c 1 3
  make_node "$ROOTFS/dev/zero" 666 c 1 5
  make_node "$ROOTFS/dev/random" 666 c 1 8
  make_node "$ROOTFS/dev/urandom" 666 c 1 9
  make_node "$ROOTFS/dev/tty" 620 c 5 0
  make_node "$ROOTFS/dev/kmsg" 666 c 1 11

  cp "$KEY_DIR"/*.pub "$ROOTFS/etc/apk/keys/"
  chmod 644 "$ROOTFS/etc/apk/keys/"*.pub
  install -m 644 "$REPOS_FILE" "$ROOTFS/etc/apk/repositories"
  install -m 644 "$DEVICEINFO" "$ROOTFS/usr/share/deviceinfo/deviceinfo"
  # postmarketos-mkinitfs trigger skips when this marker exists.
  : > "$ROOTFS/in-pmbootstrap"
}

apk_cmd() {
  "$APK_STATIC" \
    --root "$ROOTFS" \
    --arch aarch64 \
    --no-cache \
    --keys-dir "$ROOTFS/etc/apk/keys" \
    --repositories-file "$ROOTFS/etc/apk/repositories" \
    "$@"
}

install_packages() {
  local attempt=1
  while true; do
    prepare_rootfs
    log "Installing Nura/Phosh world from live repositories (attempt $attempt/3)..."
    if apk_cmd --initdb add $(cat "$WORLD_FILE"); then
      return 0
    fi
    if [ "$attempt" -ge 3 ]; then
      echo "ERROR: apk add failed after $attempt attempts" >&2
      return 1
    fi
    attempt=$((attempt + 1))
    echo "WARNING: apk add failed; wiping rootfs and retrying..." >&2
    sleep 10
  done
}

install_packages

log "Verifying installed package database..."
test -s "$ROOTFS/lib/apk/db/installed"
for pkg in postmarketos-base postmarketos-ui-phosh greetd phosh apk-tools busybox shadow merge-usr; do
  if ! grep -q "^P:${pkg}$" "$ROOTFS/lib/apk/db/installed"; then
    echo "ERROR: expected package not installed: $pkg" >&2
    exit 1
  fi
done
test -x "$ROOTFS/usr/bin/merge-usr"
test -e "$ROOTFS/in-pmbootstrap"
rm -f "$ROOTFS/in-pmbootstrap"

log "Merging /bin, /sbin, /lib into /usr (merge-usr --bins)..."
runchroot /usr/bin/merge-usr --bins --dryrun
runchroot /usr/bin/merge-usr --bins
test -L "$ROOTFS/bin"
test -L "$ROOTFS/sbin"
test -L "$ROOTFS/lib"
test -x "$ROOTFS/usr/bin/busybox"
# /usr/bin/sh and /usr/bin/init are absolute symlinks to /bin/busybox, so
# host-side test -x would resolve them against the host root; check in-chroot.
runchroot test -x /bin/sh
runchroot test -x /sbin/init

log "Configuring hostname, machine-info, greetd autologin..."
printf 'spes\n' > "$ROOTFS/etc/hostname"
chmod 644 "$ROOTFS/etc/hostname"
chown 0:0 "$ROOTFS/etc/hostname"
if ! grep -qE '[[:space:]]spes([[:space:]]|$)' "$ROOTFS/etc/hosts"; then
  printf '127.0.1.1\tspes\n' >> "$ROOTFS/etc/hosts"
fi
install -m 644 -o 0 -g 0 "$MACHINE_INFO" "$ROOTFS/etc/machine-info"
install -m 644 -o 0 -g 0 "$GREETD_CONFIG" "$ROOTFS/etc/phrog/greetd-config.toml"

log "Disabling removable-media automount (Ventoy/NURALOG guardrail)..."
# udiskie's XDG autostart and udisks2 D-Bus activation would otherwise
# automount every removable partition, including the Ventoy boot media and
# NURALOG. The logger only needs to mount NURALOG by label briefly.
rm -f "$ROOTFS/etc/xdg/autostart/udiskie.desktop"
rm -f "$ROOTFS/usr/share/dbus-1/system-services/org.freedesktop.UDisks2.service"
test ! -e "$ROOTFS/etc/xdg/autostart/udiskie.desktop"
test ! -e "$ROOTFS/usr/share/dbus-1/system-services/org.freedesktop.UDisks2.service"
test ! -e "$ROOTFS/etc/runlevels/default/udisks2"

log "Creating user (UID/GID 10000, home /home/user, test password documented)..."
for g in netdev plugdev wheel feedbackd video audio input render; do
  if ! grep -q "^${g}:" "$ROOTFS/etc/group"; then
    log "Creating missing group: $g"
    runchroot /usr/sbin/groupadd -r "$g"
  fi
done
if ! grep -q '^user:' "$ROOTFS/etc/group"; then
  runchroot /usr/sbin/groupadd -g 10000 user
fi
if ! grep -q '^user:' "$ROOTFS/etc/passwd"; then
  runchroot /usr/sbin/useradd -u 10000 -g 10000 -d /home/user -m -s /bin/sh user
fi
runchroot /usr/sbin/usermod -aG netdev,plugdev,wheel,feedbackd,video,audio,input,render user
printf 'user:%s\n' "$TEST_USER_PASSWORD" | runchroot /usr/sbin/chpasswd
runchroot /usr/bin/passwd -l root

grep -q '^user:x:10000:10000:.*:/home/user:/bin/sh$' "$ROOTFS/etc/passwd"
grep -q '^user:x:10000:' "$ROOTFS/etc/group"
grep -q '^user:\$' "$ROOTFS/etc/shadow"
grep -q '^root:!' "$ROOTFS/etc/shadow"
test -d "$ROOTFS/home/user"
test "$(stat -c '%u:%g' "$ROOTFS/home/user")" = '10000:10000'
for g in netdev plugdev wheel feedbackd video audio input render; do
  awk -F: -v g="$g" '$1==g {found=1; if ($4 !~ /(^|,)user(,|$)/) exit 2} END {if (!found) exit 1}' "$ROOTFS/etc/group"
done
test -L "$ROOTFS/etc/runlevels/default/greetd"
test -L "$ROOTFS/etc/runlevels/default/dbus"
test -L "$ROOTFS/etc/runlevels/default/elogind"

if [ "$SKIP_INTEGRATION" != "1" ]; then
  : "${KERNEL_ARTIFACT_DIR:?KERNEL_ARTIFACT_DIR is required}"
  : "${FIRMWARE_REPO_DIR:?FIRMWARE_REPO_DIR is required}"
  : "${FOCALTECH_FILE:?FOCALTECH_FILE is required}"
  test "$(cat "$KERNEL_ARTIFACT_DIR/kernel-release.txt")" = "$KERNEL_RELEASE"
  MODTAR="$KERNEL_ARTIFACT_DIR/modules-${KERNEL_RELEASE}.tar.zst"
  test -s "$MODTAR"

  log "Installing active v7.4 modules into /usr/lib/modules/$KERNEL_RELEASE..."
  mkdir -p "$ROOTFS/usr/lib/modules"
  tar --zstd -xf "$MODTAR" -C "$ROOTFS/usr" --numeric-owner
  test -d "$ROOTFS/usr/lib/modules/$KERNEL_RELEASE"
  test -s "$ROOTFS/usr/lib/modules/$KERNEL_RELEASE/modules.dep"
  rm -f "$ROOTFS/usr/lib/modules/$KERNEL_RELEASE/build" \
        "$ROOTFS/usr/lib/modules/$KERNEL_RELEASE/source"
  find "$ROOTFS/usr/lib/modules/$KERNEL_RELEASE" -name 'phy-qcom-qusb2.ko*' | grep -q .
  find "$ROOTFS/usr/lib/modules/$KERNEL_RELEASE" -name 'qcom-spmi-adc5.ko*' | grep -q .
  find "$ROOTFS/usr/lib/modules/$KERNEL_RELEASE" -name 'qcom_usb_vbus-regulator.ko*' | grep -q .
  find "$ROOTFS/usr/lib/modules/$KERNEL_RELEASE" -name 'socinfo.ko*' | grep -q .
  chown -R 0:0 "$ROOTFS/usr/lib/modules"
  runchroot /sbin/depmod "$KERNEL_RELEASE"
  test -s "$ROOTFS/usr/lib/modules/$KERNEL_RELEASE/modules.dep.bin"

  log "Installing vendor firmware (keeping package a630 files)..."
  test -f "$FIRMWARE_REPO_DIR/qcom/sm6225/XIAOMI/SPES/a630_sqe.fw"
  test -f "$FIRMWARE_REPO_DIR/qcom/sm6225/XIAOMI/SPESN/a630_sqe.fw"
  install -d -m 755 -o 0 -g 0 "$ROOTFS/usr/lib/firmware/qcom/sm6225/XIAOMI"
  cp -r "$FIRMWARE_REPO_DIR/qcom/sm6225/XIAOMI/SPES" \
        "$FIRMWARE_REPO_DIR/qcom/sm6225/XIAOMI/SPESN" \
        "$ROOTFS/usr/lib/firmware/qcom/sm6225/XIAOMI/"
  chown -R 0:0 "$ROOTFS/usr/lib/firmware/qcom/sm6225"
  find "$ROOTFS/usr/lib/firmware/qcom/sm6225" -type d -exec chmod 755 {} +
  find "$ROOTFS/usr/lib/firmware/qcom/sm6225" -type f -exec chmod 644 {} +
  test "$(find "$ROOTFS/usr/lib/firmware/qcom/sm6225/XIAOMI/SPES" -type f | wc -l)" -eq 49
  test "$(find "$ROOTFS/usr/lib/firmware/qcom/sm6225/XIAOMI/SPESN" -type f | wc -l)" -eq 49
  test -s "$ROOTFS/usr/lib/firmware/qcom/a630_gmu.bin"
  test -s "$ROOTFS/usr/lib/firmware/qcom/a630_sqe.fw"

  echo "$FOCALTECH_SHA256  $FOCALTECH_FILE" | sha256sum -c -
  install -m 644 -o 0 -g 0 "$FOCALTECH_FILE" \
    "$ROOTFS/usr/lib/firmware/focaltech_ts_fw_samsung.bin"
  test "$(stat -c '%s' "$ROOTFS/usr/lib/firmware/focaltech_ts_fw_samsung.bin")" -eq 54960

  log "Installing U6 boot scripts..."
  install -m 755 -o 0 -g 0 "$REPO_ROOT/scripts/initramfs-init-u6" "$ROOTFS/init"
  install -m 755 -o 0 -g 0 "$REPO_ROOT/scripts/spes-nura-boot-logger" \
    "$ROOTFS/usr/bin/spes-nura-boot-logger"
  test -x "$ROOTFS/init"
  test -x "$ROOTFS/usr/bin/spes-nura-boot-logger"
fi

test ! -e "$ROOTFS/in-pmbootstrap"
log "U6 rootfs build finished."
