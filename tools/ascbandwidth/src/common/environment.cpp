/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "result.h"
#include "ascbandwidth_version.h"
#include <cstdlib>
#include <sstream>
#include <sys/utsname.h>
namespace abw {
std::string features()
{
    std::string out = "plan";
    for (const auto& d : backends())
        if (d.compiled)
            out += "," + std::string(d.name);
    return out;
}

std::string environment()
{
    struct utsname u {};
    std::ostringstream s;
    if (uname(&u) == 0)
        s << u.sysname << " " << u.machine;
    s << "; CANN build=" << ABW_CANN_VERSION;
    // Never include credentials, addresses or opaque communication tokens.
    const char* visible = std::getenv("ASCEND_RT_VISIBLE_DEVICES");
    if (visible)
        s << "; logical visibility=" << visible;
    return s.str();
}
} // namespace abw
