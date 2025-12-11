/*
* Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
* This file is a part of the CANN Open Software.
* Licensed under CANN Open Software License Agreement Version 1.0 (the "License").
* Please refer to the License for details. You may not use this file except in compliance with the License.
* THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
* INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
* See LICENSE in the root of the software repository for the full text of the License.
*/
#ifdef USE_CUDA
#include "dl_cuda_api.h"
#include <dlfcn.h>

bool CudaApi::gLoaded = false;
std::mutex CudaApi::gMutex;
void *CudaApi::rtHandle = nullptr;

cudaSetDeviceFunc CudaApi::pCudaSetDevice = nullptr;
cudaGetDeviceFunc CudaApi::pCudaGetDevice = nullptr;
cudaMallocFunc CudaApi::pCudaMalloc = nullptr;
cudaFreeFunc CudaApi::pCudaFree = nullptr;
cudaMallocHostFunc CudaApi::pCudaMallocHost = nullptr;
cudaFreeHostFunc CudaApi::pCudaFreeHost = nullptr;
cudaMemcpyFunc CudaApi::pCudaMemcpy = nullptr;
cudaMemsetFunc CudaApi::pCudaMemset = nullptr;

#ifndef USE_CUDA
Result CudaApi::LoadLibrary(const std::string &libDirPath)
{
   return BM_OK;
}
#else
Result CudaApi::LoadLibrary(const std::string &libDirPath)
{
   std::lock_guard<std::mutex> guard(gMutex);
   if (gLoaded) {
       return BM_OK;
   }

   std::string realPath;
   auto result = Func::LibraryRealPath(libDirPath, std::string("libcudart.so"), realPath);
   if (result != BM_OK) {
       BM_LOG_ERROR(libDirPath << " get lib path failed, ret:" << result);
       return result;
   }

   rtHandle = dlopen(realPath.c_str(), RTLD_NOW);
   if (rtHandle == nullptr) {
       BM_LOG_ERROR("Failed to open library [" << realPath << "], error: " << dlerror());
       return BM_DL_FUNCTION_FAILED;
   }

   DL_LOAD_SYM(pCudaSetDevice, cudaSetDeviceFunc, rtHandle, "cudaSetDevice");
   DL_LOAD_SYM(pCudaGetDevice, cudaGetDeviceFunc, rtHandle, "cudaGetDevice");

   DL_LOAD_SYM(pCudaMalloc, cudaMallocFunc, rtHandle, "cudaMalloc");
   DL_LOAD_SYM(pCudaFree, cudaFreeFunc, rtHandle, "cudaFree");
   DL_LOAD_SYM(pCudaMallocHost, cudaMallocHostFunc, rtHandle, "cudaMallocHost");
   DL_LOAD_SYM(pCudaFreeHost, cudaFreeHostFunc, rtHandle, "cudaFreeHost");

   DL_LOAD_SYM(pCudaMemcpy, cudaMemcpyFunc, rtHandle, "cudaMemcpy");
   DL_LOAD_SYM(pCudaMemset, cudaMemsetFunc, rtHandle, "cudaMemset");

   gLoaded = true;
   return BM_OK;
}
#endif

void CudaApi::CleanupLibrary()
{
   std::lock_guard<std::mutex> guard(gMutex);
   if (!gLoaded) {
       return;
   }

   // Reset function pointers
   pCudaSetDevice = nullptr;
   pCudaGetDevice = nullptr;

   pCudaMalloc = nullptr;
   pCudaFree = nullptr;
   pCudaMallocHost = nullptr;
   pCudaFreeHost = nullptr;

   pCudaMemcpy = nullptr;
   pCudaMemset = nullptr;

   if (rtHandle != nullptr) {
       dlclose(rtHandle);
       rtHandle = nullptr;
   }
   gLoaded = false;
}
#endif