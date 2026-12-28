"""Advisory checks on unmixed SuperCharm PCM16 output only."""

import math
import statistics


def quiet_notes(request, samples):
    if request.get("format") != "supercharm-synthesis-request-v1":
        return []
    rate = request["sample_rate"]
    levels = []
    for note in request["notes"]:
        start = round(note["start_seconds"] * rate)
        end = round((note["end_seconds"] - note.get("early_end_seconds", 0)) * rate)
        # Ignore clipped notes and short transitions. Trim both edges to
        # reduce leakage from adjacent syllables.
        if start < 0 or end > len(samples) or end - start < rate * 0.12:
            continue
        trim = (end - start) // 5
        core = samples[start + trim : end - trim]
        power = statistics.fmean(x * x for x in core)
        db = 10 * math.log10(max(power, 1e-3) / 32768**2)
        levels.append((note, db))

    # Require both low absolute energy and a substantial drop from peers,
    # except for near-digital silence (including a completely silent row).
    reference = statistics.median(db for _, db in levels) if len(levels) >= 3 else None
    return [
        {
            "note": note["id"],
            "lyric": note["lyric"],
            "row_seconds": note["start_seconds"],
            "rms_dbfs": round(db, 1),
            "median_dbfs": round(reference, 1) if reference is not None else None,
        }
        for note, db in levels
        if db <= -80 or (reference is not None and db <= -48 and db <= reference - 30)
    ]
