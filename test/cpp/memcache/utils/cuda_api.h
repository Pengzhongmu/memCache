#ifndef MEMCACHE_CUDA_API_H
#define MEMCACHE_CUDA_API_H

#include "hybm_common_include.h"
#ifdef USE_CUDA
#include <cuda_runtime.h>
#endif

using namespace ock::mf;

#ifdef USE_CUDA
using cudaSetDeviceFunc = cudaError_t (*)(int device);
using cudaGetDeviceFunc = cudaError_t (*)(int *device);

using cudaMallocFunc = cudaError_t (*)(void **devPtr, size_t size);
using cudaFreeFunc = cudaError_t (*)(void *devPtr);
using cudaMallocHostFunc = cudaError_t (*)(void **pHost, size_t size);
using cudaFreeHostFunc = cudaError_t (*)(void *pHost);

using cudaMemcpyFunc = cudaError_t (*)(void *dst, const void *src, size_t count, int kind);
using cudaMemsetFunc = cudaError_t (*)(void *devPtr, int value, size_t count);
#endif

class CudaApi {
public:
    static Result LoadLibrary(const std::string &libDirPath);
    static void CleanupLibrary();

    static inline Result CudaSetDevice(int deviceId, bool force = false)
    {
#ifndef USE_CUDA
        return BM_OK;
#else
        if (pCudaSetDevice == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        if (force) {
            return static_cast<Result>(pCudaSetDevice(deviceId));
        }
        int nowDeviceId = -1;
        if (CudaGetDevice(&nowDeviceId) == BM_OK && nowDeviceId == deviceId) {
            return BM_OK;
        } else {
            return static_cast<Result>(pCudaSetDevice(deviceId));
        }
#endif
    }

    static inline Result CudaGetDevice(int *deviceId)
    {
#ifndef USE_CUDA
        return BM_OK;
#else
        if (pCudaGetDevice == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaGetDevice(deviceId));
#endif
    }

    static inline Result CudaMalloc(void **ptr, size_t size)
    {
#ifndef USE_CUDA
        return BM_OK;
#else
        if (pCudaMalloc == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaMalloc(ptr, size));
#endif
    }

    static inline Result CudaFree(void *ptr)
    {
#ifndef USE_CUDA
        return BM_OK;
#else
        if (pCudaFree == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaFree(ptr));
#endif
    }

    static inline Result CudaMallocHost(void **ptr, size_t size)
    {
#ifndef USE_CUDA
        return BM_OK;
#else
        if (pCudaMallocHost == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaMallocHost(ptr, size));
#endif
    }

    static inline Result CudaFreeHost(void *ptr)
    {
#ifndef USE_CUDA
        return BM_OK;
#else
        if (pCudaFreeHost == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaFreeHost(ptr));
#endif
    }

    static inline Result CudaMemcpy(void *dst, const void *src, size_t count, int kind)
    {
#ifndef USE_CUDA
        if (kind != 0) {
            return BM_INVALID_PARAM;
        }
        std::memcpy(dst, src, count);
        return BM_OK;
#else
        if (pCudaMemcpy == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaMemcpy(dst, src, count, kind));
#endif
    }

    static inline Result CudaMemset(void *devPtr, int value, size_t count)
    {
#ifndef USE_CUDA
        return BM_ERROR;
#else
        if (pCudaMemset == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaMemset(devPtr, value, count));
#endif
    }

private:
    static std::mutex gMutex;
    static bool gLoaded;
    static void *rtHandle;
    static const char *gCudaRuntimeLibName;
#ifdef USE_CUDA
    // 设备管理
    static cudaSetDeviceFunc pCudaSetDevice;
    static cudaGetDeviceFunc pCudaGetDevice;

    // 内存管理
    static cudaMallocFunc pCudaMalloc;
    static cudaFreeFunc pCudaFree;
    static cudaMallocHostFunc pCudaMallocHost;
    static cudaFreeHostFunc pCudaFreeHost;

    // 内存拷贝
    static cudaMemcpyFunc pCudaMemcpy;
    static cudaMemsetFunc pCudaMemset;
#endif
};

#endif //MEMCACHE_CUDA_API_H
