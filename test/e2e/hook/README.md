# ubsio Hook Stub

运行时 LD_PRELOAD 桩库，用内存 `std::map` 替代 SSD 实现 ubsio KV 存储的全部 13 个 `UbsioKvCache*` 接口。

## 构建

```bash
cd test/e2e/hook
cmake -B build && cmake --build build
# 产物: build/libubsio_kvc.so
```

## 使用

```bash
LD_PRELOAD=./build/libubsio_kvc.so ./mmc_local_service
```

## 验证

```bash
# 确认符号全部导出
nm -D build/libubsio_kvc.so | grep UbsioKvCache
```
