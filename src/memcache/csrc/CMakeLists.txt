# Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
# MemCache_Hybrid is licensed under Mulan PSL v2.
# You can use this software according to the terms and conditions of the Mulan PSL v2.
# You may obtain a copy of Mulan PSL v2 at:
#          http://license.coscl.org.cn/MulanPSL2
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
# EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
# MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
# See the Mulan PSL v2 for more details.

if (BUILD_PYTHON STREQUAL "ON")
    if ((NOT DEFINED PYTHON_LIBRARY) OR ("${PYTHON_LIBRARY}" MATCHES "NOTFOUND"))
        file(GLOB MMC_PYTHON_INTERNAL_PATHS
                "/opt/_internal/cpython-3.8.*/lib"
                "/opt/_internal/cpython-3.9.*/lib"
                "/opt/_internal/cpython-3.10.*/lib"
                "/opt/_internal/cpython-3.11.*/lib"
                "/opt/_internal/cpython-3.12.*/lib"
                "/opt/_internal/cpython-3.13.*/lib"
                "/opt/_internal/cpython-3.14.*/lib"
            )
        find_library(MMC_PYTHON_EMBED_LIBRARY
                    NAMES python3.8 python3.9 python3.10 python3.11 python3.12 python3.13 python3.14
                    PATHS
                        ${MMC_PYTHON_INTERNAL_PATHS}
                        /usr/lib64
                        /usr/lib
        )
        if (MMC_PYTHON_EMBED_LIBRARY)
            set(PYTHON_LIBRARY "${MMC_PYTHON_EMBED_LIBRARY}" CACHE FILEPATH "Python library for embedding" FORCE)
            set(PYTHON_LIBRARIES "${MMC_PYTHON_EMBED_LIBRARY}" CACHE STRING "Python libraries for embedding" FORCE)
            message(STATUS "PYTHON_LIBRARY fallback to: ${PYTHON_LIBRARY}")
        endif ()
    endif ()

    find_package(pybind11 REQUIRED)

    # manylinux 兼容：伪造 Python3::Python 目标
    if(NOT TARGET Python3::Python)
        message(STATUS "manylinux env: creating dummy Python3::Python target")

        # 从 pybind11 找到的 Python 可执行文件动态获取 include 路径
        execute_process(
            COMMAND ${PYTHON_EXECUTABLE} -c "import sysconfig; print(sysconfig.get_path('include'))"
            OUTPUT_VARIABLE PYTHON_INCLUDE_DIR
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        message(STATUS "Python include dir: ${PYTHON_INCLUDE_DIR}")

        add_library(Python3::Python INTERFACE IMPORTED GLOBAL)
        target_include_directories(Python3::Python INTERFACE ${PYTHON_INCLUDE_DIR})
        if (DEFINED PYTHON_LIBRARY AND NOT "${PYTHON_LIBRARY}" MATCHES "NOTFOUND")
            target_link_libraries(Python3::Python INTERFACE ${PYTHON_LIBRARY})
        endif ()
    endif()

endif ()
include_directories(
        ${PROJECT_MMC_SRC_BASE}/include/
        ${PROJECT_MMC_SRC_BASE}/include/cpp/
        ${PROJECT_MMC_SRC_BASE}/csrc/
        ${PROJECT_MMC_SRC_BASE}/csrc/common
        ${PROJECT_MMC_SRC_BASE}/csrc/config
        ${PROJECT_MMC_SRC_BASE}/csrc/client
        ${PROJECT_MMC_SRC_BASE}/csrc/local_service
        ${PROJECT_MMC_SRC_BASE}/csrc/entities
        ${PROJECT_MMC_SRC_BASE}/csrc/ha
        ${PROJECT_MMC_SRC_BASE}/csrc/meta_service
        ${PROJECT_MMC_SRC_BASE}/csrc/log
        ${PROJECT_MMC_SRC_BASE}/csrc/net
        ${PROJECT_MMC_SRC_BASE}/csrc/net/acc_links_impl
        ${PROJECT_MMC_SRC_BASE}/csrc/proto
        ${PROJECT_MMC_SRC_BASE}/csrc/under_api/mf_smem
        ${PROJECT_MMC_SRC_BASE}/csrc/under_api/ubs_io
        ${PROJECT_SMEM_SRC_BASE}/include/host
        ${PROJECT_SMEM_SRC_BASE}/csrc/common
        ${PROJECT_SMEM_SRC_BASE}/csrc/config_store
        ${PROJECT_UTIL_SRC_BASE}/ptracer/include
        ${PROJECT_ACCLINKS_SRC_BASE}/include
        ${PROJECT_3RDPARTY_BIN_DIR}/spdlog/include/
        ${PROJECT_3RDPARTY_SRC_DIR}/log/spdlog/include
        ${PROJECT_3RDPARTY_SRC_DIR}/cpp-httplib
        ${PROJECT_3RDPARTY_SRC_DIR}/nlohmann/json/single_include/
        ${PROJECT_3RDPARTY_SRC_DIR}/prometheus-cpp-lite/simpleapi/include
        ${PROJECT_3RDPARTY_SRC_DIR}/prometheus-cpp-lite/core/include
)

if (BUILD_TESTS STREQUAL "ON")
    include_directories(
            ${PROJECT_SOURCE_DIR}/test/ut/testcase/memcache/include)
endif ()

if (BUILD_PYTHON STREQUAL "ON")
    include_directories(
            ${PYTHON_INCLUDE_DIR}
            ${PYTHON_PYBIND11_HOME}/include/
    )
endif ()

## define src variables
set(MMC_SRC_COMMON "")
set(MMC_SRC_CLIENT "")
set(MMC_SRC_LOCAL_SERVICE "")
set(MMC_SRC_ENTITIES "")
set(MMC_SRC_HA "")
set(MMC_SRC_META_SERVICE "")
set(MMC_SRC_NET "")
set(MMC_SRC_PROTO "")
set(MMC_SRC_UNDER_API_MF_SMEM "")
set(MMC_SRC_UNDER_API_UBS_IO "")

## add files into src variables
aux_source_directory(common MMC_SRC_COMMON)
aux_source_directory(config MMC_SRC_CONFIG)
aux_source_directory(client MMC_SRC_CLIENT)
aux_source_directory(local_service MMC_SRC_LOCAL_SERVICE)
aux_source_directory(entities MMC_SRC_ENTITIES)
aux_source_directory(ha MMC_SRC_HA)
aux_source_directory(meta_service MMC_SRC_META_SERVICE)
aux_source_directory(net MMC_SRC_NET)
aux_source_directory(log MMC_SRC_LOG)
aux_source_directory(net/acc_links_impl MMC_SRC_NET_ACC)
aux_source_directory(proto MMC_SRC_PROTO)
aux_source_directory(under_api/mf_smem MMC_SRC_UNDER_API_MF_SMEM)
aux_source_directory(under_api/ubs_io MMC_SRC_UNDER_API_UBS_IO)

# set whole source for platform
set(PLATFORM_SRC ${MMC_SRC_COMMON}
        ${MMC_SRC_CONFIG}
        ${MMC_SRC_CLIENT}
        ${MMC_SRC_LOCAL_SERVICE}
        ${MMC_SRC_ENTITIES}
        ${MMC_SRC_HA}
        ${MMC_SRC_META_SERVICE}
        ${MMC_SRC_NET}
        ${MMC_SRC_LOG}
        ${MMC_SRC_NET_ACC}
        ${MMC_SRC_PROTO}
        ${MMC_SRC_UNDER_API_MF_SMEM}
        ${MMC_SRC_UNDER_API_UBS_IO}
        mmc.cpp
        mmc_client.cpp
        mmcache_store.cpp
        mmc_service.cpp)

## build the static and shared library
add_library(mmc_objects OBJECT ${PLATFORM_SRC})
target_link_libraries(mmc_objects PUBLIC smem)
target_compile_options(mmc_objects PRIVATE -fPIC -Wno-float-equal)

add_library(mmc_static STATIC $<TARGET_OBJECTS:mmc_objects>)
set_target_properties(mmc_static PROPERTIES OUTPUT_NAME "mf_memcache")
target_link_libraries(mmc_static PUBLIC pthread acc_tcp_net_static)
target_link_directories(mmc_static PUBLIC ${PROJECT_3RDPARTY_BIN_DIR}/spdlog/lib)
target_link_directories(mmc_static PUBLIC ${PROJECT_3RDPARTY_BIN_DIR}/spdlog/lib64)
if (BUILD_PYTHON STREQUAL "ON")
    target_link_libraries(mmc_static PRIVATE pybind11::headers)
endif ()
if (x${CMAKE_BUILD_TYPE} STREQUAL "xDEBUG")
    target_link_libraries(mmc_static PUBLIC pthread libspdlogd.a)
else (
        target_link_libraries (mmc_static PUBLIC pthread libspdlog.a)
)
endif ()

add_library(mmc_shared SHARED $<TARGET_OBJECTS:mmc_objects>)
set_target_properties(mmc_shared PROPERTIES OUTPUT_NAME "mf_memcache")
target_link_libraries(mmc_shared PUBLIC smem_shared pthread acc_tcp_net_static)
target_link_directories(mmc_shared PUBLIC ${PROJECT_3RDPARTY_BIN_DIR}/spdlog/lib)
target_link_directories(mmc_shared PUBLIC ${PROJECT_3RDPARTY_BIN_DIR}/spdlog/lib64)
if (x${CMAKE_BUILD_TYPE} STREQUAL "xDEBUG")
    target_link_libraries(mmc_shared PUBLIC pthread libspdlogd.a)
else (
        target_link_libraries (mmc_shared PUBLIC pthread libspdlog.a)
)
endif ()

if (BUILD_PYTHON STREQUAL "ON")
    add_subdirectory(python_wrapper)
endif ()
add_subdirectory(daemon)

#install
file(GLOB HEADER_FILES ../include/*.h)
file(GLOB CPP_HEADER_FILES ../include/cpp/*.h)

#install head files
install(FILES ${HEADER_FILES} DESTINATION ${TARGET_INSTALL_DIR}/memcache/include)
install(FILES ${CPP_HEADER_FILES} DESTINATION ${TARGET_INSTALL_DIR}/memcache/include/cpp)

# install library
install(TARGETS mmc_shared
        LIBRARY DESTINATION ${TARGET_INSTALL_DIR}/memcache/lib64
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE
)
