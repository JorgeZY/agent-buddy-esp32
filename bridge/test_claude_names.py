import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from claude_names import ClaudeSessionNames, MAX_TITLE_RECORD
from claude_log import open_transcript
from desk_hook import opaque_id


SESSION = "3c6ace46-f3a8-49c2-9974-8f96d077c287"
OTHER = "d355cd3f-90f1-457a-b8ae-c8084acc5f02"
KEY = "claude-" + opaque_id(SESSION)


def title_record(kind, title, session=SESSION):
    field = "customTitle" if kind == "custom-title" else "aiTitle"
    return json.dumps({"type": kind, field: title, "sessionId": session}).encode() + b"\n"


class ClaudeSessionNameTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        project = root / "local-project"
        project.mkdir()
        self.transcript = project / f"{SESSION}.jsonl"
        self.reader = ClaudeSessionNames(root)

    def test_latest_custom_title_beats_generated_title_and_updates_in_place(self):
        self.transcript.write_bytes(title_record("ai-title", "生成标题"))
        self.assertEqual(self.reader.poll(), {KEY: "生成标题"})
        rename = title_record("custom-title", "Renamed\n locally")
        with self.transcript.open("ab") as stream:
            stream.write(rename[:-1])
        self.assertEqual(self.reader.poll(), {KEY: "生成标题"})
        with self.transcript.open("ab") as stream:
            stream.write(b"\n" + title_record("ai-title", "Later generated title"))
        self.assertEqual(self.reader.poll(), {KEY: "Renamed locally"})
        with self.transcript.open("ab") as stream:
            stream.write(title_record("custom-title", "Renamed again"))
        self.assertEqual(self.reader.poll(), {KEY: "Renamed again"})

    def test_ignore_invalid_and_foreign_records_and_skip_long_transcript_lines(self):
        fake_title = {"type": "user", "message": {"type": "ai-title", "aiTitle": "Prompt content"}}
        self.transcript.write_bytes(
            b"{" + b"x" * MAX_TITLE_RECORD + b"\n"
            + b'{"type":"custom-title",garbage}\n'
            + json.dumps(fake_title).encode() + b"\n"
            + title_record("custom-title", "Other session's title", OTHER)
            + title_record("ai-title", "Valid title")
        )
        nested = self.transcript.parent / SESSION / "subagents"
        nested.mkdir(parents=True)
        (nested / f"{OTHER}.jsonl").write_bytes(title_record("custom-title", "Subagent title", OTHER))
        self.assertEqual(self.reader.poll(), {KEY: "Valid title"})

    def test_no_reopen_while_idle_or_waiting_for_a_partial_record(self):
        self.transcript.write_bytes(title_record("ai-title", "First"))
        with patch("claude_names.open_transcript", wraps=open_transcript) as opened:
            for _ in range(4):
                self.assertEqual(self.reader.poll([KEY]), {KEY: "First"})
            self.assertEqual(opened.call_count, 1)
            with self.transcript.open("ab") as stream:
                stream.write(title_record("custom-title", "Last")[:-1])
            for _ in range(4):
                self.assertEqual(self.reader.poll([KEY]), {KEY: "First"})
            self.assertEqual(opened.call_count, 2)
            with self.transcript.open("ab") as stream:
                stream.write(b"\n")
            self.assertEqual(self.reader.poll([KEY]), {KEY: "Last"})
            self.assertEqual(opened.call_count, 3)

    def test_filter_sessions_and_reset_on_replace_or_delete(self):
        self.transcript.write_bytes(title_record("custom-title", "Original longer title"))
        self.assertEqual(self.reader.poll(["claude-" + opaque_id(OTHER)]), {})
        self.assertEqual(self.reader.poll([KEY]), {KEY: "Original longer title"})
        replacement = self.transcript.with_suffix(".tmp")
        replacement.write_bytes(title_record("ai-title", "New title"))
        replacement.replace(self.transcript)
        self.assertEqual(self.reader.poll([KEY]), {KEY: "New title"})
        self.transcript.unlink()
        self.assertEqual(self.reader.poll([KEY]), {})


if __name__ == "__main__":
    unittest.main()
