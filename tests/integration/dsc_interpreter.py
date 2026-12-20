"""Test-only mini interpreter for Dashichang .dsc project files.

The production backend never reads .dsc files. This module converts the subset
needed by regression tests into supercharm-synthesis-request-v1 requests.
"""

from __future__ import annotations

import gzip
import hashlib
import json
import math
from dataclasses import dataclass
from pathlib import Path
from typing import Any

SAMPLE_RATE = 16000
DEFAULT_BPM = 120.0
DEFAULT_EDGE_SECONDS = 0.09375
FALLBACK_TIMBRE_KEY = "__fallback_timbre__"
FRONTEND_FIXTURES_DIR = Path(__file__).resolve().parent.parent / "fixtures" / "frontend"

# Fallback phoneme symbols not present in the voicebank G2P tables
# (offline-engine.js:3620-3621).
IPA_EXTRA_SYMBOLS = [
    "ʋ",
    "ɔ",
    "w",
    "j",
    "ɹ",
    "ɪ",
    "ʊ",
    "ɐ",
    "ʌ",
    "ɒ",
    "ɵ",
    "ɘ",
    "ɚ",
    "ɝ",
    "ɶ",
    "œ",
    "ø",
    "ʉ",
    "æ",
    "ɜ",
    "ɨ",
    "ɯ",
    "ᵭ",
    "Ȝ",
    "ɀ",
    "ɫ",
    "ռ",
]

STAGE_TYPE_NAMES = {
    "普通声带音": "voiced_core",
    "过度声带音": "voiced_transition",
    "浊辅音": "voiced_consonant",
    "清辅音后的浊辅音": "voiced_consonant_after_voiceless",
    "爆破声带音": "voiced_plosive",
    "英语bglr爆破音": "english_bglr_plosive",
    "浊辅音过度到元音": "voiced_consonant_to_vowel",
    "爆破声带音过度到元音": "voiced_plosive_to_vowel",
    "英语bglr爆破声带音过度到元音": "english_bglr_voiced_plosive_to_vowel",
    "英语bglr过度音": "english_bglr_transition",
    "浊辅音前声带音": "pre_voiced_voiced_consonant",
    "爆破清音": "voiceless_plosive",
    "英语bglr清擦音": "english_bglr_clear_fricative",
    "清摩擦音": "clear_fricative",
    "破擦音": "affricate",
    "过度到附属独立浊辅音_然后过度": (
        "transition_to_attached_voiced_consonant_then_transition"
    ),
    "过度到附属独立浊辅音_后跟两个浊辅音_然后过度": (
        "transition_to_attached_voiced_consonant_then_two_consonants_then_transition"
    ),
    "附属独立浊辅音_然后过度": ("attached_voiced_consonant_then_transition"),
    "附属独立浊辅音_后跟浊辅音1_然后过度": (
        "attached_voiced_consonant_then_voiced_consonant_1_then_transition"
    ),
    "_9546": "legacy_9546",
    "_9547": "legacy_9547",
    "_9548": "legacy_9548",
    "_9549": "legacy_9549",
    "_9631": "legacy_9631",
    "_9632": "legacy_9632",
    "_9633": "legacy_9633",
    "_9634": "legacy_9634",
    "_9643": "legacy_9643",
    "_9644": "legacy_9644",
    "_9645": "legacy_9645",
    "_9647": "legacy_9647",
    "_9649": "legacy_9649",
    "_6378": "legacy_6378",
    "_9818": "legacy_9818",
    "_9824": "legacy_9824",
    "_9755": "legacy_9755",
}


def _stage_type_name(value: str) -> str:
    return STAGE_TYPE_NAMES.get(value, value)


