/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#pragma once
#include "testcase.h"
#include "result.h"
#include <ostream>
namespace abw {
std::string quote(const std::string& text);
std::string edgeLabel(const Plan& p, const Edge& e);
std::string describe(const Plan& p);
void printCases(std::ostream& out, const Cases& tests, bool json);
std::string resultWarning(const Plan& p);
void printResult(std::ostream& out, const Result& r);
void printMatrices(
    std::ostream& out, const std::vector<Result>& results, const std::vector<int>& devices, size_t begin = 0);
void writeJson(std::ostream& out, const std::vector<Result>& results, bool planOnly);
void writeCsv(std::ostream& out, const std::vector<Result>& results);
} // namespace abw
