#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="/root/memcache"
BUILD_DIR="${ROOT_DIR}/cmake-build-debug-test"
PYTHON_SCRIPT="${ROOT_DIR}/example/python/hostShmExample/hostShmExample.py"
BUILD_CMD=(/usr/bin/cmake --build "${BUILD_DIR}" --target all -j 18)

LOCAL_CONFIG_PATH="${LOCAL_CONFIG_PATH:-/tmp/config/mmc-local.conf}"
WORK_CONFIG_DIR="${WORK_CONFIG_DIR:-/tmp/config}"

print_help() {
    cat <<EOF
Usage:
  bash example/python/hostShmExample/run_python_hostShmExample.sh [--interactive]

Description:
  Build and run hostShmExample.
  By default it starts processes 0 and 1, waits for the read/write check to finish,
  and exits. Pass --interactive to enter interactive mode.

Examples:
  cd /root/memcache && bash example/python/hostShmExample/run_python_hostShmExample.sh
  cd /root/memcache && bash example/python/hostShmExample/run_python_hostShmExample.sh --interactive
  python3 example/python/hostShmExample/hostShmExample.py --interactive  # after the runtime environment is prepared
EOF
}

build_binaries() {
    local CMAKE_CONFIG_CMD=(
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

    echo "Running cmake configuration: ${CMAKE_CONFIG_CMD[*]}" >&2

    if ! "${CMAKE_CONFIG_CMD[@]}"; then
        echo "CMake configuration failed. Removing build directory and retrying...." >&2
        rm -rf "${BUILD_DIR}"
        if ! "${CMAKE_CONFIG_CMD[@]}"; then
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
    local dramSize="16MB"

    mkdir -p "${WORK_CONFIG_DIR}"
    cp "${ROOT_DIR}/config/mmc-local.conf" "${LOCAL_CONFIG_PATH}"
    sed -i 's/^ock\.mmc\.log_level *= *.*/ock.mmc.log_level = error/' "${LOCAL_CONFIG_PATH}"
    sed -i 's/^ock\.mmc\.local_service\.protocol *= *.*/ock.mmc.local_service.protocol = host_shm/' "${LOCAL_CONFIG_PATH}"
    sed -i "s/^ock\\.mmc\\.local_service\\.dram\\.size *= *.*/ock.mmc.local_service.dram.size = ${dramSize}/" "${LOCAL_CONFIG_PATH}"
    sed -i "s/^ock\\.mmc\\.local_service\\.max\\.dram\\.size *= *.*/ock.mmc.local_service.max.dram.size = ${dramSize}/" "${LOCAL_CONFIG_PATH}"
}

run_example() {
    local pythonArgs=("$@")

    export PYTHONPATH="${ROOT_DIR}/src/memcache/python:${ROOT_DIR}/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid"
    export LD_LIBRARY_PATH="${BUILD_DIR}/src/memcache/csrc:${BUILD_DIR}/3rdparty/memfabric_hybrid/src/hybm/csrc:${BUILD_DIR}/3rdparty/memfabric_hybrid/src/smem/csrc:${LD_LIBRARY_PATH:-}"
    export HCOM_MAX_SLICE_SIZE="${HCOM_MAX_SLICE_SIZE:-32768}"
    export HCOM_RECV_DATA_SIZE="${HCOM_RECV_DATA_SIZE:-32768}"
    export HYBM_RDMA_SWAP_SPACE_SIZE="${HYBM_RDMA_SWAP_SPACE_SIZE:-32768}"
    export MMC_LOCAL_CONFIG_PATH="${LOCAL_CONFIG_PATH}"

    python3 "${PYTHON_SCRIPT}" "${pythonArgs[@]}"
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

    run_example "$@"
}

main "$@"
