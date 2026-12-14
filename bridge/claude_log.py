"""Read-only Claude transcript observations. Never start a session or answer a hook."""
from collections import deque
import os

from desk_detail import tool_preview
from desk_hook import LOG_TOOLS, opaque_id
from desk_studio import SAMPLE_LIMIT


def open_transcript(path):
    """Allow an active CLI to append, rename or remove its log while we read it."""
    if os.name != "nt":
        return path.open("rb")
    import _winapi as win
    import msvcrt
    # The default Windows CRT opener does not share delete access.
    share_read_write_delete = 1 | 2 | 4
    handle = win.CreateFile(os.fspath(path), win.GENERIC_READ, share_read_write_delete,
                            win.NULL, win.OPEN_EXISTING, 0, win.NULL)
    try:
        fd = msvcrt.open_osfhandle(handle, os.O_RDONLY | os.O_BINARY)
    except BaseException:
        win.CloseHandle(handle)
        raise
    return os.fdopen(fd, "rb")


def identifier(value):
    if isinstance(value, str) and 0 < len(value) <= 4096 and value.isascii():
        return opaque_id(value)
    return ""


class ClaudeLogUpdate:
    """One bounded batch from the existing daily reader, already scoped to a live card."""
    def __init__(self, turn):
        self.turn = turn
        self.samples = deque(maxlen=SAMPLE_LIMIT)
        self.tools = deque(maxlen=128)
        self.boundary = False

    def observe(self, row, prompt, response):
        if (row.get("isSidechain") or row.get("agentId") or row.get("parent_tool_use_id")
                or row.get("isApiErrorMessage")):
            return
        kind = row.get("type")
        if kind == "system" and row.get("subtype") == "compact_boundary":
            self.samples.clear()
            self.tools.clear()
            self.boundary = True
            return
        if kind not in ("assistant", "user"):
            return
        message = row.get("message")
        if not isinstance(message, dict) or message.get("model") == "<synthetic>":
            return
        turn = row.get("promptId") or prompt
        if self.turn and identifier(turn) != self.turn:
            return
        if kind == "assistant" and response is not None:
            # Only the most recent request's inputs occupy this window. The
            # fourth counter is output, and the daily ledger is cumulative.
            key, parts, _ = response
            tokens = sum(parts[:3])
            if 0 < tokens <= 0xffffffff:
                if self.samples and self.samples[-1][0] == key:
                    self.samples.pop()
                self.samples.append((key, tokens))
        # No tool replay when resuming a session before its first live prompt.
        blocks = message.get("content")
        if not self.turn or not isinstance(blocks, list):
            return
        for block in blocks:
            if not isinstance(block, dict):
                continue
            if kind == "assistant" and block.get("type") == "tool_use":
                tool = block.get("name")
                use = identifier(block.get("id"))
                if use and tool in LOG_TOOLS:
                    self.tools.append((use, tool, tool_preview(tool, block.get("input")), None))
            elif kind == "user" and block.get("type") == "tool_result":
                use = identifier(block.get("tool_use_id"))
                failed = block.get("is_error", False)
                if use and isinstance(failed, bool):
                    # Never copy the result body, file contents or a question.
                    self.tools.append((use, "", "", failed))
