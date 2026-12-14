"""Read Claude Code's saved session-title records for the desk display."""

import json
import os
from pathlib import Path
import re

from desk_hook import limited, opaque_id
from claude_log import open_transcript


SESSION_ID = re.compile(r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}", re.IGNORECASE)
TITLE_FIELDS = {"custom-title": "customTitle", "ai-title": "aiTitle"}
MAX_TITLE_RECORD = 16 * 1024
MAX_RECENT_SESSIONS = 64


class _TitleTail:
    def __init__(self):
        self.identity = None
        self.mtime = self.size = self.offset = 0
        self.skip_long_line = False
        self.titles = {}

    def read(self, path, session_id, metadata):
        # Reuse the directory scan's stat. An idle or partially written log
        # needs no extra handle until the next append or replacement.
        if (self.identity == (metadata.st_dev, metadata.st_ino)
                and self.size == metadata.st_size and self.mtime == metadata.st_mtime_ns):
            return self.titles.get("custom-title") or self.titles.get("ai-title")
        try:
            with open_transcript(path) as stream:
                stat = os.fstat(stream.fileno())
                identity = (stat.st_dev, stat.st_ino)
                if identity != self.identity or stat.st_size < self.size or (
                    stat.st_size == self.size and stat.st_mtime_ns != self.mtime
                ):
                    self.__init__()
                    self.identity = identity
                stream.seek(self.offset)
                while self.offset < stat.st_size:
                    line = stream.readline(min(MAX_TITLE_RECORD + 1, stat.st_size - self.offset))
                    if not line:
                        break
                    self.skip_long_line |= len(line) > MAX_TITLE_RECORD
                    if line.endswith(b"\n"):
                        if not self.skip_long_line:
                            self._read_title(line, session_id)
                        self.skip_long_line = False
                    elif not self.skip_long_line:
                        # Re-read an incomplete record after its writer appends the newline.
                        break
                    self.offset = stream.tell()
                self.mtime, self.size = stat.st_mtime_ns, stat.st_size
        except OSError:
            pass
        return self.titles.get("custom-title") or self.titles.get("ai-title")

    def _read_title(self, line, session_id):
        if b'"custom-title"' not in line and b'"ai-title"' not in line:
            return
        try:
            row = json.loads(line)
            if not isinstance(row, dict) or row.get("sessionId") != session_id or row.get("isSidechain") is True:
                return
            kind = row.get("type")
            if kind not in ("custom-title", "ai-title"):
                return
            value = row.get(TITLE_FIELDS[kind])
            if isinstance(value, str):
                self.titles[kind] = limited(" ".join(value.split()), 127).strip()
        except (ValueError, RecursionError):
            pass


class ClaudeSessionNames:
    def __init__(self, projects_path):
        self.projects_path = Path(projects_path)
        self.tails = {}

    def poll(self, session_ids=None):
        """Return saved titles keyed by the bridge's opaque session IDs.

        A caller can restrict reads to visible or previously tracked sessions.
        Without that filter, only the most recently modified sessions are read.
        """
        wanted = set(session_ids) if session_ids is not None else None
        if wanted is not None and not wanted:
            self.tails.clear()
            return {}
        candidates = {}
        for path in self.projects_path.glob("*/*.jsonl"):
            session_id = path.stem
            if SESSION_ID.fullmatch(session_id) is None:
                continue
            key = "claude-" + opaque_id(session_id)
            if wanted is not None and key not in wanted:
                continue
            try:
                metadata = path.stat()
            except OSError:
                continue
            previous = candidates.get(key)
            if previous is None or (metadata.st_mtime_ns, path) > previous[:2]:
                candidates[key] = metadata.st_mtime_ns, path, metadata

        recent = sorted(candidates.items(), key=lambda item: item[1], reverse=True)
        if wanted is None:
            recent = recent[:MAX_RECENT_SESSIONS]
        names, tails = {}, {}
        for key, (_, path, metadata) in recent:
            tail = self.tails.get(path)
            if tail is None:
                tail = _TitleTail()
            tails[path] = tail
            title = tail.read(path, path.stem, metadata)
            if title:
                names[key] = title
        self.tails = tails
        return names
