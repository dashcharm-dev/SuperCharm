"""Exercise the SuperCharm-only advisory scan without a voicebank."""

import unittest

from note_audit import quiet_notes


def scan(levels, **changes):
    notes = [
        dict(id=str(i), lyric="x", start_seconds=i, end_seconds=i + 1)
        for i in range(len(levels))
    ]
    notes[0].update(changes)
    request = {
        "format": "supercharm-synthesis-request-v1",
        "sample_rate": 16000,
        "notes": notes,
    }
    return quiet_notes(request, [v for v in levels for _ in range(16000)])


class NoteAuditTest(unittest.TestCase):
    def test_drop_relative_to_peers(self):
        result = scan([5000, 60, 5000])
        self.assertEqual([x["note"] for x in result], ["1"])
        self.assertEqual(scan([60, 60, 60]), [])

    def test_silence_without_reference(self):
        self.assertEqual(len(scan([0, 0])), 2)

    def test_short_truncated_or_released(self):
        self.assertEqual(scan([0], end_seconds=0.08), [])
        self.assertEqual(scan([0], end_seconds=2), [])
        self.assertEqual(scan([0], early_end_seconds=0.96), [])

    def test_gaps_and_foreign_requests(self):
        for fmt in ("utau", "diffsinger", "supercharm-synthesis-request-v1"):
            request = {"format": fmt, "notes": [], "sample_rate": 16000}
            if fmt != "supercharm-synthesis-request-v1":
                request["notes"] = [{}]
            self.assertEqual(quiet_notes(request, [0] * 16000), [])


if __name__ == "__main__":
    unittest.main()
