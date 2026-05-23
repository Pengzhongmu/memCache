# Script 说明

### 1 install dir
```
${INSTALL_PATH}/
          |--memcache_hybrid
              |-- latest
              |-- set_env.sh
              |-- ${version}
                   |-- ${arch}-${os}
                        |-- include    (头文件)
                        |-- bin        (用于TLS相关二进制文件)
                        |-- lib64      (so库)
                        |-- whl        (python的whl包)
                   |-- uninstall.sh
                   |-- version.info


default ${INSTALL_PATH} is /usr/local/
```

### 2 rule of package name
```
memcache_hybrid-${version}_${os}_${arch}.run
```

### 3 upgrade
support offline upgrade

### 4 where is the package
built from gitcode.com and placed on gitcode.com for downloading

### 5 脚本功能一览

| 脚本 | 功能 |
| --- | --- |
| `build.sh` | 编译+打包，生成 `.run` 安装包 |
| `build_and_pack_run.sh` | 编译+打包+运行一体化（含 ut） |
| `run_ut.sh` | 编译并运行单元测试 |
| `run_fuzz.sh` | 运行模糊测试 |
| `performance_compare.sh` | 性能对比测试 |
| `ci-pre-commit-pr.sh` | CI pre-commit 检查 |
| `run_pkg_maker/` | 打包工具目录（含 `install.sh`、`make_run.sh`、`run_header.sh`、`uninstall.sh`） |

### 6 使用示例

编译并打包：
```bash
./build.sh
```

编译并运行单元测试：
```bash
./run_ut.sh
```

查看构建产物版本：
```bash
strings libmf_smem.so | grep commit
```

### 7 check library version
user can get library version by linux 'strings' command

example to get the library version using 'strings' as following:
```
strings libmf_smem.so | grep commit

library version: 1.2.0, build time: Nov 20 2025 10:30:00, commit: a1b2c3d4e5f6a7b8c9d0e1f2a3b4c5d6e7f8a9b0
```