def _convert_timbre_curves(raw: dict[str, Any]) -> dict[str, Any]:
    def value_curve(source: Any) -> dict[str, Any]:
        curve = source if isinstance(source, dict) else {}
        points: list[dict[str, Any]] = []
        raw_points = curve.get("控制点数组")
        if isinstance(raw_points, list):
            for point in raw_points:
                if not isinstance(point, dict):
                    continue
                points.append(
                    {
                        "harmonic": _number(point.get("m倍频")),
                        "value": _number(point.get("m值")),
                    }
                )
        return {
            "min_value": _number(curve.get("最小值")),
            "max_value": _number(curve.get("最大值")),
            "points": points,
        }

    def frequency_curve(source: Any) -> dict[str, Any]:
        curve = source if isinstance(source, dict) else {}
        points: list[dict[str, Any]] = []
        raw_points = curve.get("控制点数组")
        if isinstance(raw_points, list):
            for point in raw_points:
                if not isinstance(point, dict):
                    continue
                points.append(
                    {
                        "harmonic": _number(point.get("m倍频")),
                        "min_value": _number(point.get("m最小值")),
                        "max_value": _number(point.get("m最大值")),
                    }
                )
        return {
            "min_value": _number(curve.get("最小值")),
            "max_value": _number(curve.get("最大值")),
            "points": points,
        }

    return {
        "amplitude": value_curve(raw.get("振幅变化")),
        "amplitude_speed": value_curve(raw.get("振幅变化速度")),
        "amplitude_random": value_curve(raw.get("振幅变化随机分布")),
        "frequency": frequency_curve(raw.get("频率变化")),
        "frequency_speed": value_curve(raw.get("频率变化速度")),
        "frequency_random": value_curve(raw.get("频率变化随机分布")),
    }


_FRONTEND_DATA: dict[str, Any] | None = None


def _frontend_data() -> dict[str, Any]:
    """Load frontend-side G2P data used by the test interpreter."""
    global _FRONTEND_DATA
    if _FRONTEND_DATA is None:
        g2p = json.loads(
            (FRONTEND_FIXTURES_DIR / "mandarin-g2p.json").read_text(encoding="utf-8")
        )
        with gzip.open(
            FRONTEND_FIXTURES_DIR / "mandarin-lexicon.json.gz",
            "rt",
            encoding="utf-8",
        ) as handle:
            lexicon = json.load(handle)
        alphabet = list(g2p.get("symbolNatural", {}).keys())
        for symbol in IPA_EXTRA_SYMBOLS:
            if symbol not in alphabet:
                alphabet.append(symbol)
        alphabet = sorted(alphabet, key=len, reverse=True)
        _FRONTEND_DATA = {
            "g2p": g2p,
            "lexicon": lexicon,
            "symbol_natural": g2p.get("symbolNatural", {}),
            "symbol_stretch": g2p.get("symbolStretch", {}),
            "alphabet": alphabet,
        }
    return _FRONTEND_DATA


def _split_ipa_symbols(text: str, alphabet: list[str]) -> list[str]:
    result: list[str] = []
    index = 0
    while index < len(text):
        for symbol in alphabet:
            if symbol and text.startswith(symbol, index):
                result.append(symbol)
                index += len(symbol)
                break
        else:
            result.append(text[index])
            index += 1
    return result


def _specs_from_phoneme_fields(
    fields: dict[str, str], data: dict[str, Any]
) -> list[dict[str, Any]]:
    symbol_natural = data["symbol_natural"]
    symbol_stretch = data["symbol_stretch"]
    alphabet = data["alphabet"]

    def natural(symbol: str, default: float) -> float:
        return float(symbol_natural.get(symbol, default))

    def stretch(symbol: str, default: float) -> float:
        return float(symbol_stretch.get(symbol, default))

    specs: list[dict[str, Any]] = []
    onset = (fields.get("onset") or "").strip() or (
        fields.get("left_aux") or ""
    ).strip()
    if onset:
        specs.append(
            {
                "sym": onset,
                "role": "O",
                "natural": natural(onset, 0.07),
                "stretch": stretch(onset, 0.0),
            }
        )
    for symbol in _split_ipa_symbols(fields.get("nucleus") or "", alphabet):
        specs.append(
            {
                "sym": symbol,
                "role": "N",
                "natural": natural(symbol, 0.1),
                "stretch": stretch(symbol, 1.0),
            }
        )
    coda = (fields.get("coda") or "").strip() + (fields.get("right_aux") or "").strip()
    if coda:
        coda_symbols = _split_ipa_symbols(coda, alphabet)
        specs.append(
            {
                "sym": coda,
                "role": "C",
                "natural": sum(natural(symbol, 0.07) for symbol in coda_symbols),
                "stretch": max(stretch(symbol, 0.0) for symbol in coda_symbols),
            }
        )
    return specs


