#!/bin/bash
set -x
rm -rf /root/ascend/log/debug/plog/*
source /usr/local/Ascend/ascend-toolkit/set_env.sh
source /usr/local/memcache_hybrid/set_env.sh
source /usr/local/memfabric_hybrid/set_env.sh
export HCOM_SET_LOG_LEVEL=3
export MMC_LOCAL_CONFIG_PATH=$PWD/mmc-local.conf
export ASCEND_RT_VISIBLE_DEVICES=0,1,2,3,4,5,6,7

# 解析入参
PROCESS_COUNT=1
BATCH_SIZE=16
BLOCK_SIZE=1048576
CALL_COUNT=100
IS_2D=1
IS_HBM=1
USE_MOONCAKE=0
DO_READ=0


# 参数检查
while getopts 'p:b:s:n:d:t:' OPT; do
  case $OPT in
  p)
    PROCESS_COUNT="$OPTARG"
    ;;
  b)
    BATCH_SIZE="$OPTARG"
    ;;
  s)
    BLOCK_SIZE="$OPTARG"
    ;;
  n)
    CALL_COUNT="$OPTARG"
    ;;
  d)
    IS_2D="$OPTARG"
    ;;    
  t)
    USE_MOONCAKE="$OPTARG"
    ;;   
  h)
    IS_HBM="$OPTARG"
    ;;       
  ?)
    echo "params: -p <process count> -b <batch size> -s <block size> -n <call count> -d <is 2d block, 0|1> -t <use mooncake or memcache, 0|1> -h <HBM or DRAM>"
    echo 'eg: bash read_start.sh -p 8 -b 32 -s 1048576 -n 1000 -d 0
    exit 1
    ;;
  esac
done

python3 read_mutil_process.py ${DO_READ} ${PROCESS_COUNT} ${BATCH_SIZE} ${BLOCK_SIZE} ${CALL_COUNT} ${IS_2D} ${USE_MOONCAKE} ${IS_HBM}
