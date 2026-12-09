/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_SAMPLE_CLEANUP_H
#define CCU_SAMPLE_CLEANUP_H

#include <acl/acl.h>
#include <hccl/hccl.h>
#include <cstdio>
#include <vector>

// 样例资源统一回收：登记指向资源的变量，Release 时按固定顺序判空释放
class CcuSampleResources {
public:
    // 设置当前设备；成功后 Release 才会 ResetDevice
    int32_t SetDevice(int32_t device)
    {
        int32_t ret = aclrtSetDevice(device);
        if (ret == ACL_SUCCESS) {
            device_ = device;
            deviceSet_ = true;
        }
        return ret;
    }
    void AddStream(aclrtStream* stream) { streams_.push_back(stream); }
    void AddDeviceMem(void** mem) { deviceMems_.push_back(mem); }
    void AddHostMem(void** mem) { hostMems_.push_back(mem); }
    void SetComm(HcclComm* comm) { comm_ = comm; }

    // 释放全部已登记资源。runErr != 0 时保留 runErr，否则返回首个清理错误
    int32_t Release(int32_t runErr)
    {
        int32_t firstErr = runErr;
        auto record = [&](int32_t err) {
            if (firstErr == 0) {
                firstErr = err;
            }
        };
        // 先销毁 Stream：接口会等待流上任务完成，之后释放 Device 内存才安全
        bool streamDestroyed = true;
        for (aclrtStream* stream : streams_) {
            if (*stream == nullptr) {
                continue;
            }
            int32_t err = aclrtDestroyStream(*stream);
            record(err);
            streamDestroyed = streamDestroyed && (err == ACL_SUCCESS);
            *stream = nullptr;
        }
        if (streamDestroyed) {
            for (void** mem : deviceMems_) {
                if (*mem != nullptr) {
                    record(aclrtFree(*mem));
                    *mem = nullptr;
                }
            }
        }
        for (void** mem : hostMems_) {
            if (*mem != nullptr) {
                record(aclrtFreeHost(*mem));
                *mem = nullptr;
            }
        }
        if (comm_ != nullptr && *comm_ != nullptr) {
            record(HcclCommDestroy(*comm_));
            *comm_ = nullptr;
        }
        if (deviceSet_) {
            record(aclrtResetDevice(device_));
            deviceSet_ = false;
        }
        return firstErr;
    }

private:
    std::vector<aclrtStream*> streams_;
    std::vector<void**> deviceMems_;
    std::vector<void**> hostMems_;
    HcclComm* comm_ = nullptr;
    int32_t device_ = 0;
    bool deviceSet_ = false;
};

// 与样例内 ACLCHECK 相同，仅失败时先释放资源再返回
#define ACLCHECK_CLEANUP(call, res)                                                            \
    do {                                                                                       \
        int32_t ret = (call);                                                                  \
        if (ret != ACL_SUCCESS) {                                                              \
            printf("acl interface return err %s:%d, retcode: %d \n", __FILE__, __LINE__, ret); \
            return (res).Release(ret);                                                         \
        }                                                                                      \
    } while (0)

// 与样例内 HCCLCHECK 相同（含 CCU 错误码归一化），仅失败时先释放资源再返回
#define HCCLCHECK_CLEANUP(call, res)                                                                               \
    do {                                                                                                           \
        auto ret = (call);                                                                                         \
        int32_t retCode = static_cast<int32_t>(ret);                                                               \
        HcclResult hcclRet = static_cast<HcclResult>(ret);                                                         \
        if (retCode >= static_cast<int32_t>(CCU_E_DRV_START) && retCode <= static_cast<int32_t>(CCU_E_RESERVED)) { \
            hcclRet = HCCL_E_INTERNAL;                                                                             \
        }                                                                                                          \
        if (hcclRet != HCCL_SUCCESS) {                                                                             \
            printf("hccl interface return err %s:%d, retcode: %d \n", __FILE__, __LINE__, retCode);                \
            return (res).Release(static_cast<int32_t>(hcclRet));                                                   \
        }                                                                                                          \
    } while (0)

#endif // CCU_SAMPLE_CLEANUP_H
