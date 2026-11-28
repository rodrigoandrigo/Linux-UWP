#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
export PATH=/usr/bin:/ucrt64/bin:$PATH
root=$(cygpath -u "${MOCO_MUSL_ROOT:?}")
source="$root/.native-kernel/musl-source"
build="$root/.native-kernel/build-musl"
prefix="$root/.native-kernel/musl-native"
mkdir -p "$build"
cat > "$build/clang-linux" <<'EOF'
#!/usr/bin/env bash
exec '/c/Program Files/LLVM/bin/clang.exe' --target=x86_64-linux-gnu "$@"
EOF
chmod +x "$build/clang-linux"
for tool in ar ranlib; do
    printf '#!/usr/bin/env bash\nexec '\''/c/Program Files/LLVM/bin/llvm-%s.exe'\'' "$@"\n' "$tool" > "$build/llvm-$tool"
    chmod +x "$build/llvm-$tool"
done
cat > "$build/llvm-ar" <<'EOF'
#!/usr/bin/env bash
response=$(mktemp "$PWD/ar-XXXXXX.rsp") || exit 1
trap 'rm -f "$response"' EXIT
printf '"%s"\n' "$@" > "$response"
'/c/Program Files/LLVM/bin/llvm-ar.exe' "@$(cygpath -w "$response")"
exit $?
EOF
cd "$build"
if [ ! -f config.mak ]; then
    CC="$build/clang-linux" AR='/c/Program Files/LLVM/bin/llvm-ar.exe' RANLIB='/c/Program Files/LLVM/bin/llvm-ranlib.exe' \
      "$source/configure" --target=x86_64-linux-gnu --prefix="$prefix" --disable-shared \
      CFLAGS='-O2 -mno-red-zone -fno-stack-protector' LDFLAGS='-fuse-ld=lld'
fi
make -j8 AR="$build/llvm-ar" RANLIB="$build/llvm-ranlib" > build.log 2>&1 || { tail -n 12 build.log; exit 1; }
make install AR="$build/llvm-ar" RANLIB="$build/llvm-ranlib" > install.log 2>&1 || { tail -n 12 install.log; exit 1; }
echo 'Built and installed static source-port musl.'
