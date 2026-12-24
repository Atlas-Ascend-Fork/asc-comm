#!/usr/bin/python3
# coding=utf-8

# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------


import os
import sys
import numpy as np


def parse_shape():
    m = int(os.environ.get("MATMUL_MM", 4096))
    n = int(os.environ.get("MATMUL_NN", 8192))
    k = int(os.environ.get("MATMUL_KK", 16384))
    for arg in sys.argv[1:]:
        if arg.startswith("-M="):
            m = int(arg[3:])
        elif arg.startswith("-N="):
            n = int(arg[3:])
        elif arg.startswith("-K="):
            k = int(arg[3:])
        else:
            raise SystemExit(
                "Unknown argument: %s (supported: -M=<M> -K=<K> -N=<N>)" % arg
            )
    return m, n, k


def gen_golden_data():
    m, n, k = parse_shape()

    os.makedirs("input", exist_ok=True)
    os.makedirs("output", exist_ok=True)

    # A[M,K], B[K,N] 均取 [-10, 10] 之间的随机整数（fp16 可精确表示；乘积/累加在 fp32 内精确）
    x1_gm = np.random.randint(-10, 11, size=(m, k)).astype(np.float16)
    x2_gm = np.random.randint(-10, 11, size=(k, n)).astype(np.float16)

    # golden：fp32 矩阵乘得到参考结果 C[M,N]
    golden = np.matmul(x1_gm.astype(np.float32), x2_gm.astype(np.float32))

    x1_gm.tofile("./input/x1_gm.bin")
    # x2_gm transpose to match B matrix transpose（样例 matmul 为转置输入 B）
    x2_gm = x2_gm.transpose()
    x2_gm.tofile("./input/x2_gm.bin")
    golden.tofile("./output/golden.bin")


if __name__ == "__main__":
    gen_golden_data()
