"""Frozen editor reference, no Node or frontend checkout required."""

import base64
import json
import struct
import tempfile
import unittest
from pathlib import Path

from dsc_interpreter import FRONTEND_FIXTURES_DIR, interpret_project
from project_regression_test import mix_tracks, read_wav_samples, wav_bytes_from_samples


class FrontendParityTest(unittest.TestCase):
    def plan(self, project, limit=None):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "fixture.dsc"
            path.write_text(json.dumps(project), encoding="utf-8")
            return interpret_project(path, limit)

    def test_editor_requests_and_mix(self):
        ref = json.loads(
            (FRONTEND_FIXTURES_DIR / "row-plan.json").read_text(encoding="utf-8")
        )
        plan = self.plan(ref["project"])
        for key in ("total_samples", "requests", "row_lanes", "warnings"):
            self.assertEqual(getattr(plan, key), ref[key])
        tracks = []
        for lane, impulses in zip(plan.row_lanes, ref["impulses"], strict=True):
            samples = [0] * lane["row_samples"]
            for index, value in impulses:
                samples[index] = value
            tracks.append(wav_bytes_from_samples(samples))
        mixed = read_wav_samples(mix_tracks(tracks, plan))
        self.assertEqual(len(mixed), plan.total_samples)
        self.assertEqual([[i, x] for i, x in enumerate(mixed) if x], ref["mixed"])
        capped = self.plan(ref["project"], 13000)
        self.assertEqual(capped.requests, plan.requests)
        self.assertEqual(read_wav_samples(mix_tracks(tracks, capped)), mixed[:13000])
        with self.assertRaisesRegex(RuntimeError, "row 1"):
            mix_tracks([tracks[1], *tracks[1:]], plan)

    def test_follow_tail_and_half_sample_rounding(self):
        def row(samples):
            return {"每分钟拍数": 60, "音符": [{"时长": samples / 16000, "歌词": "a"}]}

        plan = self.plan(
            {"声乐曲": [row(2.5), row(10), {**row(20), "跟随上一行一起播放": True}]}
        )
        self.assertEqual([lane["start_sample"] for lane in plan.row_lanes], [0, 3, 3])
        self.assertEqual(plan.total_samples, 23)

    def test_thickness_spectrum(self):
        def count(n):
            return struct.pack(">I", n)

        def text(value):
            return count(len(value)) + value.encode("utf-32-be")

        def number(value):
            return struct.pack("<d", value)

        voice = (
            text("没有滤波的声带音_贝塞尔")
            + text("")
            + number(0)
            + count(16000)
            + number(200)
            + count(8)
            + bytes(64)
            + count(1)
            + number(0)
            + number(0.5)
            + count(4)
        )
        for i in range(1, 5):
            voice += number(200 * i) + number(0.2) + count(1) + number(float("nan")) * 6
        fields = {
            "厚度方式": text("全频段厚度同一"),
            "全频段厚度": number(-0.25),
            "不同频段厚度": text('{"控制点数组":[]}'),
            "没有滤波的声带音": voice,
        }
        data = b"".join(text(k) + count(len(v)) + v for k, v in fields.items())
        tone = {"类型": "厚度", "音色": {"数据": base64.b64encode(data).decode()}}
        project = {"音色": [tone], "声乐曲": [{"音符": [{"歌词": "a", "时长": 1}]}]}
        request = self.plan(project).requests[0]
        self.assertNotIn("timbre", request)
        source = request["recorded_timbre"]
        self.assertEqual(source["thickness"], [-0.25] * 50)
        self.assertEqual(source["spectrum"]["peaks"][-1], [800, 0.2, 1])
        self.assertNotIn("knots", source["spectrum"])

    def test_capture_uses_marked_span_and_relative_offsets(self):
        data = base64.b64encode(
            wav_bytes_from_samples([0, -32768, 0, 16384, 0])
        ).decode()
        band = {
            "开始采样点索引": 1,
            "结束采样点索引": 3,
            "开始频率": 200,
            "结束频率": 210,
            "当前倍数": 1,
            "倍频有效": [True] * 50,
        }
        tone = {
            "类型": "攫取",
            "音色": {"原始数据": data, "N倍频数组": [band], "全频段厚度": 0.4},
        }
        project = {"音色": [tone], "声乐曲": [{"音符": [{"歌词": "a", "时长": 1}]}]}
        request = self.plan(project).requests[0]
        self.assertNotIn("timbre", request)
        source = request["recorded_timbre"]
        self.assertEqual(source["samples"], [-1, 0, 0.5])
        self.assertEqual(source["thickness"], [0.4] * 50)
        self.assertEqual(source["regions"][0]["start"], 0)
        self.assertEqual(source["regions"][0]["end"], 2)
        band["结束采样点索引"] = 5
        with self.assertRaisesRegex(ValueError, "outside"):
            self.plan(project)


if __name__ == "__main__":
    unittest.main()
