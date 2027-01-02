"""Check the committed YD dongle mesh set. Physical fit still requires a print."""
from collections import Counter
from hashlib import sha256
import json
from math import isfinite
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[1] / "hardware" / "enclosure"


def check_mesh(data):
    count, = struct.unpack_from("<I", data, 80)
    if not count or len(data) != 84 + count * 50:
        raise ValueError("invalid binary STL length")
    edges = Counter()
    lo, hi = [float("inf")] * 3, [float("-inf")] * 3
    for row in struct.iter_unpack("<12fH", data[84:]):
        if not all(map(isfinite, row[:12])):
            raise ValueError("non-finite coordinate")
        tri = row[3:6], row[6:9], row[9:12]
        for a, b in zip(tri, tri[1:] + tri[:1]):
            if a == b:
                raise ValueError("zero-length edge")
            edges[a, b] += 1
            lo = list(map(min, lo, a))
            hi = list(map(max, hi, a))
    if any(n != 1 or edges[b, a] != 1 for (a, b), n in edges.items()):
        raise ValueError("open, duplicated or inconsistently oriented edge")
    return count, [round(b - a, 3) for a, b in zip(lo, hi)]


def main():
    status = json.loads((ROOT / "status.json").read_text())
    if sha256((ROOT / "Keyra.scad").read_bytes()).hexdigest() != status["source_SHA256"]:
        raise ValueError("CAD source changed. Revalidate the revision.")
    folder = ROOT / "stl" / "dongle"
    if len(list(folder.glob("*.stl"))) != status["parts_each"]:
        raise ValueError("unexpected part count")
    for name in ("Base", "Top", "Button", "Mechanism", "Light_Ring"):
        data = (folder / (name + ".stl")).read_bytes()
        if name == "Light_Ring" and sha256(data).hexdigest() != status["ring_reuse"]["STL_sha256"]:
            raise ValueError("ring no longer identical to the reference")
        count, spans = check_mesh(data)
        print(name, count, "triangles, XYZ spans (mm)", spans)
    check_air()


def check_air():
    """Keyra Air's print files must come from the sources beside them (air/keyra_air.py writes build.json)."""
    air = ROOT / "air"
    build = json.loads((air / "build.json").read_text())
    for name, digest in build["sources"].items():
        if sha256((air / name).read_bytes()).hexdigest() != digest:
            raise ValueError(f"{name} changed: run hardware/enclosure/air/keyra_air.py again")
    if {p.stem for p in (air / "stl").glob("*.stl")} != set(build["parts_mm"]):
        raise ValueError("Keyra Air: unexpected STL set")
    for name, size in build["parts_mm"].items():
        count, spans = check_mesh((air / "stl" / (name + ".stl")).read_bytes())
        if any(abs(a - b) > 0.05 for a, b in zip(spans, size)):
            raise ValueError(f"Keyra Air {name}: {spans} mm, expected {size}")
        print("Air", name, count, "triangles, XYZ spans (mm)", spans)


if __name__ == "__main__":
    main()
