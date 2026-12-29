# Copyright (c) 2026 ascbandwidth contributors.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""CLI and serialization regression tests. This suite must never start a device job."""

import csv
from io import StringIO
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BIN, FIXTURE = sys.argv[1:3]
sys.argv[1:] = []


def call(*args, code=0, exe=BIN):
    p = subprocess.run([exe, *args], capture_output=True, text=True, timeout=30)
    if p.returncode != code:
        raise AssertionError((args, p.returncode, p.stderr[:800]))
    return p.stdout


def plans(test, devices="6,3", *args):
    obj = json.loads(call("--plan", "-j", "--devices", devices, "-t", test, *args))
    assert obj["source"] == "plan" and obj["results"]
    assert all(
        x["status"] == "PLAN" and not x["samples"] and not x["metrics"]
        for x in obj["results"]
    )
    return [x["plan"] for x in obj["results"]]


def listed(*args):
    return [c["key"] for c in json.loads(call("-l", "-j", *args))]


P2P_PATHS = {
    "direct_simt": ("direct", "simt", "ub_mem"),
    "direct_mte": ("direct", "simd", "ub_mem"),
    "channel_simd": ("channel", "simd", "ub_ctp"),
    "channel_simt": ("channel", "simt", "ub_ctp"),
    "wq_simd": ("wq", "simd", "ub_ctp"),
    "wq_simt": ("wq", "simt", "ub_ctp"),
}


