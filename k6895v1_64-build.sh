#!/bin/bash
set -e

TOOLCHAIN="${TOOLCHAIN:-aarch64-linux-gnu-}"
JOBS="${JOBS:-$(nproc)}"

make k6895v1_64 LK_AS=BL2_EXT TEE=teei ARCH_arm64_TOOLCHAIN_PREFIX="$TOOLCHAIN" -j"$JOBS"
./mkimage build-k6895v1_64/lk.bin ./bl2_ext.cfg > build-k6895v1_64/lk-bl2_ext.img

make k6895v1_64 LK_AS=AEE ARCH_arm64_TOOLCHAIN_PREFIX="$TOOLCHAIN" -j"$JOBS"
./mkimage build-k6895v1_64/lk.bin ./aee.cfg > build-k6895v1_64/lk-aee.img

make k6895v1_64 ARCH_arm64_TOOLCHAIN_PREFIX="$TOOLCHAIN" -j"$JOBS"
./mkimage build-k6895v1_64/lk.bin ./lk.cfg > build-k6895v1_64/lk-lk.img

cat build-k6895v1_64/lk-aee.img build-k6895v1_64/lk-bl2_ext.img build-k6895v1_64/lk-lk.img main_dtb_header.bin > build-k6895v1_64/lk.img
