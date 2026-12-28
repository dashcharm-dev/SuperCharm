"""Render .dsc regression corpus through the SuperCharm backend."""

from __future__ import annotations

import argparse
import array
import concurrent.futures
import io
import json
import math
import os
import shutil
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request
import wave
from pathlib import Path
from typing import Any

from note_audit import quiet_notes
from dsc_interpreter import SAMPLE_RATE, ProjectPlan, interpret_project

TOKEN = "project-regression-secret"
# All requests target the test daemon on loopback.
LOCAL_HTTP = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return int(sock.getsockname()[1])


def wait_for_port(
    port: int, process: subprocess.Popen[bytes], timeout: float = 15.0
) -> None:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if process.poll() is not None:
            detail = ""
            if process.stderr is not None:
                detail = process.stderr.read().decode(errors="replace").strip()
            message = f"daemon exited early with code {process.returncode}"
            if detail:
                message += f": {detail}"
            raise RuntimeError(message)
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                return
        except OSError:
            time.sleep(0.1)
    raise RuntimeError(f"daemon did not start listening on port {port}")


def start_daemon(
    exe: Path,
    voicebank: Path,
    device: str,
    port: int,
    env: dict[str, str],
    workers: int,
) -> subprocess.Popen[bytes]:
    command = [
        str(exe),
        "--backend-daemon",
        "--host",
        "127.0.0.1",
        "--port",
        str(port),
        "--device",
        device,
        "--voicebank",
        str(voicebank),
        "--workers-per-device",
        str(max(1, min(workers, 64))),
    ]
    process = subprocess.Popen(
        command, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE
    )
    wait_for_port(port, process)
    return process


def stop_daemon(process: subprocess.Popen[bytes] | None) -> None:
    if process is None or process.poll() is not None:
        return
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=5)


