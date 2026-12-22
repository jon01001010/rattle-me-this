# SPDX-License-Identifier: Apache-2.0

"""Runs a command with limits on its time, memory and output.

This contains accidents, and not attacks: nothing here stops a program that reads or writes the user's
files, uses the network or starts a session of its own.
"""

import os
import resource
import signal
import subprocess
import time
from dataclasses import dataclass, field

PAGE = os.sysconf("SC_PAGE_SIZE")


@dataclass(frozen=True)
class Limits:
    seconds: float
    resident_bytes: int
    # What each process may reserve. A compiler reserves far more than it uses, so it has no such limit.
    address_bytes: int | None = None
    # The largest file that it may write, and so also the most output.
    file_bytes: int = 64 << 20


@dataclass(frozen=True)
class Outcome:
    # As `subprocess` has it: the negative of a signal, or the exit status.
    status: int
    output: bytes = b""
    errors: bytes = b""
    # `time`, `memory` or `output`, if a limit ended it.
    limit: str | None = None
    command: list[str] = field(default_factory=list)


def run(command, folder, limits, scratch, environment=None):
    """Runs a command in a folder, and gathers its output in files in the folder `scratch`."""

    def restrict():
        seconds = int(limits.seconds) + 1
        for kind, amount in (
            (resource.RLIMIT_CPU, seconds * (os.cpu_count() or 1)),
            (resource.RLIMIT_FSIZE, limits.file_bytes),
            (resource.RLIMIT_AS, limits.address_bytes),
            (resource.RLIMIT_CORE, 0),
        ):
            if amount is not None:
                resource.setrlimit(kind, (amount, amount))

    paths = [os.path.join(scratch, name) for name in ("stdout", "stderr")]
    limit = None
    with open(paths[0], "wb") as output, open(paths[1], "wb") as errors:
        process = subprocess.Popen(
            command, cwd=folder, env=environment, stdin=subprocess.DEVNULL, stdout=output, stderr=errors,
            start_new_session=True, preexec_fn=restrict,
        )
        try:
            limit = _watch(process, limits)
        finally:
            # This also ends what the command left running, unless that started a session of its own.
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            process.wait()

    if process.returncode == -signal.SIGXFSZ or os.path.getsize(paths[0]) >= limits.file_bytes:
        limit = "output"
    elif process.returncode == -signal.SIGXCPU:
        limit = "time"
    texts = []
    for path in paths:
        with open(path, "rb") as file:
            texts.append(file.read())
    return Outcome(process.returncode, texts[0], texts[1], limit, list(command))


def _watch(process, limits):
    deadline = time.monotonic() + limits.seconds
    pause = 0.002
    while True:
        try:
            process.wait(pause)
            return None
        except subprocess.TimeoutExpired:
            pass
        if time.monotonic() > deadline:
            return "time"
        if pause >= 0.05 and _resident_bytes(process.pid) > limits.resident_bytes:
            return "memory"
        pause = min(pause * 2, 0.1)


def _resident_bytes(session):
    """What all of a session's processes hold."""
    total = 0
    for name in os.listdir("/proc"):
        if not name.isdigit():
            continue
        try:
            with open(f"/proc/{name}/stat") as file:
                # The name of the command may hold spaces, and ends at the last parenthesis.
                fields = file.read().rpartition(")")[2].split()
        except (FileNotFoundError, ProcessLookupError):
            continue
        # The fields after the name are `state ppid pgrp session ..`, and `rss` is the 22nd of them.
        if int(fields[3]) == session:
            total += int(fields[21]) * PAGE
    return total