def _phoneme_specs_for_note(
    lyric: str, fields: dict[str, str], data: dict[str, Any]
) -> list[dict[str, Any]]:
    """Automatic lexicon/G2P specs first, phoneme fields as fallback.

    This mirrors the frontend algorithm moved out of the backend: the backend
    only receives the resulting phoneme specs.
    """
    g2p = data["g2p"]
    lexicon = data["lexicon"]
    pinyins = lexicon.get(lyric)
    if isinstance(pinyins, list) and pinyins:
        syllable = g2p.get("syllables", {}).get(pinyins[0])
        if isinstance(syllable, dict):
            specs: list[dict[str, Any]] = []
            syms = syllable.get("syms") or []
            roles = syllable.get("roles") or []
            for index, symbol in enumerate(syms):
                role_name = roles[index] if index < len(roles) else None
                role = {"Onset": "O", "Nucleus": "N", "Coda": "C"}.get(role_name)
                if role is None:
                    continue
                spec: dict[str, Any] = {"sym": str(symbol), "role": role}
                symbol_natural = data["symbol_natural"]
                symbol_stretch = data["symbol_stretch"]
                if symbol in symbol_natural:
                    spec["natural"] = float(symbol_natural[symbol])
                if symbol in symbol_stretch:
                    spec["stretch"] = float(symbol_stretch[symbol])
                specs.append(spec)
            return specs
    return _specs_from_phoneme_fields(fields, data)


@dataclass
class ProjectPlan:
    source: Path
    total_samples: int
    requests: list[dict[str, Any]]
    warnings: list[str]


def _number(value: Any, default: float = 0.0) -> float:
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        result = float(value)
        if math.isfinite(result):
            return result
    return default


def _truthy(value: Any) -> bool:
    return value is True


def _tone_signature(tone: dict[str, Any]) -> str:
    payload = {
        "名称": tone.get("名称"),
        "身高": tone.get("身高"),
        "共振峰宽度": tone.get("共振峰宽度"),
        "高阶共振峰频谱位置": tone.get("高阶共振峰频谱位置"),
        "保留低倍频": tone.get("保留低倍频"),
        "第一倍频振幅": tone.get("第一倍频振幅"),
        "第二倍频振幅": tone.get("第二倍频振幅"),
        "滤波跟随频率": tone.get("滤波跟随频率"),
        "滤波": tone.get("滤波"),
        "音色": tone.get("音色"),
    }
    encoded = json.dumps(payload, ensure_ascii=False, sort_keys=True)
    return hashlib.sha256(encoded.encode("utf-8")).hexdigest()


def _resolve_tone(
    project: dict[str, Any], row: dict[str, Any]
) -> dict[str, Any] | None:
    tones = project.get("音色")
    if not isinstance(tones, list) or not tones:
        return None
    names = row.get("角色")
    wanted = ""
    if isinstance(names, list) and names:
        wanted = str(names[0] or "").strip()
    if wanted:
        for tone in tones:
            if isinstance(tone, dict) and str(tone.get("名称") or "").strip() == wanted:
                return tone
    first = tones[0]
    return first if isinstance(first, dict) else None


def _voice_params(tone: dict[str, Any]) -> dict[str, Any]:
    return {
        "formant_width": _number(tone.get("共振峰宽度"), 3.0),
        "high_formant_shift": _number(tone.get("高阶共振峰频谱位置"), -0.2),
        "height": _number(tone.get("身高"), 150.0),
        "preserve_low_harmonics": _truthy(tone.get("保留低倍频")),
        "first_harmonic_gain": _number(tone.get("第一倍频振幅"), 1.0),
        "second_harmonic_gain": _number(tone.get("第二倍频振幅"), 1.0),
        "filter_follows_frequency": _truthy(tone.get("滤波跟随频率")),
    }


