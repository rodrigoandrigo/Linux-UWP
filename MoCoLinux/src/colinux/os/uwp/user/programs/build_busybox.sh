#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
export PATH=/usr/bin:/ucrt64/bin:$PATH
export SOURCE_DATE_EPOCH=1731456000
export TZ=UTC
root=$(cygpath -u "${MOCO_BUSYBOX_ROOT:?}")
source="$root/.native-kernel/busybox-source"
tools="$root/.native-kernel/busybox-tools"
mkdir -p "$tools"
export MOCO_BUSYBOX_PREFIX="$root/.native-kernel/musl-native"
export MOCO_BUSYBOX_GATE="$tools/musl-gate.o"
programs="$root/src/colinux/os/uwp/user/programs"
'/c/Program Files/LLVM/bin/clang.exe' --target=x86_64-linux-gnu -c "$programs/musl_syscall_gate.S" -o "$MOCO_BUSYBOX_GATE"
cat > "$tools/cc" <<'EOF'
#!/usr/bin/env bash
link=yes
for argument in "$@"; do
    case "$argument" in -r) link=partial;; -c|-E|-S|-M|-MM|-dump*|-print-*|--version) link=no;; esac
done
prefix="$MOCO_BUSYBOX_PREFIX"
args=(--target=x86_64-linux-gnu -nostdinc -isystem "$prefix/include" -mno-red-zone -fno-stack-protector -Wno-ignored-optimization-argument)
if [ "$link" = yes ]; then
    args+=(-nostdlib -static -fuse-ld=lld "-L$prefix/lib" -Wl,--image-base=0x36000000 -Wl,-z,max-page-size=4096 -Wl,--build-id=none
       "$prefix/lib/crt1.o" "$prefix/lib/crti.o" "$MOCO_BUSYBOX_GATE")
fi
if [ "$link" = partial ]; then args+=(-nostdlib -fuse-ld=lld); fi
args+=("$@")
if [ "$link" = yes ]; then args+=("$prefix/lib/libc.a" "$prefix/lib/crtn.o"); fi
exec '/c/Program Files/LLVM/bin/clang.exe' "${args[@]}"
EOF
chmod +x "$tools/cc"
for tool in nm strip objdump; do
    printf '#!/usr/bin/env bash\nexec '\''/c/Program Files/LLVM/bin/llvm-%s.exe'\'' "$@"\n' "$tool" > "$tools/$tool"
    chmod +x "$tools/$tool"
done
cd "$source"
config="$programs/busybox_m26.config"
changed=no
reference=$(sha256sum "$config" | cut -d' ' -f1)
reference="$reference:$SOURCE_DATE_EPOCH:$TZ"
actual=$(sha256sum .config 2>/dev/null | cut -d' ' -f1 || true)
if [ "$(cat .moco-config-state 2>/dev/null || true)" != "$reference $actual" ]; then cp "$config" .config; changed=yes; fi
if [ "$changed" = yes ] || [ ! -f include/autoconf.h ] || [ .config -nt include/autoconf.h ]; then
    make -s HOSTCC=gcc oldconfig < /dev/null >> ../busybox-config.log 2>&1
fi
printf '%s %s\n' "$reference" "$(sha256sum .config | cut -d' ' -f1)" > .moco-config-state
make -j8 busybox HOSTCC=gcc CC="$tools/cc" AR="$root/.native-kernel/build-musl/llvm-ar" \
    NM="$tools/nm" STRIP="$tools/strip" OBJDUMP="$tools/objdump" SKIP_STRIP=y \
    > ../busybox-build.log 2>&1 || { tail -n 28 ../busybox-build.log; exit 1; }
echo 'Built static Linux BusyBox source port.'
