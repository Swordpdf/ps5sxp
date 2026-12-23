# Where the PS5 toolchain, SDK and RADV live. Every value can be overridden from the environment.
# Sourced by build.sh and by the compiler wrappers.
_here=$(dirname "$(readlink -f "${PS5SXP_ENV:-$0}")")
[ -f "$_here/env.local" ] && . "$_here/env.local"
: "${PS5SX2_DEPS:=$HOME/ps5sx2-build/deps}"
: "${PS5_PAYLOAD_SDK:=$PS5SX2_DEPS/sdk285}"
: "${PS5_HELPER_SDK:=${PS5SXP_WORK:-$HOME/ps5sxp}/sdk-1442}"   # builds the helper and the installer (tools/make_sdk.sh)
: "${PS5_REL:=$HOME/ps2wt/rel262/ps5}"                 # PS5SX2's port folder: native tooling (read only)
: "${PS5_NATIVE:=$PS5_REL/proto/native}"
: "${PS5_NATIVE_TOOL:=$PS5_NATIVE/build/host/ps5-native-tool}"
: "${PS5_LIBC_BUILDER:=$HOME/rps5/PS5_Vulkan/tooling/native}"      # libc.prx (read only)
: "${PS5_RADV_ARCHIVE:=$HOME/sx2radv/radv/lib/libvulkan_radeon.ps5.a}"
: "${PS5_RADV_PLATFORM:?set it in tools/env.local: the libps5platform.a that RADV was built against}"
: "${PS5_RADV_BUILTINS:=/usr/lib/llvm-18/lib/clang/18/lib/linux/libclang_rt.builtins-x86_64.a}"
: "${PS5_LLVM_BIN:=$HOME/rps5/toolchain/LLVM-22.1.8-Linux-X64/bin}"
: "${PS5_CLANG:=$(command -v clang-18)}"
export PS5_PAYLOAD_SDK PS5_CLANG
