#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="/root/memcache"
BUILD_DIR="${ROOT_DIR}/cmake-build-debug-test"
PYTHON_SCRIPT="${ROOT_DIR}/example/python/test_mmc_meta_service.py"
BUILD_CMD=(/usr/bin/cmake --build "${BUILD_DIR}" --target all -j 18)

META_CONFIG_PATH="${META_CONFIG_PATH:-/tmp/config/mmc-meta.conf}"
WORK_CONFIG_DIR="${WORK_CONFIG_DIR:-/tmp/config}"

print_help() {
    cat <<EOF
Usage:
  bash example/python/run_mmc_meta_service.sh

Description:
  Build and run MetaService with example/python/test_mmc_meta_service.py.
  The service runs in the foreground. Press Ctrl-C to stop it.

Examples:
  cd /root/memcache && bash example/python/run_mmc_meta_service.sh
  META_CONFIG_PATH=/tmp/mmc-meta.conf bash example/python/run_mmc_meta_service.sh
EOF
}

build_binaries() {
    local cmakeConfigCmd=(
        /usr/bin/cmake
        -S "${ROOT_DIR}"
        -B "${BUILD_DIR}"
        -G Ninja
        -DXPU_TYPE=NONE
        -DCMAKE_COMPILER=gcc
        -DBUILD_WITH_RDMA=OFF
        -DBUILD_GIT_COMMIT_GEN_FILE=OFF
        -DBUILD_GIT_COMMIT=OFF
        -DCMAKE_BUILD_TYPE=Debug
        -DBUILD_PYTHON_BINDING=ON
    )

    echo "Running cmake configuration: ${cmakeConfigCmd[*]}" >&2

    if ! "${cmakeConfigCmd[@]}"; then
        echo "CMake configuration failed. Removing build directory and retrying...." >&2
        rm -rf "${BUILD_DIR}"
        if ! "${cmakeConfigCmd[@]}"; then
            echo "CMake configuration failed again after cleanup." >&2
            exit 1
        fi
    fi

    echo "Running cmake build: ${BUILD_CMD[*]}" >&2
    if ! (
        cd "${BUILD_DIR}"
        "${BUILD_CMD[@]}"
    ); then
        echo "Build failed." >&2
        exit 1
    fi
}

link_file() {
    local sourcePath="$1"
    local targetPath="$2"

    mkdir -p "$(dirname "${targetPath}")"
    ln -sfn "${sourcePath}" "${targetPath}"
}

prepare_links() {
    mkdir -p "${ROOT_DIR}/src/memcache/python/memcache_hybrid/lib"
    mkdir -p "${ROOT_DIR}/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid/memfabric_hybrid/lib"

    link_file "${BUILD_DIR}/src/memcache/csrc/python_wrapper/_pymmc.cpython-312-x86_64-linux-gnu.so" \
        "${ROOT_DIR}/src/memcache/python/memcache_hybrid/_pymmc.cpython-312-x86_64-linux-gnu.so"
    link_file "${BUILD_DIR}/src/memcache/csrc/libmf_memcache.so" \
        "${ROOT_DIR}/src/memcache/python/memcache_hybrid/lib/libmf_memcache.so"

    link_file "${BUILD_DIR}/3rdparty/memfabric_hybrid/src/smem/csrc/python_wrapper/memfabric_hybrid/_pymf_hybrid.cpython-312-x86_64-linux-gnu.so" \
        "${ROOT_DIR}/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid/memfabric_hybrid/_pymf_hybrid.cpython-312-x86_64-linux-gnu.so"
    link_file "${BUILD_DIR}/3rdparty/memfabric_hybrid/src/smem/csrc/python_wrapper/mk_transfer_adapter/_pymf_transfer.cpython-312-x86_64-linux-gnu.so" \
        "${ROOT_DIR}/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid/memfabric_hybrid/_pymf_transfer.cpython-312-x86_64-linux-gnu.so"
    link_file "${BUILD_DIR}/3rdparty/memfabric_hybrid/src/hybm/csrc/libmf_hybm_core.so" \
        "${ROOT_DIR}/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid/memfabric_hybrid/lib/libmf_hybm_core.so"
    link_file "${BUILD_DIR}/3rdparty/memfabric_hybrid/src/smem/csrc/libmf_smem.so" \
        "${ROOT_DIR}/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid/memfabric_hybrid/lib/libmf_smem.so"
}

prepare_configs() {
    mkdir -p "${WORK_CONFIG_DIR}"
    cp "${ROOT_DIR}/config/mmc-meta.conf" "${META_CONFIG_PATH}"
    sed -i 's/^ock\.mmc\.log_level *= *.*/ock.mmc.log_level = info/' "${META_CONFIG_PATH}"
    sed -i 's/^ock\.mmc\.meta\.ha\.enable *= *.*/ock.mmc.meta.ha.enable = true/' "${META_CONFIG_PATH}"
}

run_meta_service() {
    export PYTHONPATH="${ROOT_DIR}/src/memcache/python:${ROOT_DIR}/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid"
    export LD_LIBRARY_PATH="${BUILD_DIR}/src/memcache/csrc:${BUILD_DIR}/3rdparty/memfabric_hybrid/src/hybm/csrc:${BUILD_DIR}/3rdparty/memfabric_hybrid/src/smem/csrc:${LD_LIBRARY_PATH:-}"
    export MMC_META_CONFIG_PATH="${META_CONFIG_PATH}"

    python3 "${PYTHON_SCRIPT}"
}

main() {
    if [[ $# -gt 0 ]]; then
        case "${1}" in
            -h|--help|help)
                print_help
                exit 0
                ;;
        esac
    fi

    build_binaries
    prepare_links
    prepare_configs

    run_meta_service
}

main "$@"