class Cli(unittest.TestCase):
    def test_execution_policy_preserves_plan_order(self):
        expected = plans("batch_vs_normal", "6,3,1")
        for flag in ("--keep-going", "--fail-fast"):
            self.assertEqual(expected, plans("batch_vs_normal", "6,3,1", flag))

    def test_removed_resource_options(self):
        help_text = call("--help")
        for flag in ("--no-comm-reuse", "--no-parallel-init"):
            self.assertNotIn(flag, help_text)
            call("--plan", "--devices", "0,1", "-t", "batch_vs_normal", flag, code=2)

    def test_profile_and_size_validation(self):
        self.assertTrue(all(p["profile_submit"] for p in plans("pm_comparison")))
        for command in ("--plan", "--list"):
            call(
                command,
                "--devices",
                "0,1",
                "-t",
                "d2d_read_channel_simt",
                "--size",
                "64,31",
                code=2,
            )

    @classmethod
    def setUpClass(cls):
        cls.catalogue = json.loads(call("-l", "-j"))
        cls.expanded = plans("all", "7,2,5,1")
        cls.by_case = {}
        for p in cls.expanded:
            cls.by_case.setdefault(p["key"], []).append(p)

    def test_default_options(self):
        args = ("--plan", "--devices=3,1", "--loopCount", "7", "-b", "2")
        short = json.loads(
            call(
                *args,
                "-t",
                "h2d_runtime",
                "d2h_runtime",
                "-i",
                "5",
                "-s",
                "-d",
                "-m",
                "-v",
                "-F",
                "json",
            )
        )
        long = json.loads(
            call(
                *args,
                "--testcase",
                "h2d_runtime,d2h_runtime",
                "--testSamples=5",
                "--skipVerification",
                "--disableAffinity",
                "--useMean",
                "--verbose",
                "--format=json",
            )
        )
        ps = [r["plan"] for r in short["results"]]
        self.assertEqual(ps, [r["plan"] for r in long["results"]])
        self.assertEqual(
            [p["key"] for p in ps], ["h2d_runtime"] * 2 + ["d2h_runtime"] * 2
        )
        for p in ps:
            self.assertEqual((p["bytes"], p["samples"], p["rounds"]), (2 << 20, 5, 7))
            self.assertTrue(p["skip_verification"] and p["disable_affinity"])
            self.assertEqual(p["aggregation"], "mean")

    def test_selection(self):
        self.assertCountEqual(
            listed("-p", "h2d", "d2h", "h2d_runtime"),
            ["h2d_runtime", "d2h_runtime", "h2d_bidir_runtime", "d2h_bidir_runtime"],
        )
        args = ("--plan", "--devices", "3,1", "-j")
        selected = json.loads(
            call(
                *args,
                "--testcasePrefixes",
                "d2d_read_channel",
                "--prog-mode",
                "simd",
                "--plan-index",
                "2",
            )
        )["results"]
        self.assertEqual(len(selected), 1)
        p = selected[0]["plan"]
        self.assertEqual(
            (p["key"], selected[0]["plan_id"], p["devices"]),
            ("d2d_read_channel_simd", 2, [1, 3]),
        )
        self.assertEqual((p["bytes"], p["rounds"], p["samples"]), (1 << 20, 1000, 3))
        self.assertEqual(p["aggregation"], "median")
        defaults = json.loads(call(*args))["results"]
        self.assertEqual([r["plan"] for r in defaults], plans("all", "3,1"))
        self.assertEqual(
            plans("aicpu_ts", "2,1", "--plan-index", "5"), plans("aicpu_ts", "2,1")[4:5]
        )

    def test_bandwidth_recommendations(self):
        for path in ("channel_simd", "wq_simd", "direct_mte", "wq_simt"):
            for op in ("read", "write"):
                for direction in ("d2d_", "d2d_bidir_"):
                    name = f"{direction}{op}_{path}"
                    for p in self.by_case[name]:
                        rounds, warmup = (10, 10) if path == "wq_simt" else (1000, 100)
                        self.assertEqual((p["rounds"], p["warmup"]), (rounds, warmup))
                        if path == "direct_mte":
                            self.assertEqual(p["blocks"], 4)
                        else:
                            self.assertEqual(p["depth"], rounds)
        for p in plans("d2d_write_channel_simd", "0,1", "--mode", "batch"):
            self.assertEqual((p["depth"], p["rounds"], p["warmup"]), (1024, 1024, 100))
        for p in self.by_case["aicpu_ts"]:
            batch = p["mode"] == "batch"
            self.assertEqual((p["rounds"], p["warmup"]), (1000 if batch else 16, 100))
            self.assertEqual(p["depth"], 1000 if batch else 1)
            self.assertEqual(p["warmup_in_kernel"], batch)
        for p in plans(
            "aicpu_ts", "0,1", "--mode", "batch", "--warmup", "0", "--depth", "1000"
        ):
            self.assertFalse(p["warmup_in_kernel"])
            self.assertEqual(p["depth"], 1000)
        for case in (
            "engine_comparison",
            "wq_cooperation",
            "queue_pressure",
            "notify_ack",
        ):
            self.assertEqual({p["warmup"] for p in self.by_case[case]}, {4})
        for p in self.by_case["wq_cooperation"]:
            self.assertEqual(p["depth"], 4 if p["cooperation"] == "group" else 1)

    def test_explicit_bandwidth_settings(self):
        args = ("--warmup", "0", "--loopCount", "3")
        for case in (
            "d2d_read_channel_simd",
            "d2d_read_wq_simd",
            "d2d_write_wq_simt",
            "aicpu_ts",
        ):
            for p in plans(case, "0,1", *args, "--depth", "8"):
                self.assertEqual((p["warmup"], p["rounds"], p["depth"]), (0, 3, 8))
        case = "d2d_read_channel_simd"
        self.assertEqual(plans(case, "0,1", *args)[0]["depth"], 3)
        self.assertEqual(plans(case, "0,1", *args, "--chunk", "256KiB")[0]["depth"], 12)
        for p in plans(case, "0,1", "--size", "4MiB,128MiB"):
            expected = 256 if p["bytes"] == 4 << 20 else 16
            self.assertEqual((p["rounds"], p["depth"]), (expected, expected))
        case = "d2d_read_direct_mte"
        for p in plans(case, "0,1", "--size", "64B,128B"):
            self.assertEqual(p["blocks"], 1 if p["bytes"] == 64 else 4)
        for p in plans(case, "0,1", *args, "--blocks", "2"):
            self.assertEqual((p["warmup"], p["rounds"], p["blocks"]), (0, 3, 2))

    def test_insufficient_devices(self):
        rows = json.loads(
            call(
                "--plan",
                "--devices",
                "1",
                "-t",
                "d2d_read_channel_simd",
                "h2d_runtime",
                "-j",
            )
        )["results"]
        self.assertEqual([r["status"] for r in rows], ["WAIVED", "PLAN"])
        self.assertEqual([r["plan_id"] for r in rows], [1, 2])
        self.assertIn("requires at least", rows[0]["message"])

    def test_validate_before_waiver(self):
        args = ("--plan", "-j", "-t", "d2d_read_direct_mte", "--devices")
        for devices in ("0", "0,1"):
            call(*args, devices, "--tile", "33", code=2)
            call(*args, devices, "--size", "64B,33B", code=2)
        rows = json.loads(call(*args, "3", "--size", "64B,128B"))["results"]
        self.assertEqual([r["status"] for r in rows], ["WAIVED"])
        self.assertEqual(rows[0]["plan"]["devices"], [3])

    def test_simt_minimum_chunk(self):
        for case in ("d2d_read_channel_simt", "d2d_write_channel_simt"):
            for size in ("32B", "63B", "96B"):
                call(
                    "--plan",
                    "-t",
                    case,
                    "--devices",
                    "0,1",
                    "--size",
                    size,
                    "--chunk",
                    "64B",
                    code=2,
                )
            plans(case, "0,1", "--size", "64B,128B", "--chunk", "64B")
        plans(
            "d2d_write_wq_simt",
            "0,1",
            "--mode",
            "deferred",
            "--coop",
            "group",
            "--size",
            "4B",
        )

    def test_catalogue(self):
        groups = {
            "host": {
                f"{direction}_{bid}runtime"
                for direction in ("h2d", "d2h", "all2h", "h2all")
                for bid in ("", "bidir_")
            },
            "local": {
                "local_copy_runtime",
                "local_read_direct_mte",
                "local_copy_direct_mte",
                "local_read_direct_simt",
                "local_write_direct_simt",
                "local_copy_direct_simt",
            },
            "p2p": {
                f"d2d_{bid}{op}_{path}"
                for path in P2P_PATHS
                for bid in ("", "bidir_")
                for op in ("read", "write")
            }
            | {"same_direction", "ub_memory", "ccu_transfer"},
            "multi": {
                f"{direction}_{op}_{path}"
                for direction in ("one2all", "all2one")
                for op in ("write", "read")
                for path in ("channel_simd", "direct_simt")
            }
            | {"channel_scaling"},
            "queue": {
                "submit_completion",
                "batch_vs_normal",
                "completion_density",
                "queue_pressure",
                "work_queue",
                "wq_cooperation",
            },
            "latency": {"d2d_latency_direct_simt", "notify_ack", "control_overhead"},
            "comparison": {
                "access_paths",
                "aicpu_ts",
                "engine_comparison",
                "api_comparison",
                "pm_comparison",
            },
        }
        self.assertEqual(len(self.catalogue), 64)
        self.assertEqual(set(self.by_case), set.union(*groups.values()))
        for group, keys in groups.items():
            with self.subTest(group=group):
                self.assertCountEqual(
                    [c["key"] for c in self.catalogue if c["group"] == group], keys
                )
                self.assertCountEqual(listed("-t", group), keys)
        for p in self.expanded:
            self.assertTrue(p["completion"])
            self.assertEqual(len(set(p["devices"])), len(p["devices"]))
            self.assertTrue(any(e["target"] for e in p["edges"]))
            for e in p["edges"]:
                self.assertIn(e["initiator"], range(len(p["devices"])))
                self.assertTrue(
                    {e["src"], e["dst"]} <= set(range(-1, len(p["devices"])))
                )
                self.assertEqual(e["bytes"], p["bytes"] * (1 if e["target"] else 2))

    def test_capability_filters(self):
        # Independent path predicates must agree across listing and expansion.
        for filters in (
            {"engine": "aicpu_ts"},
            {"engine": "ccu"},
            {"engine": "aicore", "api": "channel", "programming_model": "simt"},
            {"api": "wq", "programming_model": "simd"},
            {"api": "channel,wq", "protocol": "ub_ctp", "programming_model": "simt"},
            {"api": "direct", "protocol": "ub_mem"},
        ):
            args = []
            for name, value in filters.items():
                args.extend(
                    [
                        "--prog-mode" if name == "programming_model" else "--" + name,
                        value,
                    ]
                )
            with self.subTest(filters=filters):
                matches = [
                    p
                    for p in self.expanded
                    if all(p[k] in v.split(",") for k, v in filters.items())
                ]
                self.assertTrue(matches)
                self.assertCountEqual(listed(*args), {p["key"] for p in matches})
                self.assertEqual(plans("all", "7,2,5,1", *args), matches)

    def test_host_and_local(self):
        for name, rows in self.by_case.items():
            if name.startswith(("local_", "h2d_", "d2h_")):
                self.assertEqual([p["devices"] for p in rows], [[7], [2], [5], [1]])
                self.assertTrue(
                    all(len(p["edges"]) == (2 if "bidir" in name else 1) for p in rows)
                )
            if name.startswith(("h2all_", "all2h_")):
                self.assertEqual(len(rows), 4)
                for rank, p in enumerate(rows):
                    target = [e for e in p["edges"] if e["target"]]
                    self.assertEqual(len(target), 1)
                    self.assertEqual(target[0]["initiator"], rank)
                    self.assertEqual(
                        target[0]["src" if name.startswith("h2all") else "dst"], -1
                    )
                    self.assertEqual(len(p["edges"]), 8 if "bidir" in name else 4)

    def test_point_to_point(self):
        for path, dims in P2P_PATHS.items():
            for bidir in (False, True):
                for op in ("read", "write"):
                    name = "d2d_" + ("bidir_" if bidir else "") + op + "_" + path
                    rows = self.by_case[name]
                    self.assertEqual(len(rows), 6 if bidir else 12, name)
                    self.assertEqual(
                        len({tuple(p["devices"]) for p in rows}), len(rows)
                    )
                    for p in rows:
                        self.assertEqual(p["engine"], "aicore")
                        self.assertEqual(
                            (p["api"], p["programming_model"], p["protocol"]), dims
                        )
                        self.assertEqual(len(p["edges"]), 2 if bidir else 1)
                        self.assertEqual(p["op"], op)
                        for e in p["edges"]:
                            self.assertEqual(
                                e["initiator"], e["dst" if op == "read" else "src"]
                            )
                            self.assertNotEqual(e["src"], e["dst"])
        self.assertEqual(self.by_case["d2d_latency_direct_simt"][0]["window"], "chain")

    def test_fan_and_control(self):
        for name, rows in self.by_case.items():
            if not name.startswith(("all2one_", "one2all_")):
                continue
            from_center = name.startswith("one2all")
            self.assertEqual(len(rows), 4)
            for center, p in enumerate(rows):
                self.assertEqual(len(p["edges"]), 3)
                self.assertEqual(
                    p["window"], "device" if from_center else "coordinated"
                )
                for e in p["edges"]:
                    self.assertIn(center, (e["src"], e["dst"]))
                    self.assertEqual(e["initiator"] == center, from_center)
                    self.assertEqual(
                        e["initiator"], e["dst" if "_read_" in name else "src"]
                    )
        scaling = plans("channel_scaling", "3,0,6", "--op", "write")
        self.assertEqual({tuple(p["devices"]) for p in scaling}, {(3, 0), (3, 0, 6)})
        for n in (2, 3):
            self.assertEqual(
                [p["channels"] for p in scaling if len(p["devices"]) == n], [1, 2, 4]
            )
        control = plans("control_overhead", "3,0,6")
        self.assertCountEqual(
            [(p["op"], len(p["devices"])) for p in control],
            [("event", 1), ("write", 2), ("write", 2), ("barrier", 3)],
        )
        self.assertEqual(next(p["rounds"] for p in control if p["op"] == "event"), 1)

    def test_variants(self):
        for p in self.by_case["same_direction"]:
            self.assertEqual([(e["src"], e["dst"]) for e in p["edges"]], [(0, 1)])

        def values(name, field):
            return {p[field] for p in self.by_case[name]}

        self.assertEqual(values("ub_memory", "blocks"), {1, 4})
        self.assertEqual(values("submit_completion", "mode"), {"immediate", "deferred"})
        self.assertEqual(values("batch_vs_normal", "mode"), {"deferred", "batch"})
        self.assertEqual(values("completion_density", "cqe"), {"every", "tail"})
        self.assertEqual(values("queue_pressure", "depth"), {1, 4, 16, 64})
        self.assertEqual(values("notify_ack", "rounds"), {1})
        self.assertEqual(values("control_overhead", "bytes"), {0, 32})
        self.assertEqual(
            values("engine_comparison", "engine"), {"aicore", "aicpu_ts", "ccu"}
        )
        self.assertEqual(values("engine_comparison", "protocol"), {"ub_ctp"})
        self.assertEqual(values("api_comparison", "api"), {"channel", "wq"})
        self.assertEqual(values("pm_comparison", "programming_model"), {"simd", "simt"})
        self.assertEqual({p["transport"] for p in plans("aicpu_ts", "5")}, {"sdma"})
        self.assertEqual(
            {p["mode"] for p in plans("aicpu_ts", "5,3", "--depth", "8")}, {"batch"}
        )

    def test_simt(self):
        for p in plans("p2p", "0,1,2,3", "--api", "channel", "--prog-mode", "simt"):
            self.assertEqual(
                (p["mode"], p["cooperation"], p["depth"], p["cqe"]),
                ("batch", "group", 32, "every"),
            )
        for p in plans("p2p", "0,1", "--api", "wq", "--prog-mode", "simt"):
            self.assertEqual((p["cooperation"], p["mode"]), ("warp", "immediate"))
        self.assertEqual(
            {p["cooperation"] for p in self.by_case["wq_cooperation"]},
            {"thread", "warp", "group"},
        )
        for coop, depth in (("thread", 10), ("warp", 10), ("group", 4)):
            for p in plans(
                "d2d_write_wq_simt", "0,1", "--mode", "deferred", "--coop", coop
            ):
                self.assertEqual((p["cooperation"], p["depth"]), (coop, depth))

    def test_invalid_combinations(self):
        for case, args in (
            ("d2d_read_channel_simt", ("--prog-mode", "simd")),
            ("d2d_write_channel_simt", ("--mode", "immediate")),
            ("d2d_read_channel_simt", ("--size", "31B")),
            ("d2d_write_channel_simt", ("--channels", "2")),
            ("d2d_write_wq_simt", ("--coop", "thread", "--mode", "immediate")),
            ("d2d_read_wq_simt", ("--coop", "group", "--mode", "deferred")),
            ("d2d_read_wq_simt", ("--channels", "2")),
            ("d2d_read_direct_mte", ("--tile", "33")),
            ("notify_ack", ("--depth", "2")),
            ("d2d_read_wq_simt", ("--depth", "1025")),
            ("d2d_write_wq_simt", ("--coop", "group", "--depth", "10")),
            ("d2d_read_direct_mte", ("--size", "64B", "--blocks", "4")),
            ("aicpu_ts", ("--depth", "1001")),
            ("batch_vs_normal", ("--depth", "1025")),
            ("d2d_read_channel_simd", ("--protocol", "ub_mem")),
        ):
            with self.subTest(case=case, args=args):
                call("--plan", "--devices", "0,1", "-t", case, *args, code=2)

    def test_doctor_result(self):
        report = call("--doctor")
        self.assertIn("Compiled:", report)
        last = report.splitlines()[-1]
        if "CANN build=offline" in report:
            self.assertTrue(last.startswith("Doctor result: [SKIPPED] Offline build"))
        else:
            states = [
                line.split()[0]
                for line in report.splitlines()
                if line.startswith(("  MATCH ", "  UNKNOWN ", "  DIFFERENT "))
            ]
            total = len(states)
            self.assertIn(total, (4, 5))
            different = states.count("DIFFERENT")
            unknown = states.count("UNKNOWN")
            result = "MISMATCH" if different else "UNKNOWN" if unknown else "PASS"
            self.assertEqual(
                last,
                f"Doctor result: [{result}] Host library metadata: "
                f"{states.count('MATCH')}/{total} matched, {different} different, "
                f"{unknown} unknown (ABI, NPU and links not tested)",
            )

    def test_flags(self):
        self.assertIn("ascbandwidth", call("--version"))
        self.assertIn("--prog-mode", call("--help"))
        self.assertEqual(
            [
                p["bytes"]
                for p in plans("local_copy_runtime", "3", "--size", "32B,8KiB,2MiB")
            ],
            [32, 8192, 2 << 20],
        )
        for args in (
            ("-t", "0"),
            ("-t", "A01"),
            ("-t", "h2d_memcpy_runtime"),
            ("-t", "h2d_runtime", "-p", "h2d"),
            ("-p", "missing_prefix"),
            ("-F", "csv"),
            ("-i", "0"),
            ("--loopCount", "0"),
            ("--timeout", "0"),
            ("--devices", "1,1"),
            ("--size", "0"),
            ("--size", "9GiB"),
            ("--size", "2MB"),
            ("--size", "-1"),
            ("--size", "1,"),
            ("--size", "999999999999999999999"),
            ("--size", "1MiB", "-b", "1"),
            ("--plan-index", "0"),
            ("--engine", "simt"),
            ("--pm", "simt"),
            ("--prog-mode", "bogus"),
            ("--mode", "typo"),
            ("--blocks", "999"),
        ):
            with self.subTest(args=args):
                call("--plan", "--devices", "0,1", *args, code=2)
        call("--plan", "-t", "h2d_runtime", code=2)
        for arg in ("import", "report", "--results", "--report", "--html"):
            call(arg, "--plan", "--devices", "0,1", code=2)

    def test_serialization(self):
        mean = json.loads(call("mean", exe=FIXTURE))["results"][0]["plan"]
        self.assertEqual(mean["aggregation"], "mean")
        self.assertTrue(mean["skip_verification"])
        run = json.loads(call("json", exe=FIXTURE))
        self.assertEqual(run["source"], "live")
        r = run["results"]
        self.assertEqual(r[0]["metrics"]["coordinated_GBps"], 5)
        self.assertFalse(r[1]["metrics"])
        rows = list(csv.reader(StringIO(call("csv", exe=FIXTURE))))
        self.assertEqual(len(rows), 8)
        self.assertTrue(all(len(a) == len(rows[0]) for a in rows))
        self.assertIn('quoted "value", row', rows[1])

    @unittest.skipUnless(
        "CANN build=offline" in call("--doctor"), "Never run CANN in host tests"
    )
    def test_no_device_fallback(self):
        call("-t", "h2d_runtime", code=3)
        rows = json.loads(call("--devices", "1", "-t", "h2d_runtime", "-j"))["results"]
        self.assertEqual([r["status"] for r in rows], ["WAIVED"])
        with tempfile.TemporaryDirectory() as tmp:
            table = Path(tmp) / "sample.csv"
            d = json.loads(
                call(
                    "-t", "h2d_runtime,aicpu_ts", "--devices", "1", "-j", "--csv", table
                )
            )
            self.assertTrue(d["results"])
            for r in d["results"]:
                self.assertEqual(r["status"], "WAIVED")
                self.assertFalse(r["metrics"])
            self.assertTrue(table.is_file())
            self.assertIn("AICPU_TS_PRIVATE_ABI", json.dumps(d))

    @unittest.skipUnless(
        "CANN build=offline" in call("--doctor"), "Never run CANN in host tests"
    )
    def test_preflight_paths(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            dest = root / "data.json"
            dest.write_text("original", encoding="utf-8")
            alias = root / "alias"
            alias.symlink_to(dest)
            hard_link = root / "link"
            os.link(dest, hard_link)
            conflicts = [(dest, tmp + "/./data.json"), (dest, alias), (hard_link, dest)]
            conflicts.append((root / "out.json", tmp + "/./out.json"))
            if (root / "DATA.JSON").exists():
                conflicts.append((dest, root / "DATA.JSON"))
                conflicts.append((root / "out.json", root / "OUT.json"))
            else:
                call(
                    "--devices",
                    "0",
                    "-t",
                    "h2d_runtime",
                    "--csv",
                    root / "report",
                    "--json-file",
                    root / "REPORT",
                )
                self.assertTrue((root / "report").is_file())
                self.assertTrue(json.loads((root / "REPORT").read_text())["results"])
            for csv_path, json_path in conflicts:
                p = subprocess.run(
                    [
                        BIN,
                        "--devices",
                        "0",
                        "-t",
                        "h2d_runtime",
                        "--csv",
                        csv_path,
                        "--json-file",
                        json_path,
                    ],
                    capture_output=True,
                    text=True,
                    timeout=30,
                )
                self.assertEqual(p.returncode, 2)
                self.assertIn("Output paths must be distinct", p.stderr)
                self.assertEqual(dest.read_text(encoding="utf-8"), "original")
                self.assertFalse((root / "out.json").exists())


if __name__ == "__main__":
    unittest.main()
