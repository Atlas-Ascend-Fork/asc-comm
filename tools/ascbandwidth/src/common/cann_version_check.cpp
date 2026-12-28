/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "cann_version_check.h"
#include "ascbandwidth_version.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <link.h>
#include <ostream>
#include <string>

namespace abw {
namespace {
namespace fs = std::filesystem;
struct Library {
    const char* name;
    const char* component;
    const char* buildCommit;
    const char* path = nullptr;
};

int locate(dl_phdr_info* entry, size_t, void* user)
{
    auto& lib = *static_cast<Library*>(user);
    if (!entry->dlpi_name || !*entry->dlpi_name)
        return 0;
    const char* slash = std::strrchr(entry->dlpi_name, '/');
    const char* base = slash ? slash + 1 : entry->dlpi_name;
    const auto n = std::strlen(lib.name);
    if (std::strncmp(base, lib.name, n) != 0 || (base[n] && base[n] != '.'))
        return 0;
    lib.path = entry->dlpi_name;
    return 1;
}

std::string packageCommit(const fs::path& library, const char* component)
{
    // Toolkit layouts are <root>/lib64 or <root>/<arch>-linux/lib64.
    // Do not use ASCEND_HOME_PATH as evidence of which library was loaded.
    const auto prefix = library.parent_path().parent_path();
    for (const auto& root : {prefix, prefix.parent_path()}) {
        std::ifstream file(root / "share" / "info" / component / "version.info");
        for (std::string line; std::getline(file, line);) {
            if (line.rfind("commit_id=", 0) != 0)
                continue;
            auto id = line.substr(10);
            if (!id.empty() && id.back() == '\r')
                id.pop_back();
            if (id.size() == 40 && id.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
                return id;
            return {};
        }
    }
    return {};
}
} // namespace

void printCannLibraries(std::ostream& out)
{
    Library libraries[] = {
        {"libascendcl.so", "runtime", ABW_RUNTIME_COMMIT},    {"libacl_rt.so", "runtime", ABW_RUNTIME_COMMIT},
        {"libhcomm.so", "hcomm", ABW_HCOMM_COMMIT},           {"libhccl.so", "hccl", ABW_HCCL_COMMIT},
#ifdef ABW_ENABLE_CCU
        {"libasccomm_ccu.so", "runtime", ABW_RUNTIME_COMMIT},
#endif
    };
    out << "Host libraries (adjacent Toolkit metadata, no ABI or device validation):\n";
    size_t matched = 0, different = 0, unknown = 0;
    for (auto& lib : libraries) {
        dl_iterate_phdr(locate, &lib);
        std::error_code ec;
        const auto path = lib.path ? fs::canonical(lib.path, ec) : fs::path{};
        const auto commit = ec || path.empty() ? std::string{} : packageCommit(path, lib.component);
        const char* status;
        if (commit.empty() || !*lib.buildCommit) {
            status = "UNKNOWN";
            ++unknown;
        } else if (commit == lib.buildCommit) {
            status = "MATCH";
            ++matched;
        } else {
            status = "DIFFERENT";
            ++different;
        }
        out << "  " << status << " " << lib.name << " " << lib.component << "@"
            << (commit.empty() ? "unknown" : commit.substr(0, 12)) << " "
            << (lib.path ? (ec ? lib.path : path.string()) : "not loaded") << '\n';
    }
    const auto result = different ? "MISMATCH" : unknown ? "UNKNOWN" : "PASS";
    out << "\nDoctor result: [" << result << "] Host library metadata: " << matched << "/"
        << (matched + different + unknown) << " matched, " << different << " different, " << unknown << " unknown"
        << " (ABI, NPU and links not tested)\n";
}
} // namespace abw