def list_devices(exe: Path, env: dict[str, str]) -> tuple[str, list[str]]:
    result = subprocess.run(
        [str(exe), "--list-devices"],
        env=env,
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        raise RuntimeError(f"--list-devices failed: {result.stderr}")
    backend = ""
    devices: list[str] = []
    for line in result.stdout.splitlines():
        if line.startswith("active gpu backend:"):
            backend = line.split(":", 1)[1].strip()
        stripped = line.strip()
        if stripped.startswith(("gpu:", "cpu:")):
            devices.append(stripped.split()[0])
        elif stripped == "cpu":
            devices.append("cpu:0")
    return backend, devices


def http_post_wav(
    port: int, token: str, payload: bytes, timeout: float = 600.0
) -> bytes:
    request = urllib.request.Request(
        f"http://127.0.0.1:{port}/v1/synthesize",
        data=payload,
        headers={
            "Authorization": f"Bearer {token}",
            "Content-Type": "application/json",
        },
        method="POST",
    )
    try:
        with LOCAL_HTTP.open(request, timeout=timeout) as response:
            return response.read()
    except urllib.error.HTTPError as error:
        body = error.read().decode(errors="replace")
        raise RuntimeError(f"HTTP synthesis failed ({error.code}): {body}") from error


def run_cli_request(
    exe: Path,
    voicebank: Path,
    device: str,
    request: dict[str, Any],
    env: dict[str, str],
) -> bytes:
    payload = json.dumps(request, ensure_ascii=False).encode("utf-8")
    command = [
        str(exe),
        "--synthesize",
        "--voicebank",
        str(voicebank),
        "--device",
        device,
        "--output",
        "-",
    ]
    result = subprocess.run(
        command, input=payload, env=env, capture_output=True, check=False
    )
    if result.returncode != 0:
        detail = result.stderr.decode(errors="replace").strip()
        raise RuntimeError(f"CLI synthesis failed ({result.returncode}): {detail}")
    return result.stdout


def run_client_request(
    exe: Path, port: int, request: dict[str, Any], env: dict[str, str]
) -> bytes:
    payload = json.dumps(request, ensure_ascii=False).encode("utf-8")
    command = [
        str(exe),
        "--client",
        "--host",
        "127.0.0.1",
        "--port",
        str(port),
        "--output",
        "-",
    ]
    result = subprocess.run(
        command, input=payload, env=env, capture_output=True, check=False
    )
    if result.returncode != 0:
        detail = result.stderr.decode(errors="replace").strip()
        raise RuntimeError(f"client synthesis failed ({result.returncode}): {detail}")
    return result.stdout


def read_wav_samples(data: bytes) -> array.array:
    with wave.open(io.BytesIO(data), "rb") as audio:
        if audio.getnchannels() != 1 or audio.getsampwidth() != 2:
            raise RuntimeError("expected 16-bit mono WAV")
        if audio.getframerate() != SAMPLE_RATE:
            raise RuntimeError(f"unexpected sample rate {audio.getframerate()}")
        frames = audio.readframes(audio.getnframes())
    samples = array.array("h")
    samples.frombytes(frames)
    if sys.byteorder != "little":
        samples.byteswap()
    return samples


def write_wav_samples(path: Path, samples: list[int] | array.array) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    out = array.array("h", samples)
    if sys.byteorder != "little":
        out.byteswap()
    with wave.open(str(path), "wb") as audio:
        audio.setnchannels(1)
        audio.setsampwidth(2)
        audio.setframerate(SAMPLE_RATE)
        audio.writeframes(out.tobytes())


def wav_bytes_from_samples(samples: list[int] | array.array) -> bytes:
    out = array.array("h", samples)
    if sys.byteorder != "little":
        out.byteswap()
    buffer = io.BytesIO()
    with wave.open(buffer, "wb") as audio:
        audio.setnchannels(1)
        audio.setsampwidth(2)
        audio.setframerate(SAMPLE_RATE)
        audio.writeframes(out.tobytes())
    return buffer.getvalue()


def _curve(effect: dict[str, Any], seconds: float) -> float:
    start, peak, end = effect["start"], effect["peak_at"], effect["end"]
    if not start < seconds < end:
        return 0.0
    span = peak - start if seconds <= peak else end - peak
    if abs(span) < 1e-12:
        return 0.0
    angle = math.pi * (seconds - peak) / span
    return ((1 + math.cos(angle)) / 2) ** effect["sharp"] * effect["peak"]


def _sample(seconds: float) -> int:
    return math.floor(seconds * SAMPLE_RATE + 0.5)


def _process_row(samples, lane):
    # Match exportChain.ts: amplitude first, then independent echo taps from
    # the same post-envelope source. Echo tails stop at the row boundary.
    source = array.array("d", (x / 32767 * lane["volume"] for x in samples))
    for effect in lane["techniques"]:
        if effect["type"] != "amplitude":
            continue
        direction = -1 if effect["strength_increase"] is False else 1
        first = max(0, _sample(effect["start"]))
        stop = min(len(source), _sample(effect["end"]) + 1)
        for i in range(first, stop):
            source[i] *= 1 + direction * _curve(effect, i / SAMPLE_RATE)
    out = source[:]
    for effect in lane["techniques"]:
        if effect["type"] != "echo":
            continue
        seconds = effect["echo_delay_seconds"]
        delay = _sample(seconds)
        if delay <= 0:
            continue
        taps = math.floor(effect["echo_duration_seconds"] / seconds + 0.5)
        first = max(0, _sample(effect["start"]))
        stop = min(len(source), _sample(effect["end"]) + 1)
        for i in range(first, stop):
            value = source[i] * _curve(effect, i / SAMPLE_RATE)
            for tap in range(1, taps + 1):
                target = i + tap * delay
                if target >= len(out):
                    break
                out[target] += value * (1 - tap / (taps + 1))
    return out


def _pcm16(value: float) -> int:
    knee = 0.95
    if abs(value) > knee:
        width = 1 - knee
        value = math.copysign(1 - width * math.exp(-(abs(value) - knee) / width), value)
    return int(value * 32767)


def mix_tracks(
    tracks: list[bytes], plan: ProjectPlan, findings: list[dict] | None = None
) -> bytes:
    mixed = array.array("d", [0]) * plan.total_samples
    for lane, track in zip(plan.row_lanes, tracks, strict=True):
        samples = read_wav_samples(track)
        if findings is not None and lane["volume"] > 0:
            request = plan.requests[lane["request_index"]]
            for item in quiet_notes(request, samples):
                findings.append({"row": lane["row_index"] + 1, **item})
        if len(samples) != lane["row_samples"]:
            raise RuntimeError(
                f"{plan.source} row {lane['row_index']}: got {len(samples)} samples, expected {lane['row_samples']}"
            )
        start = lane["start_sample"]
        if start >= len(mixed):
            continue
        for i, value in enumerate(_process_row(samples[: len(mixed) - start], lane)):
            mixed[start + i] += value
    return wav_bytes_from_samples(array.array("h", map(_pcm16, mixed)))


def render_request(
    request: dict[str, Any],
    path_name: str,
    exe: Path,
    voicebank: Path,
    device: str,
    daemon_port: int | None,
    env: dict[str, str],
) -> bytes:
    if path_name == "cli":
        return run_cli_request(exe, voicebank, device, request, env)
    if path_name == "http":
        assert daemon_port is not None
        payload = json.dumps(request, ensure_ascii=False).encode("utf-8")
        return http_post_wav(daemon_port, TOKEN, payload)
    if path_name == "client":
        assert daemon_port is not None
        return run_client_request(exe, daemon_port, request, env)
    raise RuntimeError(f"unknown path {path_name}")


def max_sample_diff(left: bytes, right: bytes) -> int:
    a = read_wav_samples(left)
    b = read_wav_samples(right)
    if len(a) != len(b):
        return 32768
    return max((abs(x - y) for x, y in zip(a, b)), default=0)


def discover_projects(projects_dir: Path) -> list[Path]:
    return sorted(path for path in projects_dir.rglob("*.dsc") if path.is_file())


def submit_batch(
    plans: list[ProjectPlan],
    path_name: str,
    exe: Path,
    voicebank: Path,
    device: str,
    daemon_port: int | None,
    env: dict[str, str],
    jobs: int,
) -> dict[tuple[int, int], bytes]:
    tasks: list[tuple[int, int, dict[str, Any]]] = []
    for plan_index, plan in enumerate(plans):
        for request_index, request in enumerate(plan.requests):
            tasks.append((plan_index, request_index, request))
    results: dict[tuple[int, int], bytes] = {}
    if jobs <= 1 or len(tasks) <= 1:
        for plan_index, request_index, request in tasks:
            results[(plan_index, request_index)] = render_request(
                request,
                path_name,
                exe,
                voicebank,
                device,
                daemon_port,
                env,
            )
        return results
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as executor:
        pending = {
            executor.submit(
                render_request,
                request,
                path_name,
                exe,
                voicebank,
                device,
                daemon_port,
                env,
            ): (plan_index, request_index)
            for plan_index, request_index, request in tasks
        }
        for future in concurrent.futures.as_completed(pending):
            results[pending[future]] = future.result()
    return results


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", required=True)
    parser.add_argument("--voicebank", required=True)
    parser.add_argument("--projects-dir", required=True)
    parser.add_argument("--output-dir", required=True)
    parser.add_argument(
        "--paths",
        default="cli",
        help="comma-separated synthesis paths: cli,http,client",
    )
    parser.add_argument(
        "--audit-notes", action="store_true",
        help="write advisory quiet-notes.json in the output directory",
    )
    parser.add_argument("--match", default="")
    parser.add_argument("--limit", type=int, default=0)
    parser.add_argument(
        "--device",
        action="append",
        default=[],
        help="device(s) to test; default auto-selects CPU and available GPUs",
    )
    parser.add_argument(
        "--clean-output",
        action="store_true",
        help="remove --output-dir before rendering",
    )
    parser.add_argument(
        "--no-gpu-compare",
        action="store_true",
        help="only run the CPU device even when a GPU is available",
    )
    parser.add_argument(
        "--max-samples",
        type=int,
        default=0,
        help="truncate each project for quick development checks",
    )
    parser.add_argument(
        "--jobs",
        type=int,
        default=1,
        help="concurrent requests per daemon device (also sizes daemon workers)",
    )
    parser.add_argument(
        "--batch-size",
        type=int,
        default=8,
        help="projects submitted together so identical timbres and GPUs can batch",
    )
    parser.add_argument(
        "--shard-index",
        type=int,
        default=0,
        help="zero-based shard index for splitting the project list across CI jobs",
    )
    parser.add_argument(
        "--shard-count",
        type=int,
        default=1,
        help="number of shards for splitting the project list across CI jobs",
    )
    args = parser.parse_args()
    if args.shard_count < 1 or not (0 <= args.shard_index < args.shard_count):
        parser.error(
            "require --shard-count >= 1 and 0 <= --shard-index < --shard-count"
        )

    exe = Path(args.exe).resolve()
    voicebank = Path(args.voicebank).resolve()
    projects_dir = Path(args.projects_dir).resolve()
    output_dir = Path(args.output_dir).resolve()
    paths = [part.strip() for part in args.paths.split(",") if part.strip()]
    for path_name in paths:
        if path_name not in {"cli", "http", "client"}:
            parser.error(f"unknown path in --paths: {path_name}")
    jobs = max(1, args.jobs)
    batch_size = max(1, args.batch_size)
    if args.clean_output and (
        output_dir == projects_dir or projects_dir in output_dir.parents
    ):
        parser.error("--output-dir must be outside --projects-dir with --clean-output")

    env = os.environ.copy()
    env["SUPERCHARM_AUTH_TOKEN"] = TOKEN
    if args.device:
        if "auto" in args.device:
            if len(args.device) != 1:
                parser.error("--device auto cannot be combined with other devices")
            _, available = list_devices(exe, env)
            gpus = [device for device in available if device.startswith("gpu:")]
            cpu = [device for device in available if device.startswith("cpu:")]
            if not cpu:
                cpu = ["cpu:0"]
            devices = (gpus or cpu)[:1]
        else:
            devices = args.device
    else:
        _, available = list_devices(exe, env)
        cpu = [device for device in available if device.startswith("cpu:")]
        gpus = [device for device in available if device.startswith("gpu:")]
        if not cpu:
            cpu = ["cpu:0"]
        if gpus and not args.no_gpu_compare:
            devices = cpu[:1] + gpus
        else:
            devices = cpu[:1]

    if args.clean_output and output_dir.exists():
        shutil.rmtree(output_dir)

    projects = discover_projects(projects_dir)
    if args.match:
        projects = [path for path in projects if args.match in str(path)]
    if args.limit > 0:
        projects = projects[: args.limit]
    if args.shard_count > 1:
        projects = [
            path
            for index, path in enumerate(projects)
            if index % args.shard_count == args.shard_index
        ]
    if not projects:
        print(f"no .dsc projects found under {projects_dir}", file=sys.stderr)
        return 1

    print(f"devices: {', '.join(devices)}")
    print(f"paths: {', '.join(paths)}")
    print(f"projects: {len(projects)}")
    if args.shard_count > 1:
        print(f"shard: {args.shard_index + 1}/{args.shard_count}")
    daemons: dict[str, tuple[int, subprocess.Popen[bytes]]] = {}
    try:
        if any(path != "cli" for path in paths):
            for device in devices:
                port = free_port()
                process = start_daemon(
                    exe,
                    voicebank,
                    device,
                    port,
                    env,
                    max(2, jobs),
                )
                daemons[device] = (port, process)
                print(f"daemon ready for {device} on port {port}")

        timings = {
            device: {path_name: 0.0 for path_name in paths} for device in devices
        }
        report = []
        completed = 0
        for batch_start in range(0, len(projects), batch_size):
            batch: list[ProjectPlan] = []
            for project in projects[batch_start : batch_start + batch_size]:
                try:
                    plan = interpret_project(
                        project,
                        args.max_samples if args.max_samples > 0 else None,
                    )
                except Exception as error:
                    raise RuntimeError(
                        f"failed to interpret {project}: {error}"
                    ) from error
                for warning in plan.warnings:
                    print(f"warning: {project.name}: {warning}")
                batch.append(plan)

            expected: list[bytes | None] = [None] * len(batch)
            expected_labels: list[str] = [""] * len(batch)
            for device in devices:
                port = daemons.get(device, (None, None))[0]
                for path_name in paths:
                    started = time.monotonic()
                    results = submit_batch(
                        batch,
                        path_name,
                        exe,
                        voicebank,
                        device,
                        port if path_name != "cli" else None,
                        env,
                        jobs,
                    )
                    timings[device][path_name] += time.monotonic() - started
                    for plan_index, plan in enumerate(batch):
                        tracks = [
                            results[(plan_index, i)] for i in range(len(plan.requests))
                        ]
                        findings = [] if args.audit_notes and expected[plan_index] is None else None
                        rendered = mix_tracks(tracks, plan, findings)
                        if findings:
                            project = str(plan.source.relative_to(projects_dir))
                            report.extend({"project": project, **item} for item in findings)
                        if expected[plan_index] is None:
                            expected[plan_index] = rendered
                            expected_labels[plan_index] = f"{device}/{path_name}"
                            out_path = output_dir / plan.source.relative_to(
                                projects_dir
                            ).with_suffix(".wav")
                            write_wav_samples(out_path, read_wav_samples(rendered))
                        else:
                            diff = max_sample_diff(expected[plan_index], rendered)
                            if diff != 0:
                                raise RuntimeError(
                                    f"output mismatch for {plan.source}: "
                                    f"{expected_labels[plan_index]} vs "
                                    f"{device}/{path_name}: max_diff={diff}"
                                )
            for plan in batch:
                completed += 1
                print(
                    f"[{completed}/{len(projects)}] "
                    f"{plan.source.relative_to(projects_dir)} "
                    f"requests={len(plan.requests)} samples={plan.total_samples}",
                    flush=True,
                )
        if len(devices) > 1:
            cpu_device = devices[0]
            for gpu_device in devices[1:]:
                for path_name in paths:
                    cpu_time = timings[cpu_device][path_name]
                    gpu_time = timings[gpu_device][path_name]
                    speedup = cpu_time / gpu_time if gpu_time > 0 else 0.0
                    print(
                        f"GPU speedup ({gpu_device} vs {cpu_device}, {path_name}): "
                        f"cpu={cpu_time:.3f}s gpu={gpu_time:.3f}s "
                        f"speedup={speedup:.3f}x"
                    )
        if len(paths) > 1:
            for device in devices:
                summary = ", ".join(
                    f"{path_name}={timings[device][path_name]:.3f}s"
                    for path_name in paths
                )
                print(f"path timings ({device}): {summary}")
        if args.audit_notes:
            target = output_dir / "quiet-notes.json"
            target.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf8")
            print(f"Advisory: {len(report)} potentially quiet notes, see {target}")
        print(f"project regression passed ({len(projects)} projects)")
        return 0
    finally:
        for _, process in daemons.values():
            stop_daemon(process)


if __name__ == "__main__":
    raise SystemExit(main())
