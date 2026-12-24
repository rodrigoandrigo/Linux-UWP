#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
export PATH=/usr/bin:/ucrt64/bin:$PATH
root=$(cygpath -u "${MOCO_MUSL_ROOT:?}")
source="$root/.native-kernel/musl-source"
build="$root/.native-kernel/build-musl-shared"
prefix="$root/.native-kernel/musl-shared"
mkdir -p "$build" "$prefix/lib"
cat > "$build/clang-linux" <<'EOF'
#!/usr/bin/env bash
response=$(mktemp "$PWD/clang-XXXXXX.rsp") || exit 1
trap 'rm -f "$response"' EXIT
for arg; do
    case "$arg" in
        /c/*) arg=$(cygpath -m "$arg");;
        -I/c/*) arg="-I$(cygpath -m "${arg:2}")";;
    esac
    printf '"%s"\n' "$arg" >> "$response"
done
'/c/Program Files/LLVM/bin/clang.exe' --target=x86_64-linux-gnu "@$(cygpath -m "$response")"
exit $?
EOF
chmod +x "$build/clang-linux"
cd "$build"
if [ ! -f config.mak ]; then
    CC="$build/clang-linux" AR='/c/Program Files/LLVM/bin/llvm-ar.exe' RANLIB='/c/Program Files/LLVM/bin/llvm-ranlib.exe' \
      "$source/configure" --target=x86_64-linux-gnu --prefix="$prefix" --enable-shared --disable-static --disable-wrapper \
      CFLAGS='-O2 -mno-red-zone -fno-stack-protector' \
      LDFLAGS='-fuse-ld=lld -Wl,--hash-style=both -Wl,-z,max-page-size=4096 -Wl,-soname,libc.so -Wl,--build-id=none'
fi
for name in muldc3 mulsc3 mulxc3; do
    ./clang-linux -O2 -fPIC -mno-red-zone -fno-stack-protector -ffreestanding \
      -isystem "$root/.native-kernel/musl-native/include" \
      -c "$root/.native-kernel/compiler-rt-19.1.7/$name.c" -o "moco-$name.o"
done
echo 'lib/libc.so: moco-muldc3.o moco-mulsc3.o moco-mulxc3.o' > moco-extra.mk
make -j8 -f Makefile -f moco-extra.mk lib/libc.so lib/Scrt1.o lib/crti.o lib/crtn.o \
  LIBCC='moco-muldc3.o moco-mulsc3.o moco-mulxc3.o -Wl,--no-undefined' > build.log 2>&1 || { tail -n 12 build.log | cut -c1-600; exit 1; }
cp lib/libc.so lib/Scrt1.o lib/crti.o lib/crtn.o "$prefix/lib/"
echo 'Built profiled shared musl and actual dynamic linker (staging directory only).'
