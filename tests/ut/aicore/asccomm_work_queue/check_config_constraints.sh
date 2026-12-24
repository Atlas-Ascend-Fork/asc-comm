#!/usr/bin/env bash
# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------
# Run after loading CANN. Pass the package layout's include/comm_api/aicore directory.
set -eu
include_dir=${1:?expected the AICore include directory under test}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for api in write_nbi write_with_notify_nbi write_value_nbi; do
    inline=0
    types=''
    args='peer, dst, src, 8U'
    case "$api" in
        write_with_notify_nbi) args="$args, dst, 1U" ;;
        write_value_nbi) inline=1; types='uint64_t, '; args='peer, dst, 1U' ;;
    esac
    for check in valid cqe layout deferred channel; do
        cqe=1
        layout=$inline
        commit=true
        config_type=wqe_config
        poll_field=", 0"
        case "$check" in
            cqe) cqe=0; diagnostic='requires cqe=1' ;;
            layout) layout=$((1-inline)); diagnostic='require inline_en=' ;;
            deferred) commit=false; poll_field=", 1"; diagnostic='auto_poll_cq requires do_commit=true' ;;
            channel) config_type=wqe_entry; poll_field=''; diagnostic='auto_poll_cq' ;;
        esac
        cat > "$work/probe.asc" <<EOF
#include "kernel_operator.h"
#include "asccomm_work_queue/asccomm_work_queue.h"
constexpr asc::$config_type cfg = {5, 1, 0, $cqe, $layout$poll_field};
__aicore__ inline int probe(asc::asccomm_work_queue<>& q, const asc::asccomm_work_queue<>::peer_info& peer,
                            GM_ADDR dst, GM_ADDR src) {
    return q.$api<${types}$commit, cfg>($args);
}
EOF
        if "${BISHENG:-bisheng}" -std=c++17 --npu-arch=dav-3510 -iquote "$include_dir" -I"$include_dir" --asc-aicore-lang -c "$work/probe.asc" -o "$work/probe.o" >"$work/compiler.log" 2>&1; then
            if [[ $check != valid ]]; then echo "$api unexpectedly accepted $check" >&2; exit 1; fi
        elif [[ $check == valid ]] || ! grep -Fq "$diagnostic" "$work/compiler.log"; then
            cat "$work/compiler.log" >&2
            exit 1
        fi
        echo "PASS $api $check"
    done
done

compile_simt() {
    "${BISHENG:-bisheng}" -std=c++17 -DUSE_SIMT --npu-arch=dav-3510 -iquote "$include_dir" -I"$include_dir" \
        --asc-aicore-lang -c "$work/simt.asc" -o "$work/simt.o"
}

# Instantiate both legacy inlineEn and the default inline configuration.
cat > "$work/simt.asc" <<'EOF'
#include "kernel_operator.h"
#include "simt_api/asc_simt.h"
#include "asccomm_work_queue/asccomm_work_queue_simt.h"
#include "hcomm/hcomm_common.h"
using Queue = asc::simt::asccomm_work_queue<>;
using Group = asc::simt::asccomm_coop_warp;
constexpr AscendC::UrmaWqeEntry legacy{5, 1, 0, 1, 1};
static_assert(asc::simt::ASCCOMM_SIMT_INLINE_CFG.inline_en == 1);
__simt_callee__ inline int probe(Queue& q, const Queue::peer_info& peer, GM_ADDR dst) {
    Group group{};
    int rc = q.write_value_nbi(group, peer, dst, 1U);
    return rc | q.write_value_nbi<uint32_t, true, Group, legacy>(group, peer, dst, 2U);
}
EOF
compile_simt
echo "PASS SIMT default and legacy inline configs"

# SIMT permits cqe=0. Instantiate the public wrappers so a missing config forwarding
# argument also fails the negative tests (the default config would compile).
for api in write_nbi multi_sge read_nbi atomic_faa_nbi write_value_nbi write_with_notify_nbi; do
    method=$api
    types=''
    args='group, peer, dst, src, 8U'
    inline=0
    case "$api" in
        multi_sge) method=write_nbi; types='2U, '; args='group, peer, dst, sges' ;;
        atomic_faa_nbi) types='uint64_t, ' ;;
        write_value_nbi) inline=1; types='uint64_t, '; args='group, peer, dst, 1U' ;;
        write_with_notify_nbi) args="$args, dst, 1U" ;;
    esac
    for check in valid layout deferred; do
        commit=true
        layout=$inline
        diagnostic=''
        case "$check" in
            layout) layout=$((1-inline)); diagnostic="inline_en = $inline" ;;
            deferred) commit=false; diagnostic='auto_poll_cq requires do_commit=true' ;;
        esac
        cat > "$work/simt.asc" <<EOF
#include "kernel_operator.h"
#include "simt_api/asc_simt.h"
#include "asccomm_work_queue/asccomm_work_queue_simt.h"
using Queue = asc::simt::asccomm_work_queue<>;
using Group = asc::simt::asccomm_coop_warp;
constexpr asc::wqe_config cfg{5, 1, 0, 0, $layout, 1};
__simt_callee__ inline int probe(Queue& q, const Queue::peer_info& peer, GM_ADDR dst, GM_ADDR src) {
    Group group{};
    const asc::simt::asccomm_sge sges[] = {{0x1000U, 8U}, {0x2000U, 8U}};
    return q.$method<${types}$commit, Group, cfg>($args);
}
EOF
        if compile_simt >"$work/compiler.log" 2>&1; then
            if [[ $check != valid ]]; then echo "SIMT $api unexpectedly accepted $check" >&2; exit 1; fi
        elif [[ $check == valid ]] || ! grep -Fq "$diagnostic" "$work/compiler.log"; then
            cat "$work/compiler.log" >&2
            exit 1
        fi
        echo "PASS SIMT $api $check"
    done
done