def _eval_filter_point(point: dict[str, Any], x: float) -> float:
    start = _number(point.get("m开始x"))
    peak = _number(point.get("m峰的x"))
    end = _number(point.get("m结束x"))
    if x <= start or x >= end:
        return 0.0
    if x <= peak:
        span = peak - start
        t = 0.0 if abs(span) < 1e-12 else -math.pi * (peak - x) / span
        sharp = _number(point.get("m左尖锐"), 1.0)
    else:
        span = end - peak
        t = 0.0 if abs(span) < 1e-12 else math.pi * (x - peak) / span
        sharp = _number(point.get("m右尖锐"), 1.0)
    value = (1.0 + math.cos(t)) * 0.5
    value = math.pow(max(0.0, value), sharp)
    value *= _number(point.get("m峰值"))
    if not _truthy(point.get("m增加")):
        value = -value
    return value


def _eval_filter(filter_json: dict[str, Any], x: float) -> float:
    total = 0.0
    points = filter_json.get("控制点数组")
    if not isinstance(points, list):
        return total
    for point in points:
        if not isinstance(point, dict):
            continue
        if _number(point.get("m开始x")) <= x <= _number(point.get("m结束x")):
            total += _eval_filter_point(point, x)
    return total


def _timbre_filter(tone: dict[str, Any]) -> Any:
    filter_json = tone.get("滤波")
    if not isinstance(filter_json, dict):
        return None
    points = filter_json.get("控制点数组")
    if not isinstance(points, list) or not points:
        return None
    if _truthy(tone.get("滤波跟随频率")):
        converted = []
        for point in points:
            if not isinstance(point, dict):
                continue
            converted.append(
                {
                    "start_x": _number(point.get("m开始x")),
                    "peak_x": _number(point.get("m峰的x")),
                    "end_x": _number(point.get("m结束x")),
                    "left_sharp": _number(point.get("m左尖锐"), 1.0),
                    "right_sharp": _number(point.get("m右尖锐"), 1.0),
                    "peak": _number(point.get("m峰值")),
                    "increase": _truthy(point.get("m增加")),
                }
            )
        return {"harmonic": True, "points": converted}
    gains = []
    for band in range(1000):
        x = 8.0 * (band + 0.5)
        gains.append(1.0 + _eval_filter(filter_json, x))
    return gains


def _note_lyric(note: dict[str, Any], syllable: dict[str, Any]) -> str:
    for value in (
        syllable.get("音符显示"),
        note.get("原文"),
        syllable.get("原文"),
        note.get("歌词"),
    ):
        text = str(value or "").strip()
        if text:
            return text
    return ""


def _volume_envelope_anchors(envelope: Any) -> list[dict[str, float]]:
    if not isinstance(envelope, dict):
        return []

    def num(key: str) -> float:
        return _number(envelope.get(key))

    return [
        {
            "x": num("开始位置x"),
            "y": num("开始位置y"),
            "left_dx": 0.0,
            "left_dy": 0.0,
            "right_dx": num("开始方向相对x"),
            "right_dy": num("开始方向相对y"),
        },
        {
            "x": num("中间位置x"),
            "y": num("中间位置y"),
            "left_dx": num("中间左方向相对x"),
            "left_dy": num("中间左方向相对y"),
            "right_dx": num("中间右方向相对x"),
            "right_dy": num("中间右方向相对y"),
        },
        {
            "x": num("结束位置x"),
            "y": num("结束位置y"),
            "left_dx": num("结束方向相对x"),
            "left_dy": num("结束方向相对y"),
            "right_dx": 0.0,
            "right_dy": 0.0,
        },
    ]


def _baked_segment(segment: dict[str, Any]) -> dict[str, Any]:
    result: dict[str, Any] = {
        "start_key": str(segment.get("开始音标") or ""),
        "end_key": str(segment.get("结束音标") or ""),
        "type": _stage_type_name(str(segment.get("类型") or "")),
        "duration": _number(segment.get("持续时间")),
        "continues": _truthy(segment.get("继续")),
        "to_continue": _truthy(segment.get("待续")),
    }
    numeric_fields = {
        "clear_duration": "清擦音实际长度",
        "pre_voiced_duration": "浊辅音前声带音实际长度",
        "start_control_time": "开始控制点时间",
        "start_control_freq": "开始控制点频率",
        "end_control_time": "结束控制点时间",
        "end_control_freq": "结束控制点频率",
        "start_influence": "开始音标_非音节性被影响的程度",
        "end_influence": "结束音标_非音节性被影响的程度",
    }
    for out_key, source_key in numeric_fields.items():
        value = segment.get(source_key)
        if isinstance(value, (int, float)) and not isinstance(value, bool):
            number = float(value)
            if math.isfinite(number):
                result[out_key] = number
    for out_key, source_key in {
        "start_influencer": "开始音标_非音节性的影响者",
        "end_influencer": "结束音标_非音节性的影响者",
    }.items():
        value = segment.get(source_key)
        if isinstance(value, str):
            result[out_key] = value
    anchors = _volume_envelope_anchors(segment.get("音量包络"))
    if anchors:
        result["volume_envelope"] = anchors
    return result


