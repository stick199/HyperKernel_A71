#!/usr/bin/env bash
set -euo pipefail

KERNEL_DIR="$(pwd)"
DEVICE="$1"
DEVICE2="$2"
SOC="$3"
RELEASE_TS="${4:-v1.0}"

build_kernel() {
    echo "-----------------------------------------------"
    echo "Beginning HyperKernel compilation for $DEVICE..."
    echo "-----------------------------------------------"

    export ARCH=arm64
    rm -rf out
    mkdir -p out

    export PATH="${KERNEL_DIR}/llvm-24/bin:${PATH}"

    KERNEL_MAKE_ENV="DTC_EXT=${KERNEL_DIR}/tools/dtc CONFIG_BUILD_ARM64_DT_OVERLAY=y"
    BUILD_VAR="-j$(nproc) -C ${KERNEL_DIR} O=${KERNEL_DIR}/out ${KERNEL_MAKE_ENV} ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- LLVM=1 LLVM_IAS=1"

    cat arch/arm64/configs/sdmmagpie_defconfig "arch/arm64/configs/${DEVICE}.config" > arch/arm64/configs/temp_defconfig
    if [[ -f "arch/arm64/configs/hyper.config" ]]; then
        echo "Applying arch/arm64/configs/hyper.config overlay..."
        printf '\n' >> arch/arm64/configs/temp_defconfig
        cat arch/arm64/configs/hyper.config >> arch/arm64/configs/temp_defconfig
    fi

    cat >> arch/arm64/configs/temp_defconfig <<'EOF'

# CONFIG_THINLTO is not set
# CONFIG_LTO_NONE is not set
CONFIG_LTO_CLANG=y
EOF

    make ${BUILD_VAR} temp_defconfig
    rm -f arch/arm64/configs/temp_defconfig
}

build_dtb() {
    echo "-----------------------------------------------"
    echo "Building kernel Image and dtbs..."
    echo "-----------------------------------------------"
    make ${BUILD_VAR}
    make ${BUILD_VAR} dtbs
}

build_dtbo() {
    echo "-----------------------------------------------"
    echo "Building dtbo.img..."
    echo "-----------------------------------------------"
    DTBO_FILES="$(find "${KERNEL_DIR}/out/arch/arm64/boot/dts/samsung/" -name "sm*150-sec-${DEVICE}-eur-overlay-*.dtbo")"
    "${KERNEL_DIR}/tools/mkdtimg" create "${KERNEL_DIR}/out/dtbo.img" --page_size=4096 ${DTBO_FILES}
}

export_raw_bundle() {
    echo "-----------------------------------------------"
    echo "Exporting raw boot bundle..."
    echo "-----------------------------------------------"
    mkdir -p "${KERNEL_DIR}/out/raw_bundle"
    cp -f "${KERNEL_DIR}/out/arch/arm64/boot/Image" "${KERNEL_DIR}/out/raw_bundle/Image"
    cp -f "${KERNEL_DIR}/out/arch/arm64/boot/dts/qcom/${SOC}.dtb" "${KERNEL_DIR}/out/raw_bundle/dtb"
    cp -f "${KERNEL_DIR}/out/dtbo.img" "${KERNEL_DIR}/out/raw_bundle/dtbo.img"
    cp -f "${KERNEL_DIR}/out/include/config/kernel.release" "${KERNEL_DIR}/out/raw_bundle/kernel.release"
}

prepare_susfs() {
    if [[ -f "${KERNEL_DIR}/out/fs/susfs/susfs_guard_lkm.ko" && -d "${KERNEL_DIR}/fs/susfs/module" ]]; then
        echo "-----------------------------------------------"
        echo "Preparing SUSFS KSU module..."
        echo "-----------------------------------------------"
        (
            cd "${KERNEL_DIR}/fs/susfs/module"
            cp -f "${KERNEL_DIR}/out/fs/susfs/susfs_guard_lkm.ko" lkm/susfs_guard_lkm.ko
            llvm-strip -d lkm/susfs_guard_lkm.ko
            rm -f lkm/placeholder
            zip -r9 -q "${KERNEL_DIR}/out/susfs4ksu-lkm-${RELEASE_TS}.zip" .
        )
    else
        echo "NOTE: susfs_guard_lkm.ko not emitted; skipping SUSFS LKM zip."
    fi
}

prepare_ak3() {
    cd "${KERNEL_DIR}/AnyKernel3"

    mv "${KERNEL_DIR}/out/dtbo.img" dtbo.img
    mv "${KERNEL_DIR}/out/arch/arm64/boot/Image" Image
    mv "${KERNEL_DIR}/out/arch/arm64/boot/dts/qcom/${SOC}.dtb" dtb

    sed -i "s/^kernel\.string=.*/kernel.string=HyperKernel for Galaxy A71 by @stick199/" anykernel.sh
    sed -i "s/^device\.name1=.*/device.name1=${DEVICE}/" anykernel.sh
    sed -i "s/^device\.name2=.*/device.name2=${DEVICE2}/" anykernel.sh

    cd "${KERNEL_DIR}"
}

build_kernel
build_dtb
build_dtbo
export_raw_bundle
prepare_susfs
prepare_ak3
