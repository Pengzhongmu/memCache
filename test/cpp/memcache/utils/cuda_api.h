#ifndef MEMCACHE_CUDA_API_H
#define MEMCACHE_CUDA_API_H

#include "hybm_common_include.h"

using namespace ock::mf;

using cudaSetDeviceFunc = int (*)(int device);
using cudaGetDeviceFunc = int (*)(int *device);

using cudaMallocFunc = int (*)(void **devPtr, size_t size);
using cudaFreeFunc = int (*)(void *devPtr);
using cudaMallocHostFunc = int (*)(void **pHost, size_t size);
using cudaFreeHostFunc = int (*)(void *pHost);

using cudaMemcpyFunc = int (*)(void *dst, const void *src, size_t count, int kind);
using cudaMemsetFunc = int (*)(void *devPtr, int value, size_t count);

class CudaApi {
public:
    static Result LoadLibrary(const std::string &libDirPath);
    static void CleanupLibrary();

    static inline Result CudaSetDevice(int deviceId, bool force = false)
    {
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
    }

    static inline Result CudaGetDevice(int *deviceId)
    {
        if (pCudaGetDevice == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaGetDevice(deviceId));
    }

    static inline Result CudaMalloc(void **ptr, size_t size)
    {
        if (pCudaMalloc == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaMalloc(ptr, size));
    }

    static inline Result CudaFree(void *ptr)
    {
        if (pCudaFree == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaFree(ptr));
    }

    static inline Result CudaMallocHost(void **ptr, size_t size)
    {
        if (pCudaMallocHost == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaMallocHost(ptr, size));
    }

    static inline Result CudaFreeHost(void *ptr)
    {
        if (pCudaFreeHost == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaFreeHost(ptr));
    }

    static inline Result CudaMemcpy(void *dst, const void *src, size_t count, int kind)
    {
        if (pCudaMemcpy == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaMemcpy(dst, src, count, kind));
    }

    static inline Result CudaMemset(void *devPtr, int value, size_t count)
    {
        if (pCudaMemset == nullptr) {
            return BM_UNDER_API_UNLOAD;
        }
        return static_cast<Result>(pCudaMemset(devPtr, value, count));
    }

private:
    static std::mutex gMutex;
    static bool gLoaded;
    static void *rtHandle;
    static const char *gCudaRuntimeLibName;

    static cudaSetDeviceFunc pCudaSetDevice;
    static cudaGetDeviceFunc pCudaGetDevice;

    static cudaMallocFunc pCudaMalloc;
    static cudaFreeFunc pCudaFree;
    static cudaMallocHostFunc pCudaMallocHost;
    static cudaFreeHostFunc pCudaFreeHost;

    static cudaMemcpyFunc pCudaMemcpy;
    static cudaMemsetFunc pCudaMemset;
};

#endif //MEMCACHE_CUDA_API_H
