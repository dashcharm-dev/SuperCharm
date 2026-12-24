"""End-to-end integration tests for SuperCharm resampler and daemon modes."""

from __future__ import annotations

import json
import math
import os
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
import wave
from pathlib import Path


def write_test_wav(path: Path) -> None:
    sample_rate = 44100
    with wave.open(str(path), "wb") as audio:
        audio.setnchannels(1)
        audio.setsampwidth(2)
        audio.setframerate(sample_rate)
        frames = bytearray()
        for index in range(int(sample_rate * 0.4)):
            value = 0.5 * math.sin(2.0 * math.pi * 220.0 * index / sample_rate)
            frames.extend(struct.pack("<h", round(value * 32767.0)))
        audio.writeframes(bytes(frames))


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return int(sock.getsockname()[1])


def wait_for_port(
    port: int, process: subprocess.Popen[bytes], timeout: float = 8.0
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


def resampler_args(output: Path, input_path: Path) -> list[str]:
    return [
        "--resampler",
        str(input_path),
        str(output),
        "C4",
        "100",
        "",
        "0",
        "300",
        "20",
        "0",
        "100",
        "0",
        "!120",
        "AA#1#",
    ]


def run_resampler_client(
    exe: Path,
    port: int,
    input_path: Path,
    output: Path,
    env: dict[str, str],
    cert: Path | None = None,
) -> None:
    command = [
        str(exe),
        "--resampler",
        "--client",
        "--host",
        "127.0.0.1",
        "--port",
        str(port),
    ]
    if cert is not None:
        command += ["--tls", "--tls-cert", str(cert)]
    command += resampler_args(output, input_path)[1:]
    result = subprocess.run(
        command, env=env, capture_output=True, text=True, check=False
    )
    if result.returncode != 0:
        raise RuntimeError(
            f"resampler client failed ({result.returncode}): {result.stderr}"
        )
    if not output.exists() or output.stat().st_size < 1000:
        raise RuntimeError(f"resampler client did not write output: {output}")


def http_json(method: str, url: str, token: str, cert: Path | None, body: bytes = b""):
    headers = {"Authorization": f"Bearer {token}"}
    if body:
        headers["Content-Type"] = "application/json"
    request = urllib.request.Request(
        url, data=body if body else None, headers=headers, method=method
    )
    context = ssl.create_default_context(cafile=str(cert)) if cert is not None else None
    # Keep local requests and their bearer token off system proxies.
    opener = urllib.request.build_opener(
        urllib.request.ProxyHandler({}), urllib.request.HTTPSHandler(context=context)
    )
    try:
        with opener.open(request, timeout=5) as response:
            return response.status, response.read()
    except urllib.error.HTTPError as error:
        return error.code, error.read()


def has_builtin_tls(exe: Path) -> bool:
    result = subprocess.run(
        [str(exe), "--version"], capture_output=True, text=True, check=False
    )
    return result.returncode == 0 and "(TLS: OpenSSL)" in result.stdout


def generate_certificate(directory: Path) -> tuple[Path, Path] | None:
    openssl = shutil.which("openssl")
    if openssl is None:
        return None
    cert = directory / "cert.pem"
    key = directory / "key.pem"
    command = [
        openssl,
        "req",
        "-x509",
        "-newkey",
        "rsa:2048",
        "-nodes",
        "-keyout",
        str(key),
        "-out",
        str(cert),
        "-days",
        "1",
        "-subj",
        "/CN=localhost",
        "-addext",
        "subjectAltName=DNS:localhost,IP:127.0.0.1",
    ]
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    if result.returncode != 0:
        return None
    return cert, key


def start_daemon(
    exe: Path,
    port: int,
    env: dict[str, str],
    cert: Path | None = None,
    key: Path | None = None,
    extra_args: list[str] | None = None,
) -> subprocess.Popen[bytes]:
    command = [
        str(exe),
        "--backend-daemon",
        "--resampler-only",
        "--host",
        "127.0.0.1",
        "--port",
        str(port),
        "--device",
        "cpu:0",
    ]
    if extra_args:
        command += extra_args
    if cert is not None and key is not None:
        command += ["--tls", "--tls-cert", str(cert), "--tls-key", str(key)]
    process = subprocess.Popen(
        command,
        env=env,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
    )
    wait_for_port(port, process)
    return process


def stop_daemon(process: subprocess.Popen[bytes]) -> None:
    if process.poll() is not None:
        return
    process.terminate()
    try:
        process.wait(timeout=3)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=3)


def kill_autostarted_daemon(port: int) -> None:
    proc = Path("/proc")
    if not proc.exists():
        return
    for entry in proc.iterdir():
        if not entry.name.isdigit():
            continue
        try:
            raw = (entry / "cmdline").read_bytes()
        except OSError:
            continue
        args = [part.decode(errors="ignore") for part in raw.split(b"\0") if part]
        if (
            "--backend-daemon" in args
            and "--resampler-only" in args
            and "--port" in args
            and str(port) in args
        ):
            try:
                os.kill(int(entry.name), 15)
            except OSError:
                pass


