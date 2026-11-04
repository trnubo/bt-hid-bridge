"""Waiting for device events in a way Ctrl-C can always end cleanly.

A SIGINT that lands inside hidapi's blocking read surfaces as
OSError("read error") before Python's handler runs. Where possible, keep
SIGINT blocked and poll for it between short reads instead.
"""
from __future__ import annotations

import signal
import time


def event_stream(client, timeout: float | None = None, poll: float = 0.2):
    """Yields event frames until `timeout` seconds pass or Ctrl-C."""
    sigmask = hasattr(signal, "pthread_sigmask")
    if sigmask:
        signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGINT})
    deadline = None if timeout is None else time.monotonic() + timeout
    try:
        while deadline is None or time.monotonic() < deadline:
            if sigmask and signal.SIGINT in signal.sigpending():
                signal.sigwait({signal.SIGINT})  # consume it
                return
            frame = client.next_event(timeout=poll)
            if frame is not None:
                yield frame
    except KeyboardInterrupt:
        return
    finally:
        if sigmask:
            signal.pthread_sigmask(signal.SIG_UNBLOCK, {signal.SIGINT})