def _row_notes(
    row_index: int,
    row_start_seconds: float,
    row: dict[str, Any],
    beat_seconds: float,
) -> tuple[
    list[dict[str, Any]],
    dict[str, Any],
    dict[str, Any],
    dict[str, Any],
    dict[str, Any],
]:
    notes_out: list[dict[str, Any]] = []
    following: dict[str, Any] = {}
    core_continuations: dict[str, Any] = {}
    baked_stages: dict[str, Any] = {}
    phoneme_specs: dict[str, Any] = {}
    notes = row.get("音符")
    if not isinstance(notes, list):
        return notes_out, following, core_continuations, baked_stages, phoneme_specs
    frontend_data = _frontend_data()
    put_clear = _truthy(row.get("当前音节开始的清擦音放在前面的音节"))
    cursor = 0.0
    for note_index, note in enumerate(notes):
        if not isinstance(note, dict):
            continue
        duration_beats = max(0.0, _number(note.get("时长")))
        duration_seconds = duration_beats * beat_seconds
        start_seconds = row_start_seconds + cursor
        cursor += duration_seconds
        syllable = note.get("音节发音")
        if not isinstance(syllable, dict):
            syllable = {}
        is_rest = _truthy(syllable.get("休止符")) or _truthy(note.get("休止符"))
        lyric = _note_lyric(note, syllable)
        if is_rest or not lyric or duration_seconds <= 0.0:
            continue
        note_id = f"r{row_index}_n{note_index}"
        parsed_note: dict[str, Any] = {
            "id": note_id,
            "lyric": lyric,
            "midi": _number(note.get("音高"), 60.0),
            "start_seconds": start_seconds,
            "end_seconds": start_seconds + duration_seconds,
            "transition_left_seconds": max(0.0, _number(note.get("左侧过度时长"))),
            "transition_right_seconds": max(0.0, _number(note.get("右侧过度时长"))),
            "attack_seconds": max(
                0.0,
                _number(note.get("左侧吐字建立耗时"), DEFAULT_EDGE_SECONDS),
            ),
            "release_seconds": max(
                0.0,
                _number(note.get("右侧吐字消失耗时"), DEFAULT_EDGE_SECONDS),
            ),
            "put_clear_in_previous_note": put_clear,
            "coda_stage": bool(str(syllable.get("右核心辅音") or "")),
        }
        early_end_seconds = max(0.0, _number(note.get("右侧吐字提前结束")))
        if early_end_seconds > 0.0:
            parsed_note["early_end_seconds"] = early_end_seconds
        notes_out.append(parsed_note)
        fields = {
            "onset": str(syllable.get("左核心辅音") or ""),
            "nucleus": str(syllable.get("核心元音") or ""),
            "coda": str(syllable.get("右核心辅音") or ""),
            "left_aux": str(syllable.get("左附属辅音") or ""),
            "right_aux": str(syllable.get("右附属辅音") or ""),
        }
        phoneme_specs[note_id] = _phoneme_specs_for_note(lyric, fields, frontend_data)

        detail = syllable.get("发音详细参数")
        if isinstance(detail, dict):
            segments = detail.get("核心发音小段数组")
            core = None
            if isinstance(segments, list) and segments:
                for segment in segments:
                    if (
                        isinstance(segment, dict)
                        and segment.get("类型") == "普通声带音"
                    ):
                        core = segment
                        break
                if core is None and isinstance(segments[0], dict):
                    core = segments[0]
                baked_stages[note_id] = {
                    "core": [
                        _baked_segment(segment)
                        for segment in segments
                        if isinstance(segment, dict)
                    ]
                }
            if isinstance(core, dict):
                core_continuations[note_id] = {
                    "from_left": _truthy(core.get("继续")),
                    "to_right": _truthy(core.get("待续")),
                }
            transition = detail.get("后面的音节过度发音小段")
            if isinstance(transition, dict):
                following[note_id] = {
                    "enabled": _truthy(transition.get("用于过度时使能")),
                    "duration": _number(transition.get("持续时间")),
                    "continues_from_left": _truthy(transition.get("继续")),
                    "continues_to_right": _truthy(transition.get("待续")),
                    "start_key": str(transition.get("开始音标") or ""),
                    "end_key": str(transition.get("结束音标") or ""),
                }
    return (
        notes_out,
        following,
        core_continuations,
        baked_stages,
        phoneme_specs,
    )


