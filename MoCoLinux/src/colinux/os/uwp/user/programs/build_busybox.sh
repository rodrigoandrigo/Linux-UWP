#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
export PATH=/usr/bin:/ucrt64/bin:$PATH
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
if [ ! -f .config ]; then make -s HOSTCC=gcc allnoconfig > ../busybox-config.log 2>&1; fi
changed=no
# Applets executed by ash must re-exec the packaged binary, not /proc/self/exe.
if ! grep -q '^CONFIG_BUSYBOX_EXEC_PATH="/bin/busybox"$' .config; then
    sed -i 's|^CONFIG_BUSYBOX_EXEC_PATH=.*|CONFIG_BUSYBOX_EXEC_PATH="/bin/busybox"|' .config
    changed=yes
fi
for option in BUSYBOX STATIC LFS SHOW_USAGE LS FEATURE_LS_TIMESTAMPS FEATURE_LS_FILETYPES FEATURE_LS_RECURSIVE FEATURE_LS_SORTFILES FEATURE_LS_USERNAME CAT ECHO UNAME PWD WC HEAD TRUE FALSE KILL ASH ASH_ECHO ASH_PRINTF ASH_TEST ASH_GETOPTS FEATURE_SH_MATH FEATURE_SH_MATH_64 FEATURE_SH_STANDALONE FEATURE_SH_NOFORK; do
    if grep -q "^# CONFIG_${option} is not set$" .config; then
        sed -i "s/^# CONFIG_${option} is not set$/CONFIG_${option}=y/" .config
        changed=yes
    fi
done
if [ "$changed" = yes ] || [ ! -f include/autoconf.h ] || [ .config -nt include/autoconf.h ]; then
    make -s HOSTCC=gcc oldconfig < /dev/null >> ../busybox-config.log 2>&1
fi
make -j8 busybox HOSTCC=gcc CC="$tools/cc" AR="$root/.native-kernel/build-musl/llvm-ar" \
    NM="$tools/nm" STRIP="$tools/strip" OBJDUMP="$tools/objdump" SKIP_STRIP=y \
    > ../busybox-build.log 2>&1 || { tail -n 28 ../busybox-build.log; exit 1; }
echo 'Built static Linux BusyBox source port.'
