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

set -e
readonly ROOT_PATH=$(dirname $(readlink -f "$0"))/..
CURRENT_DIR=$(pwd)
START_TIME=$(date +%s)

echo "========== MMC MetaService HA Setup =========="
echo "ROOT_PATH: ${ROOT_PATH}"

# ------------------------------------------------------------------
# Step 1: Build and package memcache_hybrid
# ------------------------------------------------------------------
echo "[Step 1/7] Building and packaging memcache_hybrid..."
bash "${ROOT_PATH}/script/build_and_pack_run.sh"

# ------------------------------------------------------------------
# Step 2: Build and package memfabric_hybrid (3rdparty, XPU_TYPE=NONE)
# ------------------------------------------------------------------
echo "[Step 2/7] Building and packaging memfabric_hybrid (cpu mode)..."
bash "${ROOT_PATH}/3rdparty/memfabric_hybrid/script/build_and_pack_run.sh" --xpu_type NONE

# ------------------------------------------------------------------
# Step 3: Install memcache_hybrid .run package
# ------------------------------------------------------------------
echo "[Step 3/7] Installing memcache_hybrid..."
MEMCACHE_RUN=$(ls "${ROOT_PATH}/output"/memcache_hybrid-*.run | head -1)
echo "  Package: ${MEMCACHE_RUN}"
bash "${MEMCACHE_RUN}"

# ------------------------------------------------------------------
# Step 4: Install memfabric_hybrid .run package
# ------------------------------------------------------------------
echo "[Step 4/7] Installing memfabric_hybrid..."
MEMFABRIC_RUN=$(ls "${ROOT_PATH}/3rdparty/memfabric_hybrid/output"/memfabric_hybrid-*.run | head -1)
echo "  Package: ${MEMFABRIC_RUN}"
bash "${MEMFABRIC_RUN}"

# ------------------------------------------------------------------
# Step 5: Set up environment (LD_LIBRARY_PATH + pip install wheels)
# ------------------------------------------------------------------
echo "[Step 5/7] Setting up environment..."

# Source set_env.sh for both installed packages
if [ -f /usr/local/memfabric_hybrid/set_env.sh ]; then
    source /usr/local/memfabric_hybrid/set_env.sh
    echo "  Sourced /usr/local/memfabric_hybrid/set_env.sh"
fi
if [ -f /usr/local/memcache_hybrid/set_env.sh ]; then
    source /usr/local/memcache_hybrid/set_env.sh
    echo "  Sourced /usr/local/memcache_hybrid/set_env.sh"
fi

# Determine arch-os string for locating installed wheel files
if [ "$(uname -m | grep -c -i 'x86_64')" -ne 0 ]; then
    readonly ARCH_OS="x86_64-linux"
elif [ "$(uname -m | grep -c -i 'aarch64')" -ne 0 ]; then
    readonly ARCH_OS="aarch64-linux"
else
    echo "[ERROR] Unsupported architecture: $(uname -m)"
    exit 1
fi
echo "  ARCH_OS: ${ARCH_OS}"

# Force-reinstall memfabric_hybrid wheel
MF_WHEEL=$(find /usr/local/memfabric_hybrid/latest/${ARCH_OS}/wheel -name "*.whl" -print -quit 2>/dev/null || true)
if [ -n "${MF_WHEEL}" ]; then
    echo "  Installing wheel: ${MF_WHEEL}"
    pip3 install --break-system-packages --no-deps --force-reinstall "${MF_WHEEL}"
else
    echo "  [WARN] memfabric_hybrid wheel not found, skipping."
fi

# Force-reinstall memcache_hybrid wheel
MMC_WHEEL=$(find /usr/local/memcache_hybrid/latest/${ARCH_OS}/wheel -name "*.whl" -print -quit 2>/dev/null || true)
if [ -n "${MMC_WHEEL}" ]; then
    echo "  Installing wheel: ${MMC_WHEEL}"
    pip3 install --break-system-packages --no-deps --force-reinstall "${MMC_WHEEL}"
else
    echo "  [WARN] memcache_hybrid wheel not found, skipping."
fi

# ------------------------------------------------------------------
# Step 6: Configure MetaService HA (enable HA in config)
# ------------------------------------------------------------------
echo "[Step 6/7] Configuring MetaService HA..."
cp "${ROOT_PATH}/config/mmc-meta.conf" /tmp/mmc-meta.conf
sed -i 's/ock.mmc.meta.ha.enable = false/ock.mmc.meta.ha.enable = true/' /tmp/mmc-meta.conf
sed -i 's/ock.mmc.log_level = info/ock.mmc.log_level = debug/' /tmp/mmc-meta.conf
echo "  Config copied to /tmp/mmc-meta.conf with HA enabled and log level set to debug."

# ------------------------------------------------------------------
# Step 7: Start MetaService (HA single-instance mode)
# ------------------------------------------------------------------
echo "[Step 7/7] Starting MetaService (HA single-instance mode)..."
export MMC_META_CONFIG_PATH=/tmp/mmc-meta.conf
python3 "${ROOT_PATH}/example/python/test_mmc_meta_service.py" &
META_PID=$!

# Wait briefly for the service to start and print initial logs
sleep 1
echo ""
echo "--- MetaService startup log (/var/log/memcache_hybrid/logs/mmc-meta.log) ---"
if [ -f /var/log/memcache_hybrid/logs/mmc-meta.log ]; then
    cat /var/log/memcache_hybrid/logs/mmc-meta.log
else
    echo "[WARN] Log file not yet created. Service may still be initializing."
fi

# Clean up: stop the MetaService process
echo ""
echo "Stopping MetaService (PID ${META_PID})..."
kill ${META_PID} 2>/dev/null || true
# Wait for graceful shutdown
wait ${META_PID} 2>/dev/null || true
echo "MetaService stopped."

# ------------------------------------------------------------------
# Done
# ------------------------------------------------------------------
END_TIME=$(date +%s)
ELAPSED=$((END_TIME - START_TIME))

echo ""
echo "========== MMC Meta HA service started =========="
echo "  PID: ${META_PID}"
echo "  Config: ${MMC_META_CONFIG_PATH}"
echo "  Total elapsed time: ${ELAPSED}s"
echo "================================================="

cd "${CURRENT_DIR}"
