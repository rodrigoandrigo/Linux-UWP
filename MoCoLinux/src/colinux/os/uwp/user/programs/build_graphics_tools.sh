#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
export PATH=/ucrt64/bin:/usr/bin:$PATH
root=$(cygpath -u "${MOCO_GRAPHICS_ROOT:?}")
prefix=$(cygpath -u "${MOCO_GRAPHICS_PREFIX:?}")
build="$root/.native-kernel/build-graphics"
sources="$root/.native-kernel/graphics-sources"
programs="$root/src/colinux/os/uwp/user/programs"
# Export the pinned kernel's x86 UAPI; no kernel configuration is changed.
mkdir -p "$build/uapi"
if [ ! -f "$build/uapi/usr/include/linux/input.h" ]; then
    make -C "$root/.native-kernel/lkl-source" O="$build/uapi" ARCH=x86 HOSTCC=/usr/bin/gcc headers -j8 > "$build/uapi.log" 2>&1 || { tail -n 15 "$build/uapi.log"; exit 1; }
fi
cp -r "$build/uapi/usr/include/"* "$prefix/include/"
# A native scanner is a build tool, never a target executable.
native="$build/wayland-tools"
if [ ! -f "$native/build.ninja" ]; then
    CC=/ucrt64/bin/gcc /ucrt64/bin/meson setup "$(cygpath -m "$native")" "$(cygpath -m "$sources/wayland-1.22.0")" \
      --prefix="$(cygpath -m "$build/native")" -Dlibraries=false -Dtests=false -Ddocumentation=false -Ddtd_validation=false
fi
/ucrt64/bin/meson compile -C "$(cygpath -m "$native")" -j8
/ucrt64/bin/meson install -C "$(cygpath -m "$native")" --no-rebuild
export PKG_CONFIG_PATH="$(cygpath -m "$build/native/lib/pkgconfig")"
cat > "$build/clang-ffi" <<EOF
#!/usr/bin/env bash
exec '$(cygpath -u "$(command -v python.exe)")' '$(cygpath -m "$programs/graphics_cc.py")' "\$@"
EOF
chmod +x "$build/clang-ffi"
mkdir -p "$build/libffi"
cd "$build/libffi"
if [ ! -f Makefile ]; then
    CC="$build/clang-ffi" AR='/c/Program Files/LLVM/bin/llvm-ar.exe' RANLIB='/c/Program Files/LLVM/bin/llvm-ranlib.exe' \
      "$sources/libffi-3.4.6/configure" --host=x86_64-linux-gnu --prefix="$prefix" --disable-static --disable-docs \
      CFLAGS='-O2 -fPIC -mno-red-zone' > configure.log 2>&1 || { tail -n 15 configure.log; exit 1; }
fi
objects='src/prep_cif.lo src/types.lo src/raw_api.lo src/java_raw_api.lo src/closures.lo src/tramp.lo src/x86/ffi64.lo src/x86/unix64.lo src/x86/ffiw64.lo src/x86/win64.lo'
make -j8 $objects > build.log 2>&1 || { tail -n 15 build.log | cut -c1-500; exit 1; }
./../clang-ffi -shared -Wl,-soname,libffi.so.8 -Wl,--no-undefined $(find src -name '*.o') -o "$prefix/lib/libffi.so.8"
cp "$prefix/lib/libffi.so.8" "$prefix/lib/libffi.so"
cp include/ffi.h "$sources/libffi-3.4.6/src/x86/ffitarget.h" "$prefix/include/"
mkdir -p "$prefix/lib/pkgconfig"
cp libffi.pc "$prefix/lib/pkgconfig/"
sed -i "s|$prefix|$(cygpath -m "$prefix")|g" "$prefix/lib/pkgconfig/libffi.pc"
