/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "native_profile.h"

#include <cerrno>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

#include "alltoallv_write.h"

namespace asccomm_api_bench {
namespace {

void Check(int code, const char* api)
{
    if (code != ACL_SUCCESS)
        throw std::runtime_error(std::string(api) + " failed, ret=" + std::to_string(code));
}

std::string Quote(const std::string& value)
{
    std::ostringstream result;
    result << '"';
    for (unsigned char c : value) {
        if (c == '"' || c == '\\')
            result << '\\' << c;
        else if (c < 32)
            result << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<unsigned>(c) << std::dec;
        else
            result << c;
    }
    result << '"';
    return result.str();
}

void EmptyDirectory(const std::string& path)
{
    if (path.empty() || (mkdir(path.c_str(), 0750) != 0 && errno != EEXIST))
        throw std::runtime_error("cannot create profiling directory: " + path);
    DIR* directory = opendir(path.c_str());
    if (directory == nullptr)
        throw std::runtime_error("cannot open profiling directory: " + path);
    bool empty = true;
    while (const auto item = readdir(directory)) {
        const std::string name(item->d_name);
        if (name != "." && name != "..")
            empty = false;
    }
    closedir(directory);
    if (!empty)
        throw std::runtime_error("profiling directory must be empty for this rank/run: " + path);
}

void Shape(std::ostream& output, const CaseShape& shape)
{
    output << "{\"requested_bytes\":" << shape.requested_bytes << ",\"input_count\":" << shape.input_count
           << ",\"output_count\":" << shape.output_count << ",\"input_bytes\":" << shape.input_bytes
           << ",\"output_bytes\":" << shape.output_bytes << ",\"bandwidth_bytes\":" << shape.bandwidth_bytes
           << ",\"per_rank_count\":" << shape.per_rank_count << ",\"per_peer_count\":" << shape.per_peer_count << '}';
}

template <typename T>
void Numbers(std::ostream& output, const std::vector<T>& values)
{
    output << '[';
    for (size_t index = 0; index < values.size(); ++index) {
        if (index != 0)
            output << ',';
        output << values[index];
    }
    output << ']';
}
} // namespace

NativeProfilingSession::NativeProfilingSession(
    const std::string& directory, uint32_t device, const Options& options, uint32_t rank, const std::string& run_id,
    const std::string& job_id, const std::string& measurement_mode, bool per_entry)
    : directory_(directory),
      run_id_(run_id),
      job_id_(job_id),
      measurement_mode_(measurement_mode),
      options_(options),
      rank_(rank),
      device_(device),
      per_entry_(per_entry)
{
    if ((measurement_mode_ != "full" && measurement_mode_ != "comm_only") ||
        (measurement_mode_ == "comm_only" && options.engine != Engine::AicpuTs))
        throw std::invalid_argument("profiling measurement mode must be full, or comm_only with AICPU");
    if (per_entry_ && options.engine == Engine::AicpuTs)
        throw std::invalid_argument("per-entry collectors require the CCU engine");
    EmptyDirectory(directory_);
    const char* soc = aclrtGetSocName();
    if (soc != nullptr)
        soc_name_ = soc;
    std::string normalized = soc_name_;
    for (char& c : normalized)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (options.engine != Engine::AicpuTs && normalized.find("ascend950") != 0 && normalized.find("ascend960") != 0)
        throw std::runtime_error(
            "CCU Wait cycle conversion requires the installed Ascend950/Ascend960 package and device");
    if (per_entry_)
        return;
    try {
        Check(hccl_api_test::StartProfiling(static_cast<int>(device_), profile_, directory_), "legacy StartProfiling");
    } catch (...) {
        Release();
        throw;
    }
}

int NativeProfilingSession::Release() noexcept { return hccl_api_test::StopProfiling(profile_); }

NativeProfilingSession::~NativeProfilingSession() { Release(); }

void NativeProfilingSession::BeginEntry(uint64_t entry_id, uint32_t batch)
{
    if (!per_entry_)
        return;
    if (finished_ || profile_.initialized || profile_.started)
        throw std::runtime_error("previous CCU entry collector has not stopped");
    active_entry_id_ = entry_id;
    active_batch_ = batch;
    active_collector_root_ = "entry_" + std::to_string(entry_id) + "_batch_" + std::to_string(batch);
    const std::string path = directory_ + '/' + active_collector_root_;
    EmptyDirectory(path);
    try {
        Check(hccl_api_test::StartProfiling(static_cast<int>(device_), profile_, path), "legacy StartProfiling(entry)");
    } catch (...) {
        Release();
        throw;
    }
}

void NativeProfilingSession::DrainAndStop()
{
    if (!profile_.initialized)
        return;
    // Complete attached server streams before stopping and flushing this collector.
    const auto drain_started = std::chrono::steady_clock::now();
    if (profile_.started)
        Check(aclrtSynchronizeDevice(), "aclrtSynchronizeDevice(profiling)");
    const auto stop_started = std::chrono::steady_clock::now();
    Check(Release(), "profiling stop/finalize");
    drain_seconds_ += std::chrono::duration<double>(stop_started - drain_started).count();
    stop_seconds_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - stop_started).count();
}

