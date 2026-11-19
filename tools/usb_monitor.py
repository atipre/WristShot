"""PlatformIO upload hooks for the Proton's macOS USB serial handoff."""

import os
import re
import signal
import subprocess
import sys
import time

import serial


def target_port(env):
    selector = env.GetProjectOption("monitor_port")
    # Resolve the same hardware selector used by PlatformIO, without opening it.
    return serial.serial_for_url(selector, do_not_open=True).port


def port_owners(port):
    paths = [port, port.replace("/dev/cu.", "/dev/tty.", 1)]
    result = subprocess.run(
        ["/usr/sbin/lsof", "-nP", "-Fpc", *paths],
        capture_output=True, text=True, timeout=3,
    )
    if result.returncode not in (0, 1):
        raise RuntimeError("Cannot inspect serial port owners: " + result.stderr.strip())
    owners = {}
    pid = None
    for line in result.stdout.splitlines():
        if line.startswith("p") and line[1:].isdigit():
            pid = int(line[1:])
        elif line.startswith("c") and pid is not None:
            owners[pid] = line[1:]
    return owners


def release_monitors(port, attempted):
    for pid, name in port_owners(port).items():
        if pid == os.getpid() or pid in attempted:
            continue
        attempted.add(pid)
        result = subprocess.run(
            ["/bin/ps", "-p", str(pid), "-o", "command="],
            capture_output=True, text=True, timeout=3,
        )
        command = result.stdout.strip()
        # Only terminate a PlatformIO monitor that actually holds this target.
        # Never kill the editor, upload/debug process, or another serial app.
        is_pio = re.search(r"(?:^|[/\s])(?:platformio|pio)(?:\s|$)", command)
        if result.returncode == 0 and is_pio and re.search(r"\bmonitor\b", command):
            print(f"WristShot: closing previous PlatformIO monitor (PID {pid}, {port}).", flush=True)
            try:
                os.kill(pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
        else:
            print(f"WristShot: {port} is held by {name} (PID {pid}); close that program's serial connection.", flush=True)


def before_upload(source, target, env):
    try:
        release_monitors(target_port(env), set())
    except (serial.SerialException, ValueError, OSError, RuntimeError,
            subprocess.TimeoutExpired) as exc:
        # The target may be absent before upload. The debug probe can still flash.
        print(f"WristShot: pre-upload serial check: {exc}", flush=True)


def after_upload(source, target, env):
    print("WristShot: upload finished; waiting for target USB serial (up to 10 seconds)...", flush=True)
    deadline = time.monotonic() + 10
    attempted = set()
    last_error = "target USB serial has not appeared"
    port = None
    # Let macOS process the target reset before the first open attempt.
    time.sleep(0.5)
    while time.monotonic() < deadline:
        try:
            port = target_port(env)
            release_monitors(port, attempted)
            with serial.Serial(port, 115200, timeout=0.1, exclusive=True):
                pass
            print(f"WristShot: USB serial ready on {port}.", flush=True)
            return 0
        except (serial.SerialException, ValueError, OSError, RuntimeError,
                subprocess.TimeoutExpired) as exc:
            last_error = str(exc)
            time.sleep(0.25)
    print(f"WristShot: firmware uploaded, but USB serial is unavailable: {last_error}", flush=True)
    if port:
        tty = port.replace("/dev/cu.", "/dev/tty.", 1)
        print(f"To reveal owners hidden from this account: sudo lsof -nP {port} {tty}", flush=True)
    return 1


Import("env")
if sys.platform == "darwin":
    env.AddPreAction("upload", before_upload)
    env.AddPostAction("upload", after_upload)
