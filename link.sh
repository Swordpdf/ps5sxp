#!/usr/bin/env bash
# Links PS5SXP's static libraries with RADV into a signed eboot.bin. Run by build.sh; the recipe is PS5SX2's
# (ps5/coreorbis/link-radv.sh), which explains the platform layer's bindings.
#   link.sh <work folder>
set -euo pipefail
repo=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
work=$1
PS5SXP_ENV=$repo/tools/env.sh
. "$repo/tools/env.sh"
SDK=$PS5_PAYLOAD_SDK
out=$work/link
LLD=${LLD:-ld.lld-18}
NM=${NM:-llvm-nm-18}
mkdir -p "$out"

for f in "$PS5_RADV_ARCHIVE" "$PS5_RADV_PLATFORM" "$PS5_RADV_BUILTINS" "$PS5_NATIVE_TOOL" "$work/build/lib/libps5main.a"; do
	[[ -f $f ]] || { echo "[link] missing: $f" >&2; exit 1; }
done
radv_sha=$(sha256sum "$PS5_RADV_ARCHIVE" | cut -c1-12)
echo "[link] RADV $radv_sha ($PS5_RADV_ARCHIVE)"

cc() { sh "$PS5_NATIVE/tooling/prospero-clang18" -O2 -ffunction-sections -fdata-sections "$@"; }
for item in app_crt app_cpp_runtime; do
	cc -std=c++20 -c "$PS5_NATIVE/tooling/native/$item.cpp" -o "$out/$item.o"
done
cc -c "$PS5_REL/coreorbis/radv-bindings.S" -o "$out/radv-bindings.o"

flags=(--wrap=pthread_create --wrap=pthread_join --wrap=pthread_detach --wrap=fclose --wrap=fflush)
for name in malloc calloc realloc free posix_memalign aligned_alloc memalign \
	malloc_usable_size reallocf reallocarray getline getdelim; do
	flags+=("--wrap=$name")
done
bound=(mkstemps openlog popen pclose open_memstream __xuname __assert
	__memset_chk regcomp regexec regfree regerror newlocale freelocale
	strtod_l strtof_l dladdr utimensat localeconv_l strtoll_l strtoull_l strtold_l
	snprintf_l sscanf_l asprintf_l strcoll_l strxfrm_l strftime_l wcscoll_l wcsxfrm_l
	btowc_l wctob_l iswctype_l mbrlen_l mbrtowc_l mbsrtowcs_l mbsnrtowcs_l wcrtomb_l
	wcsnrtombs_l mbtowc_l ___mb_cur_max_l ___runetype_l ___tolower_l ___toupper_l
	__runes_for_locale catopen catgets catclose backtrace backtrace_symbols_fd
	__cxa_thread_atexit_impl arc4random arc4random_buf arc4random_uniform statvfs fstatvfs
	futimens opendir fdopendir readdir rewinddir dirfd closedir nl_langinfo nl_langinfo_l getpwuid_r
	posix_fallocate openat unlinkat fchmodat fstatat mkdirat renameat memfd_create)
platform=$("$NM" --defined-only "$PS5_RADV_PLATFORM" 2>/dev/null || true)
for name in access localeconv strcasestr mkstemp readlink link symlink; do
	if grep -q " T ps5_$name$" <<<"$platform"; then bound+=("$name"); fi
done
{
	printf '{\n    local:\n'
	for name in "${bound[@]}"; do
		flags+=("--defsym=$name=ps5_$name")
		printf '        %s;\n' "$name"
	done
	printf '};\n'
} > "$out/platform-local.map"
flags+=(--version-script "$out/platform-local.map")

# RADV's archive has its own zlib, all of it linked in: PPSSPP's would be there twice.
mapfile -t libs < <(find "$work/build" -name '*.a' ! -name 'libz*static*.a' ! -name 'libzlib*.a' ! -name 'libz.a' | sort)
mapfile -t stubs < <(find "$SDK/target/lib" -maxdepth 1 -name '*.so' ! -name 'libScePosixForWebKit.so' ! -name 'libSceGLSlimVSH.so' | sort)
echo "[link] ${#libs[@]} static libraries"

# The C++ runtime comes before the console's modules: their libc has one too, and an exception thrown by the one and
# unwound with the other's __gxx_personality_v0 crashes.
pie() {
	"$LLD" -m elf_x86_64 -pie -z max-page-size=0x4000 -mllvm -emulated-tls --hash-style=gnu --gc-sections \
		-T "$PS5_NATIVE/tooling/native/ps5-pie.ld" -T "$PS5_REL/coreorbis/orbis-shims/ehframe.ld" --eh-frame-hdr \
		--version-script "$PS5_NATIVE/tooling/native/app-symbols.map" "${flags[@]}" "$@" -e _start --no-dynamic-linker \
		--error-limit=0 -Map="$out/llvm-pie.map" -o "$out/llvm-pie.elf" \
		"$out/app_crt.o" "$out/app_cpp_runtime.o" "$out/radv-bindings.o" \
		--start-group "${libs[@]}" --end-group \
		--whole-archive "$PS5_RADV_ARCHIVE" --no-whole-archive \
		-u _Unwind_Backtrace -u __gxx_personality_v0 -u __dynamic_cast \
		--start-group "$SDK/target/lib/libc++.a" "$SDK/target/lib/libc++abi.a" "$SDK/target/lib/libunwind.a" --end-group \
		--as-needed "${stubs[@]}" -L "$SDK/target/lib" \
		"$SDK/target/lib/libc++.a" "$SDK/target/lib/libc++abi.a" "$SDK/target/lib/libunwind.a" "$SDK/target/lib/libc.a" \
		"$PS5_RADV_PLATFORM" "$PS5_RADV_BUILTINS" -lpthread
}
pie
echo "[link] first pass done"
python3 "$PS5_REL/genmap.py" "$out/llvm-pie.elf" "$SDK/target/lib" "$out/exports.map"
pie --version-script "$out/exports.map"
"$NM" "$out/llvm-pie.elf" > "$out/llvm-pie.nm"
grep -qE ' [Tt] radv_GetInstanceProcAddr$' "$out/llvm-pie.nm" || { echo "[link] RADV isn't in the eboot" >&2; exit 1; }
if mixed=$(grep -E ' U (__cxa_|__gxx_|_Unwind_|__dynamic_cast|_ZTV|_ZTI|_ZTS)' "$out/llvm-pie.nm" | grep -v ' __cxa_atexit$'); then
	printf '[link] the console'"'"'s C++ runtime is mixed in:\n%s\n' "$mixed" >&2
	exit 1
fi
echo "[link] second pass done"
"$PS5_NATIVE_TOOL" link --in "$out/llvm-pie.elf" --out "$out/eboot.elf" --stub-dir "$SDK/target/lib" \
	--module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
"$PS5_NATIVE_TOOL" self --sign --in "$out/eboot.elf" --out "$out/eboot.bin" --magic 0x1D3D154F
"$PS5_NATIVE_TOOL" self --inspect --file "$out/eboot.bin"
printf 'RADV archive sha256: %s\n' "$(sha256sum "$PS5_RADV_ARCHIVE" | cut -d' ' -f1)" > "$out/PROVENANCE.txt"
ls -la "$out/eboot.bin"
