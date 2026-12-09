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
        if bisheng -std=c++17 --npu-arch=dav-3510 -iquote "$include_dir" -I"$include_dir" --asc-aicore-lang -c "$work/probe.asc" -o "$work/probe.o" >"$work/compiler.log" 2>&1; then
            if [[ $check != valid ]]; then echo "$api unexpectedly accepted $check" >&2; exit 1; fi
        elif [[ $check == valid ]] || ! grep -Fq "$diagnostic" "$work/compiler.log"; then
            cat "$work/compiler.log" >&2
            exit 1
        fi
        echo "PASS $api $check"
    done
done
