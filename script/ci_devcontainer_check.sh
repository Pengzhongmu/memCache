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

# =============================================================================
# ci_devcontainer_check.sh — CI validation via real Dockerfile + post_create.sh
# =============================================================================
# Reuses existing files directly — does NOT re-implement the flow:
#   1. docker build  →  .devcontainer/Dockerfile
#   2. docker run    →  .devcontainer/post_create.sh   (inside container)
#   3. docker run    →  script/run_all_examples.sh      (inside same container)
#
# Docker run args (mounts, devices, env) mirror .devcontainer/devcontainer.json.
#
# Usage:
#   bash script/ci_devcontainer_check.sh
#   bash script/ci_devcontainer_check.sh --help
#   bash script/ci_devcontainer_check.sh --mode bench
#   bash script/ci_devcontainer_check.sh --mode python,cpp
#   bash script/ci_devcontainer_check.sh --no-cache
#
# Exit codes:
#   0 = all steps passed
#   1 = prerequisite check or docker build/run failed
# =============================================================================

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

# ── Defaults ──────────────────────────────────────────────────────────────────
IMAGE_NAME="memcache-ci:latest"
MODE=""           # empty = run all examples (default mode)
NO_CACHE=false

# ── Parse args ────────────────────────────────────────────────────────────────
while [[ $# -gt 0 ]]; do
    case "$1" in
        --help)
            head -30 "$0" | sed -n '/^# Usage:/,/^# ===/p' | sed 's/^# //'
            exit 0
            ;;
        --mode)
            MODE="$2"
            shift 2
            ;;
        --no-cache)
            NO_CACHE=true
            shift
            ;;
        *)
            echo "[ERROR] Unknown option: $1 (use --help)"
            exit 1
            ;;
    esac
done

# ── Helpers ───────────────────────────────────────────────────────────────────
info()  { echo -e "  \e[36m[CI]\e[0m  $*"; }
ok()    { echo -e "  \e[32m[OK]\e[0m  $*"; }
err()   { echo -e "  \e[31m[ERR]\e[0m  $*"; }
header(){ echo -e "\n\e[1;34m━━━ $* ━━━\e[0m"; }

# ── Step 1: Check prerequisites ───────────────────────────────────────────────
check_prerequisites() {
    if ! command -v docker &>/dev/null; then
        err "docker not found. Install Docker or use a CI runner with Docker support."
        exit 1
    fi
    ok "docker: $(docker --version)"

    local npu_count
    npu_count=$(ls -d /dev/davinci[0-9]* 2>/dev/null | wc -l || true)
    if [[ "$npu_count" -eq 0 ]]; then
        err "No NPU devices found on host (/dev/davinci*)."
        exit 1
    fi
    ok "NPU: $npu_count device(s) on host"

    # Bind mount sources from devcontainer.json — must exist on host
    local mount_paths=(
        /usr/local/dcmi
        /usr/local/Ascend/driver/tools/hccn_tool
        /usr/local/bin/npu-smi
        /usr/local/Ascend/driver/lib64/
        /usr/local/Ascend/driver/version.info
        /etc/ascend_install.info
        /etc/hccn.conf
    )
    for p in "${mount_paths[@]}"; do
        if [[ ! -e "$p" ]]; then
            err "Bind mount source not found: $p"
            err "Ensure CANN driver is installed on the host."
            exit 1
        fi
    done
    ok "All bind mount sources exist"

    # Verify devcontainer files exist
    local devc_files=(
        "$PROJECT_DIR/.devcontainer/Dockerfile"
        "$PROJECT_DIR/.devcontainer/post_create.sh"
        "$PROJECT_DIR/.devcontainer/requirements.txt"
        "$PROJECT_DIR/script/run_all_examples.sh"
    )
    for f in "${devc_files[@]}"; do
        if [[ ! -f "$f" ]]; then
            err "Required file not found: $f"
            exit 1
        fi
    done
    ok "All devcontainer files present"
}

# ── Step 2: Build Docker image from .devcontainer/Dockerfile ───────────────────
build_image() {
    info "Building Docker image: $IMAGE_NAME"
    info "  Dockerfile: $PROJECT_DIR/.devcontainer/Dockerfile"

    local cache_flag=""
    if $NO_CACHE; then
        cache_flag="--no-cache"
        info "  --no-cache enabled (slower build)"
    fi

    docker build $cache_flag -t "$IMAGE_NAME" \
        -f "$PROJECT_DIR/.devcontainer/Dockerfile" \
        "$PROJECT_DIR" --network=host
    ok "Image built: $IMAGE_NAME"
}

