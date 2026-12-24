/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/* !
 * \file data_utils.h
 * \brief Utility functions for reading and writing binary files
 * 参考：asc-devkit/examples/01_simd_cpp_api/05_best_practices/01_matrix_compute/
 *       matmul_basic_api_high_performance/data_utils.h
 */

#ifndef DATA_UTILS_H
#define DATA_UTILS_H

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#define ERROR_LOG(fmt, args...) fprintf(stdout, "[ERROR]  " fmt "\n", ##args)

// 整文件写入
bool WriteFile(const std::string& filePath, const void* buffer, size_t size)
{
    if (buffer == nullptr) {
        ERROR_LOG("Write file failed. buffer is nullptr");
        return false;
    }

    int fd = open(filePath.c_str(), O_RDWR | O_CREAT | O_TRUNC, S_IRUSR | S_IWRITE);
    if (fd < 0) {
        ERROR_LOG("Open file failed. path = %s", filePath.c_str());
        return false;
    }

    size_t writeSize = static_cast<size_t>(write(fd, buffer, size));
    (void)close(fd);
    if (writeSize != size) {
        ERROR_LOG("Write file Failed.");
        return false;
    }

    return true;
}

// 按行切片读取（本样例专用）：只读每行 [colStart, colStart+colCount) 个元素
// path       : 二进制文件路径（行主序，元素为 uint16_t/fp16）
// out        : 输出缓冲，长度 = rows * colCount
// rows       : 行数（A 为 M，B^T 为 N）
// rowStride  : 每行元素数（全矩阵行步长，A 为 K，B^T 为 K）
// colStart   : 列起始（K 轴分片起始 = rankId * KLocal）
// colCount   : 每行读取的元素数（KLocal）
bool ReadSlice(
    const char* path, std::vector<uint16_t>& out, uint32_t rows, uint32_t rowStride, uint32_t colStart,
    uint32_t colCount)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        ERROR_LOG("Open file failed. path = %s", path);
        return false;
    }
    for (uint32_t r = 0; r < rows; ++r) {
        const std::streamoff off =
            (static_cast<uint64_t>(r) * rowStride + colStart) * static_cast<std::streamoff>(sizeof(uint16_t));
        f.seekg(off, std::ios::beg);
        f.read(
            reinterpret_cast<char*>(out.data() + static_cast<uint64_t>(r) * colCount),
            static_cast<std::streamsize>(colCount * sizeof(uint16_t)));
        if (!f) {
            ERROR_LOG("ReadSlice failed. path = %s, row = %u", path, r);
            return false;
        }
    }
    return true;
}

#endif // DATA_UTILS_H