def main() -> int:
    if len(sys.argv) != 2:
        print(
            "usage: daemon_integration_test.py <SuperCharm executable>", file=sys.stderr
        )
        return 2
    exe = Path(sys.argv[1]).resolve()
    if not exe.exists():
        print(f"SuperCharm executable not found: {exe}", file=sys.stderr)
        return 2

    with tempfile.TemporaryDirectory(prefix="supercharm-integration-") as temp_name:
        temp = Path(temp_name)
        input_wav = temp / "input.wav"
        write_test_wav(input_wav)
        local_output = temp / "local.wav"
        local = subprocess.run(
            [str(exe)] + resampler_args(local_output, input_wav),
            capture_output=True,
            text=True,
            check=False,
        )
        if local.returncode != 0:
            raise RuntimeError(f"one-shot resampler failed: {local.stderr}")
        local_bytes = local_output.read_bytes()

        bare_output = temp / "openutau-bare.wav"
        bare = subprocess.run(
            [str(exe)] + resampler_args(bare_output, input_wav)[1:],
            capture_output=True,
            text=True,
            check=False,
        )
        if bare.returncode != 0:
            raise RuntimeError(
                f"OpenUtau-style bare resampler invocation failed: {bare.stderr}"
            )
        if bare_output.read_bytes() != local_bytes:
            raise RuntimeError(
                "bare OpenUtau-style resampler output differs from --resampler output"
            )

        token = "integration-secret"
        env = os.environ.copy()
        env["SUPERCHARM_AUTH_TOKEN"] = token

        http_port = free_port()
        http_daemon = start_daemon(exe, http_port, env)
        try:
            status, body = http_json(
                "GET", f"http://127.0.0.1:{http_port}/v1/health", token, None
            )
            if status != 200 or json.loads(body).get("status") != "ok":
                raise RuntimeError(f"health check failed: {status} {body!r}")
            http_output = temp / "http.wav"
            run_resampler_client(exe, http_port, input_wav, http_output, env)
            if http_output.read_bytes() != local_bytes:
                raise RuntimeError("HTTP resampler output differs from one-shot output")
            status, body = http_json(
                "POST",
                f"http://127.0.0.1:{http_port}/v1/synthesize",
                token,
                None,
                b"{}",
            )
            if status != 400 or b"resampler-only" not in body:
                raise RuntimeError(
                    f"resampler-only synthesis error mismatch: {status} {body!r}"
                )
        finally:
            stop_daemon(http_daemon)

        certificate = generate_certificate(temp) if has_builtin_tls(exe) else None
        if certificate is not None:
            cert, key = certificate
            https_port = free_port()
            https_daemon = start_daemon(exe, https_port, env, cert, key)
            try:
                https_output = temp / "https.wav"
                run_resampler_client(
                    exe, https_port, input_wav, https_output, env, cert
                )
                if https_output.read_bytes() != local_bytes:
                    raise RuntimeError(
                        "HTTPS resampler output differs from one-shot output"
                    )
                status, body = http_json(
                    "GET", f"https://127.0.0.1:{https_port}/v1/health", token, cert
                )
                if status != 200 or json.loads(body).get("status") != "ok":
                    raise RuntimeError(f"HTTPS health check failed: {status} {body!r}")
            finally:
                stop_daemon(https_daemon)
        else:
            reason = (
                "OpenSSL is not available"
                if has_builtin_tls(exe)
                else "built-in TLS is disabled"
            )
            print(f"skipping HTTPS daemon test: {reason}")

        if os.name == "posix":
            auto_port = free_port()
            auto_output = temp / "auto.wav"
            auto_env = os.environ.copy()
            auto_env.pop("SUPERCHARM_AUTH_TOKEN", None)
            run_resampler_client(exe, auto_port, input_wav, auto_output, auto_env)
            try:
                if auto_output.read_bytes() != local_bytes:
                    raise RuntimeError("auto-start output differs from one-shot output")
            finally:
                kill_autostarted_daemon(auto_port)

        idle_port = free_port()
        idle_daemon = start_daemon(
            exe, idle_port, env, extra_args=["--idle-exit-seconds", "1"]
        )
        try:
            try:
                idle_exit_code = idle_daemon.wait(timeout=5)
            except subprocess.TimeoutExpired as error:
                raise RuntimeError("daemon did not exit after idle timeout") from error
            if idle_exit_code != 0:
                raise RuntimeError(f"idle daemon exited with code {idle_exit_code}")
        finally:
            stop_daemon(idle_daemon)
        print("daemon integration tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