# ── Step 3: Run container (mirrors devcontainer.json) ─────────────────────────
run_in_container() {
    info "Starting container..."

    # Build the run_all_examples.sh command based on --mode
    local run_cmd="bash script/run_all_examples.sh"
    if [[ -n "$MODE" ]]; then
        # Convert comma-separated mode to flags: "bench" → "--run-bench"
        # Supports: python, cpp, bench
        local mode_flags=""
        IFS=',' read -ra modes <<< "$MODE"
        for m in "${modes[@]}"; do
            case "$m" in
                python)  mode_flags="$mode_flags --python"  ;;
                cpp)     mode_flags="$mode_flags --cpp"     ;;
                bench)   mode_flags="$mode_flags --run-bench" ;;
                *)
                    err "Unknown mode: $m (supported: python, cpp, bench)"
                    exit 1
                    ;;
            esac
        done
        # When multiple modes are specified, run_all_examples.sh treats them
        # as mutually exclusive selectors. For multi-mode CI we run them
        # sequentially in separate invocations.
        if [[ ${#modes[@]} -gt 1 ]]; then
            run_cmd=""
            for m in "${modes[@]}"; do
                case "$m" in
                    python) run_cmd="$run_cmd bash script/run_all_examples.sh --python;"  ;;
                    cpp)    run_cmd="$run_cmd bash script/run_all_examples.sh --cpp;"     ;;
                    bench)  run_cmd="$run_cmd bash script/run_all_examples.sh --run-bench;" ;;
                esac
            done
            run_cmd="${run_cmd%;}"
        else
            run_cmd="$run_cmd $mode_flags"
        fi
    fi
    info "  Run command: $run_cmd"

    local inner="bash .devcontainer/post_create.sh"
    inner+=" && $run_cmd"

    # Mounts, devices, env from .devcontainer/devcontainer.json
    local run_args=(
        run --rm
        --network=host
        --privileged
        --shm-size=2g
        --device /dev/davinci_manager
        --device /dev/devmm_svm
        --device /dev/hisi_hdc
        -v "$PROJECT_DIR:/workspaces/memcache"
        -v /usr/local/dcmi:/usr/local/dcmi
        -v /usr/local/Ascend/driver/tools/hccn_tool:/usr/local/Ascend/driver/tools/hccn_tool
        -v /usr/local/bin/npu-smi:/usr/local/bin/npu-smi
        -v /usr/local/Ascend/driver/lib64/:/usr/local/Ascend/driver/lib64/
        -v /usr/local/Ascend/driver/version.info:/usr/local/Ascend/driver/version.info
        -v /etc/ascend_install.info:/etc/ascend_install.info
        -v /etc/hccn.conf:/etc/hccn.conf
        -e PYTHONUNBUFFERED=1
        -e PIP_INDEX_URL=https://mirrors.aliyun.com/pypi/simple/
        -e PIP_TRUSTED_HOST=mirrors.aliyun.com
        -e PRE_COMMIT_HOME=/root/.cache/pre-commit
        -e PIP_SYSTEM_SITE_PACKAGES=1
        -e CMAKE_BUILD_PARALLEL_LEVEL=$(nproc)
        -e MMC_BUILD_JOBS=$(nproc)
        -e PYTHON_HOME=/usr/local/python3.11.15
        -w /workspaces/memcache
    )

    # Pass through all davinci devices
    local dev
    for dev in /dev/davinci[0-9]*; do
        [[ -e "$dev" ]] && run_args+=(--device "$dev")
    done

    docker "${run_args[@]}" "$IMAGE_NAME" bash -c "$inner"
    local rc=$?
    if [[ $rc -ne 0 ]]; then
        err "Container exited with code $rc"
        exit $rc
    fi
    ok "Container run completed"
}

# ── Main ──────────────────────────────────────────────────────────────────────
echo ""
echo "============================================"
echo " MemCache CI — DevContainer Check"
echo " Project: $PROJECT_DIR"
echo " Image:   $IMAGE_NAME"
if [[ -n "$MODE" ]]; then
    echo " Mode:   $MODE"
else
    echo " Mode:   all (python + cpp + bench)"
fi
echo "============================================"

header "Step 1: Check prerequisites"
check_prerequisites

header "Step 2: Build Docker image (Dockerfile)"
build_image

header "Step 3: Run post_create.sh + run_all_examples.sh (in container)"
run_in_container

echo ""
echo "============================================"
echo " CI DevContainer Check — PASSED"
echo "============================================"
