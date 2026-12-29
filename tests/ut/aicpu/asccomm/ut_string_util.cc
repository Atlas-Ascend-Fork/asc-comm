/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <gtest/gtest.h>

#include <cstdio>
#include <string>

#include "string_util.h"

namespace {

TEST(StringUtilTest, FormatsShortString) { EXPECT_EQ(Asc::string_format("%s-%d", "value", 42), "value-42"); }

TEST(StringUtilTest, FormatsStringExactlyFillingStackBuffer)
{
    // 结果长度恰为 BUFSIZ - 1，覆盖旧实现中「actualSize + 1 > bufSize」为假的边界
    const std::string expected(BUFSIZ - 1, 'a');
    EXPECT_EQ(Asc::string_format("%s", expected.c_str()), expected);
}

TEST(StringUtilTest, FormatsStringLongerThanStackBuffer)
{
    // 旧实现在此场景下首次 snprintf_s 因截断返回 -1，直接返回空串
    const std::string expected(BUFSIZ + 1024, 'b');
    EXPECT_EQ(Asc::string_format("%s", expected.c_str()), expected);
}

} // namespace