void NativeProfilingSession::Record(
    const TestResult& result, const NativeDeviceResult& measured, uint32_t warmup, uint32_t iterations)
{
    if (!profile_.started || finished_ || !measured.validated || iterations == 0 ||
        measured.iteration_samples.size() != static_cast<uint64_t>(warmup) + iterations)
        throw std::runtime_error("profiling submission coverage differs from the validated execution");
    if (per_entry_ && (result.entry.id != active_entry_id_ || result.batch != active_batch_))
        throw std::runtime_error("CCU collector belongs to another entry/batch");
    if (measured.warmup_min_wall_ms != 0 &&
        (!std::isfinite(measured.warmup_elapsed_ms) || measured.warmup_elapsed_ms < measured.warmup_min_wall_ms))
        throw std::runtime_error("CCU profiling startup warmup did not reach its wall-clock lower bound");
    if (measured.startup_warmup_exempt && (options_.engine == Engine::AicpuTs || measured.warmup_min_wall_ms != 0))
        throw std::runtime_error("startup warmup exemption must be a CCU run without a wall-clock floor");
    uint32_t measured_count = 0, warmup_count = 0;
    for (const auto& sample : measured.iteration_samples) {
        const uint32_t expected = sample.measured ? ++measured_count : warmup_count++;
        if (sample.iteration != expected ||
            (sample.measured && (!std::isfinite(sample.event_us) || sample.event_us <= 0)))
            throw std::runtime_error("profiling submission iteration or Event measurement is invalid");
    }
    if (measured_count != iterations || warmup_count != warmup)
        throw std::runtime_error("profiling submission warmup/measured counts are incomplete");
    Entry entry;
    entry.result = result;
    entry.measured = measured;
    entry.warmup = warmup;
    entry.iterations = iterations;
    entry.collector_root = active_collector_root_;
    if (per_entry_)
        DrainAndStop();
    entries_.push_back(std::move(entry));
}

