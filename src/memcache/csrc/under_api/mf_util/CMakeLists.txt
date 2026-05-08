# ptracer 源码 vendor 自 mf；通过 OBJECT 库并入 mf_memcache（mmc_static/mmc_shared），供 g_tracer / ptracer_init 等符号。
add_library(mmc_ptracer_object OBJECT
        ptracer/ptracer.cpp
        ptracer/tracers/ptracer_default.cpp)
target_include_directories(mmc_ptracer_object PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/ptracer/tracers)
target_compile_options(mmc_ptracer_object PRIVATE -fPIC -Wno-error)
