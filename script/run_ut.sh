#!/bin/bash
# Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
# MemCache_Hybrid is licensed under Mulan PSL v2.
# You can use this software according to the terms and conditions of the Mulan PSL v2.
# You may obtain a copy of Mulan PSL v2 at:
#          http://license.coscl.org.cn/MulanPSL2
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
# EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
# MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
# See the Mulan PSL v2 for more details.

readonly SCRIPT_FULL_PATH=$(dirname $(readlink -f "$0"))
readonly PROJECT_FULL_PATH=$(dirname "$SCRIPT_FULL_PATH")

readonly BUILD_PATH="$PROJECT_FULL_PATH/build"
readonly OUTPUT_PATH="$PROJECT_FULL_PATH/output"
readonly HYBM_LIB_PATH="$OUTPUT_PATH/hybm/lib64"
readonly SMEM_LIB_PATH="$OUTPUT_PATH/smem/lib64"
readonly MEMCACHE_LIB_PATH="$OUTPUT_PATH/memcache/lib64"
readonly COVERAGE_PATH="$OUTPUT_PATH/coverage"
readonly TEST_REPORT_PATH="$OUTPUT_PATH/bin/gcover_report"
readonly MOCKCPP_PATH="$PROJECT_FULL_PATH/test/3rdparty/mockcpp"
readonly TEST_3RD_PATCH_PATH="$PROJECT_FULL_PATH/test/3rdparty/patch"
readonly MOCK_CANN_PATH="$MEMCACHE_LIB_PATH/cann"
readonly MOCK_MMC_CANN_PATH="$BUILD_PATH/test/ut/mock/cann"
readonly MOCK_MMC_DFC_PATH="$BUILD_PATH/test/ut/mock/dfc"
readonly MMC_BUILD_JOBS="${MMC_BUILD_JOBS:-32}"

TEST_FILTER="*$1*"
cd ${PROJECT_FULL_PATH}
rm -rf ${COVERAGE_PATH}
rm -rf ${TEST_REPORT_PATH}
mkdir -p ${BUILD_PATH}
mkdir -p ${TEST_REPORT_PATH}
mkdir -p ${OUTPUT_PATH}

set -e

