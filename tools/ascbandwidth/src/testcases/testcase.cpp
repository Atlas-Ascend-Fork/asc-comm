/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "testcase.h"
#include <algorithm>
namespace abw {
std::vector<std::string> expandPrefixes(const std::vector<std::string>& prefixes)
{
    auto cases = registeredCases();
    std::vector<std::string> keys;
    for (const auto& prefix : prefixes) {
        bool found = false;
        for (const auto& c : cases)
            if (c.key.rfind(prefix, 0) == 0) {
                keys.push_back(c.key);
                found = true;
            }
        if (!found)
            throw std::invalid_argument("Unknown testcase prefix: " + prefix);
    }
    return keys;
}
Cases selectCases(const Options& o)
{
    const auto all = registeredCases();
    Cases out;
    for (const auto& token : o.tests) {
        bool found = false;
        for (auto c : all) {
            bool exact = c.key == token;
            if (!exact && token != "all" && token != c.group)
                continue;
            found = true;
            auto old = std::find_if(out.begin(), out.end(), [&](const auto& x) { return x.key == c.key; });
            if (old != out.end()) {
                old->explicitSelection |= exact && !o.prefixSelection;
                continue;
            }
            c.explicitSelection = exact && !o.prefixSelection;
            out.push_back(c);
        }
        if (!found)
            throw std::invalid_argument("Unknown testcase: " + token);
    }
    return out;
}
} // namespace abw
