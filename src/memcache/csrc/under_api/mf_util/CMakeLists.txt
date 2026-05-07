# ptracer 源码 vendor 自 mf，用于 mmc_meta_service 静态嵌入 g_tracer 等符号。
add_library(mmc_ptracer_object OBJECT
        ptracer/ptracer.cpp
        ptracer/tracers/ptracer_default.cpp)
target_include_directories(mmc_ptracer_object PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/ptracer/tracers)
target_compile_options(mmc_ptracer_object PRIVATE -fPIC -Wno-error)