void NativeProfilingSession::Finish()
{
    if (finished_)
        return;
    DrainAndStop();
    const std::string temporary = directory_ + "/native_capture.json.tmp";
    std::ofstream output(temporary.c_str(), std::ios::out | std::ios::trunc);
    output.imbue(std::locale::classic());
    output << std::setprecision(17) << "{\"schema_version\":" << (per_entry_ ? 2 : 1)
           << ",\"collection_scope\":" << Quote(per_entry_ ? "entry" : "run")
           << ",\"kind\":\"native_profile_capture\",\"run_id\":" << Quote(run_id_) << ",\"job_id\":" << Quote(job_id_)
           << ",\"global_rank\":" << rank_ << ",\"world_size\":" << options_.ranks << ",\"backend_pid\":" << getpid()
           << ",\"logical_device\":" << device_ << ",\"engine\":" << Quote(EngineName(options_.engine))
           << ",\"sync_mode\":" << Quote(options_.sync_mode) << ",\"measurement_mode\":" << Quote(measurement_mode_)
           << ",\"soc_name\":"
           << Quote(soc_name_)
           // Ascend950 GetSystemCycle uses the 1 GHz SYS_CNT clock. The
           // constructor rejects other CCU SoCs rather than applying this scale.
           << ",\"cycles_per_us\":" << (options_.engine == Engine::AicpuTs ? 0 : 1000)
           << ",\"host_phase_timings\":{\"initialization_seconds\":" << initialization_seconds_
           << ",\"device_drain_seconds\":" << drain_seconds_ << ",\"profiling_stop_seconds\":" << stop_seconds_
           << "},\"entries\":[";
    for (size_t index = 0; index < entries_.size(); ++index) {
        const auto& entry = entries_[index];
        if (index != 0)
            output << ',';
        output << "{\"entry_id\":" << entry.result.entry.id << ",\"batch\":" << entry.result.batch
               << ",\"requested_bytes\":" << entry.result.entry.requested_bytes << ",\"shape\":";
        Shape(output, entry.result.shape);
        if (per_entry_)
            output << ",\"collector_root\":" << Quote(entry.collector_root);
        output << ",\"iterations\":" << entry.iterations << ",\"warmup\":" << entry.warmup
               << ",\"warmup_min_wall_ms\":" << entry.measured.warmup_min_wall_ms
               << ",\"startup_warmup_exempt\":" << (entry.measured.startup_warmup_exempt ? "true" : "false")
               << ",\"warmup_elapsed_ms\":" << entry.measured.warmup_elapsed_ms
               << ",\"host_phase_timings\":{\"execution_total_seconds\":" << entry.measured.execution_elapsed_ms / 1000
               << ",\"warmup_seconds\":" << entry.measured.warmup_elapsed_ms / 1000
               << ",\"measurement_seconds\":" << entry.measured.measurement_elapsed_ms / 1000
               << ",\"validation_and_statistics_seconds\":" << entry.measured.validation_elapsed_ms / 1000 << '}';
        if (entry.measured.bench_statistics_present) {
            const auto& statistics = entry.measured.bench_statistics;
            output << ",\"bench_statistics\":{\"policy\":\"median_5x_min5_v1\",\"wait_based\":"
                   << (statistics.wait_based ? "true" : "false")
                   << ",\"sample_count\":" << statistics.communication.sample_count
                   << ",\"raw_mean_us\":" << statistics.communication.raw_mean
                   << ",\"inlier_mean_us\":" << statistics.communication.mean
                   << ",\"median_us\":" << statistics.communication.median
                   << ",\"event_mean_us\":" << statistics.event_mean
                   << ",\"framework_mean_us\":" << statistics.framework_mean
                   << ",\"bandwidth_gbps\":" << statistics.bandwidth_gbps << ",\"retained_indices\":";
            Numbers(output, statistics.communication.retained_indices);
            output << '}';
        }
        if (options_.op == Op::AllToAllVWrite) {
            const auto plan = MakeAllToAllVWritePlan(
                options_, entry.result.entry.requested_bytes, rank_, entry.measured.window_capacity_bytes);
            output << ",\"write_plan\":{\"global_rank\":" << rank_ << ",\"send_offsets_bytes\":";
            Numbers(output, plan.send_offsets_bytes);
            output << ",\"send_sizes_bytes\":";
            Numbers(output, plan.send_sizes_bytes);
            output << ",\"remote_window_offset_bytes\":" << plan.remote_window_offset_bytes
                   << ",\"local_data_size_bytes\":" << plan.local_data_size_bytes
                   << ",\"window_bytes\":" << plan.window_bytes << '}';
        }
        output << ",\"submissions\":[";
        for (size_t item = 0; item < entry.measured.iteration_samples.size(); ++item) {
            const auto& sample = entry.measured.iteration_samples[item];
            if (item != 0)
                output << ',';
            output << "{\"phase\":" << Quote(sample.measured ? "measured" : "warmup")
                   << ",\"iteration\":" << sample.iteration << ",\"stream_id\":" << sample.stream_id
                   << ",\"task_id\":" << sample.task_id;
            if (sample.measured)
                output << ",\"acl_event_us\":" << sample.event_us;
            output << ",\"wait_report_present\":" << (sample.wait_report_present ? "true" : "false");
            if (sample.wait_report_present)
                output << ",\"wait_duration_ns\":" << sample.wait_duration_ns;
            output << '}';
        }
        output << "]}";
    }
    output << "]}\n";
    output.close();
    if (!output || std::rename(temporary.c_str(), (directory_ + "/native_capture.json").c_str()) != 0)
        throw std::runtime_error("cannot publish profiling submission manifest: " + directory_);
    finished_ = true;
}

} // namespace asccomm_api_bench