def _row_techniques(
    row_start_seconds: float, row: dict[str, Any], beat_seconds: float
) -> list[dict[str, Any]]:
    techniques_out: list[dict[str, Any]] = []
    techniques = row.get("技巧")
    if not isinstance(techniques, list):
        return techniques_out
    for technique in techniques:
        if not isinstance(technique, dict):
            continue
        kind = str(technique.get("类型") or "")
        if not kind:
            continue
        increase = technique.get("频率增加")
        if increase is None:
            increase = technique.get("强度增加")
        peak_seconds = technique.get("峰的时间")
        if peak_seconds is None:
            peak_seconds = technique.get("开始")
        techniques_out.append(
            {
                "type": kind,
                "start": row_start_seconds + _number(technique.get("开始")),
                "end": row_start_seconds + _number(technique.get("结束")),
                "peak": _number(technique.get("峰值")),
                "rate": _number(technique.get("颤音速度")),
                "phase": _number(technique.get("颤音相位")),
                "sharp": _number(technique.get("峰尖锐")),
                "peak_at": row_start_seconds + _number(peak_seconds),
                "increase": _truthy(increase),
                "sine_ratio": max(
                    0.0, min(1.0, _number(technique.get("颤音正弦比例")))
                ),
            }
        )
    return techniques_out


def _fallback_timbre() -> tuple[dict[str, Any], dict[str, Any]]:
    curve = {
        "min_value": 0,
        "max_value": 1,
        "points": [{"harmonic": 1, "value": 0.5}],
    }
    frequency = {
        "min_value": -0.15,
        "max_value": 0.15,
        "points": [{"harmonic": 1, "min_value": -0.01, "max_value": 0.01}],
    }
    timbre = {
        "amplitude": curve,
        "amplitude_speed": {
            "min_value": 0,
            "max_value": 10,
            "points": [{"harmonic": 1, "value": 0.2}],
        },
        "amplitude_random": {
            "min_value": -1,
            "max_value": 1,
            "points": [{"harmonic": 1, "value": 0.5}],
        },
        "frequency": frequency,
        "frequency_speed": {
            "min_value": 0,
            "max_value": 10,
            "points": [{"harmonic": 1, "value": 0.2}],
        },
        "frequency_random": {
            "min_value": -1,
            "max_value": 1,
            "points": [{"harmonic": 1, "value": 0.5}],
        },
    }
    voice = {
        "formant_width": 3.0,
        "high_formant_shift": -0.2,
        "height": 150.0,
        "preserve_low_harmonics": False,
        "first_harmonic_gain": 1.0,
        "second_harmonic_gain": 1.0,
        "filter_follows_frequency": False,
    }
    return timbre, voice


