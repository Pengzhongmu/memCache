cmake_minimum_required(VERSION 3.10)

# 设置 C++ 标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 查找所有源文件
set(SOURCES
        main.cpp
        core/task_agent.cpp
        core/task_agent.cpp
        core/gen_perf.cpp
        core/task.cpp
        utils/cuda_api.cpp
)

set(TARGET_NAME mmc_agent)

# 创建可执行文件
add_executable(${TARGET_NAME} ${SOURCES})

# 添加头文件目录
target_include_directories(${TARGET_NAME} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/utils
        ${CMAKE_CURRENT_SOURCE_DIR}/core
        ${PROJECT_3RDPARTY_SRC_DIR}/cpp-httplib
        ${PROJECT_3RDPARTY_SRC_DIR}/nlohmann/json/single_include/)
target_link_libraries(${TARGET_NAME} PUBLIC mmc_shared)
# 查找 Python 开发库
find_package(Python3 REQUIRED COMPONENTS Development)
target_link_libraries(${TARGET_NAME} PUBLIC
        Python3::Python  # 添加 Python 库
        pthread
        dl
)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-msse4.2" COMPILER_SUPPORTS_SSE42)
    if(COMPILER_SUPPORTS_SSE42)
        target_compile_options(${TARGET_NAME} PRIVATE -msse4.2)
        message(STATUS "Enabled SSE4.2 for CRC32C in ${TARGET_NAME}")
    else()
        message(WARNING "SSE4.2 not available; CRC32C may fall back to software")
    endif()

elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    # Try common ARM CRC flags
    set(CRC_FLAGS "-march=armv8.1-a+crc" "-mcpu=cortex-a72+crc")
    include(CheckCXXCompilerFlag)
    foreach(FLAG ${CRC_FLAGS})
        unset(COMPILE_FLAG_OK CACHE)
        check_cxx_compiler_flag("${FLAG}" COMPILE_FLAG_OK)
        if(COMPILE_FLAG_OK)
            target_compile_options(${TARGET_NAME} PRIVATE ${FLAG})
            message(STATUS "Enabled ARM CRC32 with ${FLAG} for ${TARGET_NAME}")
            break()
        endif()
    endforeach()
endif()

# 如果你有头文件需要包含路径（可选）
target_include_directories(${TARGET_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# 设置目标属性
target_include_directories(${TARGET_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(${TARGET_NAME} PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/include)
target_include_directories(${TARGET_NAME} PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/include/cpp)
target_include_directories(${TARGET_NAME} PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/csrc)
target_include_directories(${TARGET_NAME} PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/csrc/common)
target_include_directories(${TARGET_NAME} PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/csrc/client)
target_include_directories(${TARGET_NAME} PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/csrc/log)

target_compile_options(${TARGET_NAME} PRIVATE -W)

install(TARGETS ${TARGET_NAME}
        RUNTIME DESTINATION ${TARGET_INSTALL_DIR}/memcache/bin
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)