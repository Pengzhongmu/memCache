#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="/root/memcache"
BUILD_DIR="${ROOT_DIR}/cmake-build-debug"
PYTHON_SCRIPT="${ROOT_DIR}/example/python/clusterResilienceExample/clusterResilienceExample.py"
BUILD_CMD=(/usr/bin/cmake --build "${BUILD_DIR}" --target all -j 18)
PROCESS_COUNT="${PROCESS_COUNT:-4}"
DEVICE_ID_START="${DEVICE_ID_START:-0}"
LOOP_COUNT="${LOOP_COUNT:-3}"
SLEEP_SEC="${SLEEP_SEC:-2}"
RESTART_MODE="${RESTART_MODE:-full}"
cat > /tmp/mmc_failpoints.conf <<'EOF'
# MMAP callback 100
# ALLOC_LOCAL_MEMORY callback 100
EOF
TRACE_POINT_CONFIG_PATH="/tmp/mmc_failpoints.conf"

LOCAL_CONFIG_PATH="${LOCAL_CONFIG_PATH:-/tmp/config/mmc-local.conf}"
WORK_CONFIG_DIR="${WORK_CONFIG_DIR:-/tmp/config}"
IMPORT_CHECK="${IMPORT_CHECK:-1}"

print_help() {
    cat <<EOF
Usage:
  bash script/run_python_clusterResilienceExample.sh [processCount] [deviceIdStart] [loopCount] [sleepSec] [restartMode]

Arguments:
  processCount         Positive integer. Number of child processes per round. Default: ${PROCESS_COUNT}
  deviceIdStart        Non-negative integer. Starting device ID. Default: ${DEVICE_ID_START}
  loopCount            Positive integer. Number of rounds to execute. Default: ${LOOP_COUNT}
  sleepSec             Non-negative integer. Seconds to sleep after a successful round. Default: ${SLEEP_SEC}
  restartMode          Restart mode: full or reinit. Default: ${RESTART_MODE}
  tracePointConfigPath Fixed path inside the script: ${TRACE_POINT_CONFIG_PATH}

Examples:
  cd /root/memcache && bash script/run_python_clusterResilienceExample.sh

  cd /root/memcache && bash script/run_python_clusterResilienceExample.sh 4 0 3 10 full

  cd /root/memcache && bash script/run_python_clusterResilienceExample.sh 4 0 3 10 reinit

  cd /root/memcache && bash script/run_python_clusterResilienceExample.sh 4 0 3 10 full

  cd /root/memcache && PROCESS_COUNT=2 LOOP_COUNT=5 RESTART_MODE=reinit bash script/run_python_clusterResilienceExample.sh
EOF
}

build_binaries() {
    if [[ ! -f "${BUILD_DIR}/CMakeCache.txt" ]]; then
        echo "Build directory is not configured: ${BUILD_DIR}" >&2
        echo "Please run cmake first, for example:" >&2
        echo "  cd ${ROOT_DIR} && cmake -S . -B ${BUILD_DIR}" >&2
        exit 1
    fi

    if ! (
        cd "${BUILD_DIR}"
        "${BUILD_CMD[@]}"
    ); then
        echo "Build failed while updating shared objects." >&2
        echo "If CMake was not configured or the build directory is stale, please run cmake first, for example:" >&2
        echo "  cd ${ROOT_DIR} && cmake -S . -B ${BUILD_DIR}" >&2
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
    cp "${ROOT_DIR}/config/mmc-local.conf" "${LOCAL_CONFIG_PATH}"
    sed -i 's/^ock\.mmc\.log_level *= *.*/ock.mmc.log_level = warn/' "${LOCAL_CONFIG_PATH}"
    sed -i 's/ock.mmc.local_service.protocol = host_rdma/ock.mmc.local_service.protocol = host_tcp/' "${LOCAL_CONFIG_PATH}"
    sed -i 's/ock.mmc.local_service.dram.size = 1GB/ock.mmc.local_service.dram.size = 32MB/' "${LOCAL_CONFIG_PATH}"
}

run_import_check() {
    export PYTHONPATH="${ROOT_DIR}/src/memcache/python:${ROOT_DIR}/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid"
    export LD_LIBRARY_PATH="${BUILD_DIR}/src/memcache/csrc:${BUILD_DIR}/3rdparty/memfabric_hybrid/src/hybm/csrc:${BUILD_DIR}/3rdparty/memfabric_hybrid/src/smem/csrc:${LD_LIBRARY_PATH:-}"

    if [[ "${IMPORT_CHECK}" == "1" ]]; then
        python3 -c "from memcache_hybrid import DistributedObjectStore; print('import ok')"
    fi
}

run_example() {
    export PYTHONPATH="${ROOT_DIR}/src/memcache/python:${ROOT_DIR}/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid"
    export LD_LIBRARY_PATH="${BUILD_DIR}/src/memcache/csrc:${BUILD_DIR}/3rdparty/memfabric_hybrid/src/hybm/csrc:${BUILD_DIR}/3rdparty/memfabric_hybrid/src/smem/csrc:${LD_LIBRARY_PATH:-}"
    export HCOM_MAX_SLICE_SIZE="${HCOM_MAX_SLICE_SIZE:-32768}"
    export HCOM_RECV_DATA_SIZE="${HCOM_RECV_DATA_SIZE:-32768}"
    export HYBM_RDMA_SWAP_SPACE_SIZE="${HYBM_RDMA_SWAP_SPACE_SIZE:-32768}"
    export MMC_LOCAL_CONFIG_PATH="${LOCAL_CONFIG_PATH}"

    local cmd=(python3 "${PYTHON_SCRIPT}" "${PROCESS_COUNT}" "${DEVICE_ID_START}" "${LOOP_COUNT}" "${SLEEP_SEC}" "${RESTART_MODE}")
    if [[ -f "${TRACE_POINT_CONFIG_PATH}" ]]; then
        cmd+=("${TRACE_POINT_CONFIG_PATH}")
    fi

    "${cmd[@]}"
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

    if [[ $# -gt 0 ]]; then
        PROCESS_COUNT="${1:-${PROCESS_COUNT}}"
        DEVICE_ID_START="${2:-${DEVICE_ID_START}}"
        LOOP_COUNT="${3:-${LOOP_COUNT}}"
        SLEEP_SEC="${4:-${SLEEP_SEC}}"
        RESTART_MODE="${5:-${RESTART_MODE}}"
    fi

    build_binaries
    prepare_links
    prepare_configs

    run_import_check
    run_example
}

main "$@"