def interpret_project(
    project_path: Path,
    total_samples_limit: int | None = None,
) -> ProjectPlan:
    raw = project_path.read_text(encoding="utf-8-sig")
    project = json.loads(raw)
    rows = project.get("声乐曲")
    if not isinstance(rows, list):
        raise TypeError(f"{project_path}: missing 声乐曲 array")
    warnings: list[str] = []
    row_infos: list[dict[str, Any]] = []
    cursor_samples = 0
    base_start_samples = 0
    for row_index, row in enumerate(rows):
        if not isinstance(row, dict):
            continue
        bpm = _number(row.get("每分钟拍数"), DEFAULT_BPM)
        if bpm <= 0.0:
            bpm = DEFAULT_BPM
        beat_seconds = 60.0 / bpm
        notes = row.get("音符")
        if not isinstance(notes, list):
            notes = []
        total_beats = sum(
            max(0.0, _number(note.get("时长")))
            for note in notes
            if isinstance(note, dict)
        )
        row_samples = round(total_beats * beat_seconds * SAMPLE_RATE)
        follow = _truthy(row.get("跟随上一行一起播放"))
        if follow:
            start_samples = base_start_samples
        else:
            start_samples = cursor_samples
            base_start_samples = start_samples
            cursor_samples += row_samples
        row_infos.append(
            {
                "index": row_index,
                "row": row,
                "beat_seconds": beat_seconds,
                "row_samples": row_samples,
                "start_samples": start_samples,
                "follow": follow,
            }
        )
    total_samples = cursor_samples
    if total_samples <= 0:
        total_samples = 16000
    if total_samples_limit is not None and total_samples_limit > 0:
        total_samples = min(total_samples, total_samples_limit)
    total_seconds = total_samples / float(SAMPLE_RATE)
    lanes: list[dict[str, Any]] = []
    for info in row_infos:
        row = info["row"]
        if _truthy(row.get("纯音乐")):
            continue
        tone = _resolve_tone(project, row)
        if tone is None:
            warnings.append(f"row {info['index']}: no tone, using fallback timbre")
            timbre, voice = _fallback_timbre()
            signature = FALLBACK_TIMBRE_KEY
            tone_name = ""
        else:
            raw_timbre = tone.get("音色")
            if not isinstance(raw_timbre, dict):
                warnings.append(
                    f"row {info['index']}: tone {tone.get('名称')!r} has no 音色 curves, using fallback"
                )
                timbre, voice = _fallback_timbre()
                signature = FALLBACK_TIMBRE_KEY
                tone_name = str(tone.get("名称") or "")
            else:
                timbre = _convert_timbre_curves(raw_timbre)
                voice = _voice_params(tone)
                signature = _tone_signature(tone)
                tone_name = str(tone.get("名称") or "")
        start_seconds = info["start_samples"] / float(SAMPLE_RATE)
        (
            row_notes,
            following,
            core,
            baked_stages,
            phoneme_specs,
        ) = _row_notes(info["index"], start_seconds, row, info["beat_seconds"])
        if not row_notes:
            continue
        techniques = _row_techniques(start_seconds, row, info["beat_seconds"])
        row_end_seconds = start_seconds + info["row_samples"] / float(SAMPLE_RATE)
        lane = None
        for candidate in lanes:
            if (
                candidate["signature"] == signature
                and start_seconds >= candidate["end_seconds"] - 1e-9
            ):
                lane = candidate
                break
        if lane is None:
            lane = {
                "signature": signature,
                "tone_name": tone_name,
                "voice": voice,
                "timbre": timbre,
                "timbre_filter": _timbre_filter(tone) if tone is not None else None,
                "notes": [],
                "techniques": [],
                "following_transitions": {},
                "core_continuations": {},
                "baked_stages": {},
                "phoneme_specs": {},
                "end_seconds": row_end_seconds,
            }
            lanes.append(lane)
        lane["notes"].extend(row_notes)
        lane["techniques"].extend(techniques)
        lane["following_transitions"].update(following)
        lane["core_continuations"].update(core)
        lane["baked_stages"].update(baked_stages)
        lane["phoneme_specs"].update(phoneme_specs)
        lane["end_seconds"] = max(lane["end_seconds"], row_end_seconds)
    requests: list[dict[str, Any]] = []
    for lane in lanes:
        notes_sorted = sorted(lane["notes"], key=lambda note: note["start_seconds"])
        requests.append(
            {
                "format": "supercharm-synthesis-request-v1",
                "sample_rate": SAMPLE_RATE,
                "total_seconds": total_seconds,
                "notes": notes_sorted,
                "voice": lane["voice"],
                "timbre": lane["timbre"],
                "timbre_filter": lane["timbre_filter"],
                "techniques": lane["techniques"],
                "clear_consonant_gain": 1.0,
                "following_transitions": lane["following_transitions"],
                "core_continuations": lane["core_continuations"],
                "baked_stages": lane["baked_stages"],
                "phoneme_specs": lane["phoneme_specs"],
            }
        )
    return ProjectPlan(
        source=project_path,
        total_samples=total_samples,
        requests=requests,
        warnings=warnings,
    )
