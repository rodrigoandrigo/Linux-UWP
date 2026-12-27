#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
export MSYS=winsymlinks:nativestrict
export PATH=/usr/bin:/ucrt64/bin:$PATH
root=$(cygpath -u "${MOCO_LKL_ROOT:?set MOCO_LKL_ROOT}")
source="$root/.native-kernel/lkl-source"
build="$root/.native-kernel/build-lkl-native"
jobs=${MOCO_LKL_JOBS:-8}
if ! echo | gcc -dM -E -x c - | grep '^#define __SIZEOF_LONG__ 8$' >/dev/null; then
    echo 'The kernel requires the MSYS LP64 GCC, not MinGW/UCRT LLP64 GCC.' >&2
    exit 1
fi
mkdir -p "$build"
if [ ! -f "$build/.config" ]; then
    make -C "$source" O="$build" ARCH=lkl CC=gcc HOSTCC=gcc defconfig
fi
cd "$build"
"$source/scripts/config" --disable WERROR --disable KALLSYMS --disable KALLSYMS_ALL \
    --disable PCI --enable NET --enable UNIX --disable INET --disable IPV6 \
    --disable XFS_FS --disable BTRFS_FS --enable FAT_FS --enable MSDOS_FS --enable VFAT_FS \
    --enable NTFS3_FS --enable NTFS3_LZX_XPRESS --disable NTFS3_64BIT_CLUSTER --disable NTFS3_FS_POSIX_ACL \
    --enable NLS_CODEPAGE_437 --enable NLS_ISO8859_1 --enable NLS_UTF8 --enable FAT_DEFAULT_UTF8 \
    --enable NLS --disable BLK_DEV_NVME --disable VIRTIO_NET --disable MODULES \
    --disable DEBUG_INFO --disable DEBUG_INFO_DWARF4 --enable DEBUG_INFO_NONE \
    --enable PRINTK --enable PROC_FS --enable SYSFS --enable MINIX_FS \
    --enable EVENTFD --enable TIMERFD --enable EPOLL --enable MEMFD_CREATE --enable FILE_LOCKING \
    --enable NAMESPACES --enable IPC_NS --enable SYSVIPC --enable POSIX_MQUEUE --enable INOTIFY_USER --enable SIGNALFD --enable FUSE_FS --disable FUSE_PASSTHROUGH --disable CUSE --disable VIRTIO_FS
make -f "$source/Makefile" ARCH=lkl CC=gcc HOSTCC=gcc olddefconfig
grep -q '^CONFIG_64BIT=y$' .config
grep -q '^CONFIG_EVENTFD=y$' .config
grep -q '^CONFIG_TIMERFD=y$' .config
grep -q '^CONFIG_EPOLL=y$' .config
grep -q '^CONFIG_NET=y$' .config
grep -q '^CONFIG_UNIX=y$' .config
grep -q '^CONFIG_MEMFD_CREATE=y$' .config
grep -q '^CONFIG_FILE_LOCKING=y$' .config
grep -q '^CONFIG_INOTIFY_USER=y$' .config
grep -q '^CONFIG_SIGNALFD=y$' .config
grep -q '^CONFIG_SYSVIPC=y$' .config
grep -q '^CONFIG_NAMESPACES=y$' .config
grep -q '^CONFIG_IPC_NS=y$' .config
grep -q '^CONFIG_POSIX_MQUEUE=y$' .config
grep -q '^CONFIG_FUSE_FS=y$' .config
grep -q '^CONFIG_FAT_FS=y$' .config
grep -q '^CONFIG_MSDOS_FS=y$' .config
grep -q '^CONFIG_VFAT_FS=y$' .config
grep -q '^CONFIG_NTFS3_FS=y$' .config
grep -q '^CONFIG_NTFS3_LZX_XPRESS=y$' .config
grep -q '^CONFIG_NLS=y$' .config
grep -q '^CONFIG_NLS_CODEPAGE_437=y$' .config
grep -q '^CONFIG_NLS_ISO8859_1=y$' .config
grep -q '^CONFIG_NLS_UTF8=y$' .config
grep -q '^CONFIG_FAT_DEFAULT_UTF8=y$' .config
grep -q '^CONFIG_OUTPUT_FORMAT="pe-x86-64"$' .config
make -f "$source/Makefile" ARCH=lkl CC=gcc HOSTCC=gcc \
    KCFLAGS="-fno-asynchronous-unwind-tables -fno-unwind-tables" -j"$jobs"
objcopy --prefix-symbols=moco_kernel_ --strip-debug \
    --remove-section='.pdata*' --remove-section='.xdata*' --remove-section='.notes*' \
    --remove-section=.syscall_defs vmlinux lkl-prefixed.obj

