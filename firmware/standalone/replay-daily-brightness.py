import argparse
import csv
import ctypes
from collections import Counter
from datetime import datetime
from decimal import Decimal
import hashlib
import json
from pathlib import Path
from statistics import median
import subprocess
import tempfile
from zoneinfo import ZoneInfo

parser = argparse.ArgumentParser(description="Replay archived standalone Daily ALS through the compiled curves.")
parser.add_argument("archive", type=Path)
parser.add_argument("candidate_manifest", type=Path)
parser.add_argument("--date", required=True, help="Capture date in YYYY-MM-DD format")
parser.add_argument("--timezone", required=True, help="Capture time zone, for example America/Edmonton")
args = parser.parse_args()
archive = args.archive
timezone = ZoneInfo(args.timezone)
manifest = json.loads(args.candidate_manifest.read_text())
calibration = manifest["factory_display_calibration"]
firmware = Path(__file__).resolve().parent
sync = (firmware / "hardware/stereo/physical-ambient-sync.inc").read_text()
luminance = sync[sync.index("static uint16_t ambient_panel_luminance("):sync.index("\n#endif", sync.index("static uint16_t ambient_panel_luminance("))]
profiles = {
    "installed": (78953, 4800),
    "candidate_left": (calibration["right"]["lux_base"], calibration["left"]["max_luminance"]),
    "candidate_right": (calibration["right"]["lux_base"], calibration["right"]["max_luminance"]),
}
with tempfile.TemporaryDirectory() as scratch:
    src = Path(scratch) / "curve.c"
    src.write_text('#include "ambient-reference-curve.h"\n#include "panel.h"\n' + luminance + '''
unsigned target(unsigned centilux) {return ambient_indoor_percent(centilux);}
unsigned code(unsigned level) {return ambient_panel_luminance(level);}
''')
    models = {}
    for name, (base, ceiling) in profiles.items():
        output = Path(scratch) / f"{name}.so"
        subprocess.run(["clang", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror",
                        f"-I{firmware}", f"-I{firmware}/hardware/stereo",
                        "-DPHYSICAL_AMBIENT_PANEL_LUMINANCE",
                        f"-DAMBIENT_REFERENCE_LUX_BASE={base}u",
                        f"-DPHYSICAL_PANEL_MAX_LUMINANCE={ceiling}", str(src), "-o", str(output)], check=True)
        identity = ctypes.CDLL(str(output))
        identity.target.argtypes = identity.code.argtypes = [ctypes.c_uint]
        identity.target.restype = identity.code.restype = ctypes.c_uint
        models[name] = identity
    old, left, right = (models[n] for n in profiles)
    rows = []
    for row in csv.DictReader(archive.read_text().splitlines()):
        day = datetime.fromtimestamp(int(row["utc_epoch_ms"]) / 1000, timezone).date()
        if str(day) != args.date or row["display_requested_visible"] != "true" or row["faceclaw_auto"] != "true":
            continue
        lux = Decimal(row["lux_approx"])
        centilux = int(lux * 100)
        if lux * 100 != centilux or (centilux + 5) // 10 != int(row["als_raw"]):
            raise ValueError("Selected CSV rows are not consistent with standalone ALS telemetry")
        measured, archived_target = int(row["temple_brightness_setting"]), int(row["faceclaw_target"])
        modeled_old, candidate = old.target(centilux), right.target(centilux)
        rows.append((float(lux), measured, archived_target, modeled_old, candidate,
                     old.code(measured), left.code(candidate), right.code(candidate)))
    def summary(group):
        if not group:
            return {"rows": 0}
        return {
            "rows": len(group),
            "installed_committed_100": sum(x[1] == 100 for x in group),
            "installed_target_100": sum(x[2] == 100 for x in group),
            "candidate_target_100": sum(x[4] == 100 for x in group),
            "installed_model_matches_archived_target": sum(x[2] == x[3] for x in group),
            "candidate_target_change": dict(Counter("same" if x[2] == x[4] else "lower" if x[4] < x[2] else "higher" for x in group)),
            "candidate_panel_code_below_installed_committed": {
                "left": sum(x[6] < x[5] for x in group), "right": sum(x[7] < x[5] for x in group)},
            "candidate_panel_code_vs_installed_committed_median_delta": {
                "left": median(x[6]-x[5] for x in group), "right": median(x[7]-x[5] for x in group)},
        }
    if not rows:
        raise ValueError("No visible automatic CSV rows for the requested date")
    data = {
        "scope": "Visible automatic CSV rows, offline per-sample target replay",
        "date": args.date,
        "timezone": args.timezone,
        "archive_sha256": hashlib.sha256(archive.read_bytes()).hexdigest(),
        "all": summary(rows),
        "at_or_above_10_lux": summary([x for x in rows if x[0] >= 10]),
        "below_2_lux": summary([x for x in rows if x[0] < 2]),
        "from_2_to_5_lux": summary([x for x in rows if 2 <= x[0] < 5]),
        "from_10_to_16_lux": summary([x for x in rows if 10 <= x[0] < 16]),
        "peak_row_fields": ["sensor_lux", "installed_committed_percent", "archived_target_percent",
                            "installed_model_target_percent", "candidate_target_percent", "installed_code",
                            "candidate_left_code", "candidate_right_code"],
        "peak_row": max(rows),
        "first_100_percent_centilux": {name: next(x for x in range(2000) if model.target(x) == 100)
                                      for name, model in models.items()},
        "example_targets": {lux: [old.target(lux*100), right.target(lux*100),
                                  left.code(right.target(lux*100)), right.code(right.target(lux*100))]
                            for lux in (2, 3, 5, 10, 12, 15, 16, 160)},
        "notes": ["Standalone app ac3bd5bf stores centilux divided by 100 in lux_approx.",
                  "Candidates are instantaneous targets, with no interpolation through unlogged samples, hysteresis, or commit/optical simulation.",
                  "Both builds configure current code 0. Luminance register values are not optical measurements."],
        "brightness_image_sha256": manifest["images"],
    }
    print(json.dumps(data, indent=2))