dos2unix "$MOCKCPP_PATH/include/mockcpp/JmpCode.h"
dos2unix "$MOCKCPP_PATH/include/mockcpp/mockcpp.h"
dos2unix "$MOCKCPP_PATH/src/JmpCode.cpp"
dos2unix "$MOCKCPP_PATH/src/JmpCodeArch.h"
dos2unix "$MOCKCPP_PATH/src/JmpCodeX64.h"
dos2unix "$MOCKCPP_PATH/src/JmpCodeX86.h"
dos2unix "$MOCKCPP_PATH/src/JmpOnlyApiHook.cpp"
dos2unix "$MOCKCPP_PATH/src/UnixCodeModifier.cpp"
dos2unix $TEST_3RD_PATCH_PATH/*.patch
if command -v ninja &> /dev/null; then
    export GENERATOR="Ninja"
    export MAKE_CMD=ninja
else
    export GENERATOR="Unix Makefiles"
    export MAKE_CMD=make
fi

echo "cmake -G "$GENERATOR" -DCMAKE_BUILD_TYPE=DEBUG -DBUILD_GIT_COMMIT=OFF -DBUILD_GIT_COMMIT_GEN_FILE=OFF -DBUILD_TESTS=ON -DBUILD_OPEN_ABI=ON -S . -B ${BUILD_PATH}"
cmake -G "$GENERATOR" \
  -DCMAKE_BUILD_TYPE=DEBUG \
  -DBUILD_TESTS=ON \
  -DBUILD_GIT_COMMIT=OFF -DBUILD_GIT_COMMIT_GEN_FILE=OFF \
  -DBUILD_OPEN_ABI=ON \
  -S . -B ${BUILD_PATH}
${MAKE_CMD} install -j"${MMC_BUILD_JOBS}" -C ${BUILD_PATH}

# Acc TCP：UT 编译为 DEBUG 且通常未链 ASan；若 sibling hybrid 的 libacc_tcp_net.so 为 ASan 版，dlopen 会与 UT 二进制冲突。
# 策略：在 memcache/build 下缓存一份 Release 的 libacc_tcp_net.so（从 ../memfabric_hybrid 仅构建 acc_tcp_net_shared），供 MFAccTcpApi::LoadLibrary 使用。
ut_acc_lib_ok() {
  local so="$1"
  [[ -f "$so" ]] || return 1
  ! ldd "$so" 2>/dev/null | grep -qE 'libasan\.|libubsan\.'
}

readonly HYBRID_ROOT="${PROJECT_FULL_PATH}/../memfabric_hybrid"
readonly UT_ACC_DIR="${BUILD_PATH}/ut_acc_tcp_net"
readonly UT_ACC_SO="${UT_ACC_DIR}/libacc_tcp_net.so"

mkdir -p "${UT_ACC_DIR}"
_user_mmc_mf="${MMC_MF_LIB_DIR:-}"

# 优先使用本仓缓存的无 Sanitizer 的 Release lib；忽略环境中指向 ASan/Debug 产物的 MMC_MF_LIB_DIR。
if ut_acc_lib_ok "${UT_ACC_SO}"; then
  export MMC_MF_LIB_DIR="${UT_ACC_DIR}"
elif [[ -n "${_user_mmc_mf}" ]] && ut_acc_lib_ok "${_user_mmc_mf}/libacc_tcp_net.so"; then
  export MMC_MF_LIB_DIR="${_user_mmc_mf}"
elif [[ -d "${HYBRID_ROOT}" ]]; then
  echo "[run_ut] Preparing Release libacc_tcp_net.so for UT (from ${HYBRID_ROOT})..."
  _HYB_UT_BLD="${BUILD_PATH}/_hybrid_acc_for_memcache_ut"
  set +e
  cmake -G "${GENERATOR}" -S "${HYBRID_ROOT}" -B "${_HYB_UT_BLD}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTS=OFF \
    -DBUILD_GIT_COMMIT=OFF \
    -DBUILD_GIT_COMMIT_GEN_FILE=OFF
  _c=$?
  set -e
  if [[ ${_c} -eq 0 ]]; then
    cmake --build "${_HYB_UT_BLD}" -j"${MMC_BUILD_JOBS}" --target acc_tcp_net_shared
    _built="${_HYB_UT_BLD}/src/acc_links/csrc/libacc_tcp_net.so"
    if [[ -f "${_built}" ]]; then
      cp -f "${_built}" "${UT_ACC_SO}"
    fi
  else
    echo "[run_ut] WARN: cmake memfabric_hybrid for UT acc lib failed (code ${_c}); Acc TCP integration tests may fail."
  fi
  if ut_acc_lib_ok "${UT_ACC_SO}"; then
    export MMC_MF_LIB_DIR="${UT_ACC_DIR}"
  fi
fi
if [[ -z "${MMC_MF_LIB_DIR:-}" ]]; then
  for _d in "${HYBRID_ROOT}/output/acc_links/lib64" "${HYBRID_ROOT}/output/smem/lib64"; do
    if ut_acc_lib_ok "${_d}/libacc_tcp_net.so"; then
      export MMC_MF_LIB_DIR="${_d}"
      break
    fi
  done
  unset _d
fi
if [[ -z "${MMC_MF_LIB_DIR:-}" ]]; then
  echo "[run_ut] WARN: no usable libacc_tcp_net.so (non-sanitizer) found; set MMC_MF_LIB_DIR to a clean Release path or add sibling memfabric_hybrid."
elif [[ -n "${_user_mmc_mf}" && "${MMC_MF_LIB_DIR}" != "${_user_mmc_mf}" ]] && ! ut_acc_lib_ok "${_user_mmc_mf}/libacc_tcp_net.so"; then
  echo "[run_ut] NOTE: overriding MMC_MF_LIB_DIR (was ${_user_mmc_mf}) with ${MMC_MF_LIB_DIR} for non-sanitizer libacc_tcp_net.so."
fi
unset _user_mmc_mf

if [[ -n "${MMC_MF_LIB_DIR:-}" && -d "${MMC_MF_LIB_DIR}" ]]; then
  export LD_LIBRARY_PATH="${MMC_MF_LIB_DIR}:$LD_LIBRARY_PATH"
fi

export LD_LIBRARY_PATH=$MEMCACHE_LIB_PATH:$SMEM_LIB_PATH:$HYBM_LIB_PATH:$MOCK_CANN_PATH/driver/lib64:$MOCK_MMC_DFC_PATH:$MOCK_MMC_CANN_PATH:$LD_LIBRARY_PATH
export ASCEND_HOME_PATH=$MOCK_CANN_PATH
export ASAN_OPTIONS="detect_stack_use_after_return=1:allow_user_poisoning=1:detect_leaks=0"

cd "$OUTPUT_PATH/bin/ut" && ./test_mmc_test --gtest_break_on_failure --gtest_output=xml:"$TEST_REPORT_PATH/test_detail.xml" --gtest_filter=${TEST_FILTER}

mkdir -p "$COVERAGE_PATH"
cd "$OUTPUT_PATH"
readonly LCOV_IGN="mismatch,gcov"
lcov -d "$BUILD_PATH" --c --output-file "$COVERAGE_PATH"/coverage.info --ignore-errors "${LCOV_IGN}" \
  -rc lcov_branch_coverage=1 --rc lcov_excl_br_line="LCOV_EXCL_BR_LINE|SM_LOG*|SM_ASSERT*|BM_LOG*|BM_ASSERT*|SM_VALIDATE_*|ASSERT*|LOG_*|MMC_LOG*|MMC_RETURN*|MMC_ASSERT*|MMC_VALIDATE*"
lcov -e "$COVERAGE_PATH"/coverage.info "*/src/memcache/*" -o "$COVERAGE_PATH"/coverage.info --ignore-errors "${LCOV_IGN}" \
  --rc lcov_branch_coverage=1
lcov -r "$COVERAGE_PATH"/coverage.info "*/3rdparty/*" "*/src/hybm/csrc/driver/*" -o "$COVERAGE_PATH"/coverage.info \
  --ignore-errors "${LCOV_IGN}" --rc lcov_branch_coverage=1
genhtml -o "$COVERAGE_PATH"/result "$COVERAGE_PATH"/coverage.info --show-details --legend --rc lcov_branch_coverage=1

lines_rate=`lcov -r "$COVERAGE_PATH"/coverage.info -o "$COVERAGE_PATH"/coverage.info --ignore-errors "${LCOV_IGN}" --rc lcov_branch_coverage=1 | grep lines | grep -Eo "[0-9\.]+%" | tr -d '%'`
branches_rate=`lcov -r "$COVERAGE_PATH"/coverage.info -o "$COVERAGE_PATH"/coverage.info --ignore-errors "${LCOV_IGN}" --rc lcov_branch_coverage=1 | grep branches | grep -Eo "[0-9\.]+%" | tr -d '%'`
echo "lines    coverage rate: ${lines_rate}%"
echo "branches coverage rate: ${branches_rate}%"

if [[ $(awk "BEGIN {print (${lines_rate} < 70 || ${branches_rate} < 40) ? 1 : 0}") -eq 1 ]]; then
   echo "failed: lines coverage < 70% or branches coverage < 40%"
   exit -1
else
    exit 0
fi