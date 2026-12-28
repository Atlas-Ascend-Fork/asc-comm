/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// Compile against the installed CANN CommMem definition, with no runtime calls or device I/O.
#include "channel.h"
#include <iostream>

int main()
{
    using abw::registeredAddress;
    unsigned char local[2]{};
    CommMem regions[] = {{COMM_MEM_TYPE_DEVICE, local, 1U << 20}, {COMM_MEM_TYPE_DEVICE, local + 1, 8192}};
    const char* tags[] = {"HcclBuffer", "user"};
    auto accepted = [&] {
        return registeredAddress(3, "user", 4096, 2, regions, tags) == reinterpret_cast<uint64_t>(local + 1);
    };
    auto rejected = [&](const CommMem* table, const char* const* names, uint32_t n, uint64_t size = 4096) {
        try {
            registeredAddress(3, "user", size, n, table, names);
            return false;
        } catch (const std::runtime_error& e) {
            // No addresses, registration tokens or user-supplied tags in diagnostics.
            std::string message(e.what());
            return message.find("rank 3") != std::string::npos && message.find("0x") == std::string::npos &&
                   message.find("user") == std::string::npos;
        }
    };
    if (!accepted() || !rejected(regions, tags, 1) || !rejected(regions, tags, 0) || !rejected(regions, nullptr, 2) ||
        !rejected(nullptr, tags, 2) || !rejected(regions, tags, 2, 8193))
        return 1;
    std::swap(regions[0], regions[1]);
    std::swap(tags[0], tags[1]);
    if (!accepted())
        return 2;
    tags[1] = nullptr;
    if (!accepted())
        return 3;
    tags[1] = "user";
    if (!rejected(regions, tags, 2))
        return 4;
    tags[1] = "";
    regions[0].type = COMM_MEM_TYPE_HOST;
    if (!rejected(regions, tags, 2))
        return 5;
    regions[0].type = COMM_MEM_TYPE_DEVICE;
    regions[0].addr = nullptr;
    if (!rejected(regions, tags, 2))
        return 6;
    regions[0].addr = reinterpret_cast<void*>(UINT64_MAX - 1024);
    if (!rejected(regions, tags, 2))
        return 7;
    std::cout << "Registered memory lookup and rejection paths passed with installed headers.\n";
    return 0;
}
