#!/usr/bin/env python3
"""Build the embedded coastline overlay database from Natural Earth 1:10m data."""

import json
import math
import pathlib
import urllib.request

SOURCE = ("https://raw.githubusercontent.com/nvkelso/natural-earth-vector/"
          "master/geojson/ne_10m_coastline.geojson")
ROOT = pathlib.Path(__file__).resolve().parents[1]
CACHE = ROOT / "scripts/.cache/ne_10m_coastline.geojson"
OUT = ROOT / "components/coastline/src/coastline_db_data.c"

FINE_TOLERANCE = 0.004
COARSE_TOLERANCE = 0.02
CHUNK_POINTS = 64
BUDGET_BYTES = 1536 * 1024

POINT_BYTES = 8
CHUNK_BYTES = 24


def load_source():
    if not CACHE.exists():
        CACHE.parent.mkdir(parents=True, exist_ok=True)
        with urllib.request.urlopen(SOURCE) as response:
            CACHE.write_bytes(response.read())
    return json.loads(CACHE.read_text(encoding="utf-8"))


def polylines(geojson):
    lines = []
    for feature in geojson["features"]:
        geometry = feature.get("geometry") or {}
        kind = geometry.get("type")
        if kind == "LineString":
            parts = [geometry["coordinates"]]
        elif kind == "MultiLineString":
            parts = geometry["coordinates"]
        else:
            continue
        for part in parts:
            # Stored lon/lat; the C side wants lat/lon.
            points = [(float(p[1]), float(p[0])) for p in part]
            if len(points) >= 2:
                lines.append(points)
    return lines


def simplify(points, tolerance):
    """Iterative Douglas-Peucker over degree coordinates."""
    n = len(points)
    if n < 3:
        return list(points)
    keep = [False] * n
    keep[0] = keep[n - 1] = True
    stack = [(0, n - 1)]
    tolerance_sq = tolerance * tolerance
    while stack:
        first, last = stack.pop()
        if last <= first + 1:
            continue
        ax, ay = points[first]
        bx, by = points[last]
        dx, dy = bx - ax, by - ay
        span_sq = dx * dx + dy * dy
        worst = 0.0
        index = -1
        for i in range(first + 1, last):
            px, py = points[i]
            if span_sq <= 0.0:
                ex, ey = px - ax, py - ay
                distance_sq = ex * ex + ey * ey
            else:
                t = ((px - ax) * dx + (py - ay) * dy) / span_sq
                t = 0.0 if t < 0.0 else (1.0 if t > 1.0 else t)
                ex = px - (ax + t * dx)
                ey = py - (ay + t * dy)
                distance_sq = ex * ex + ey * ey
            if distance_sq > worst:
                worst = distance_sq
                index = i
        if index >= 0 and worst > tolerance_sq:
            keep[index] = True
            stack.append((first, index))
            stack.append((index, last))
    return [points[i] for i in range(n) if keep[i]]


def chunk_line(points):
    """Split into runs of at most CHUNK_POINTS, repeating the shared boundary point."""
    chunks = []
    start = 0
    while start < len(points) - 1:
        end = min(start + CHUNK_POINTS - 1, len(points) - 1)
        chunks.append(points[start:end + 1])
        start = end
    return chunks


def build_level(lines, tolerance):
    points = []
    chunks = []
    for line in lines:
        for chunk in chunk_line(simplify(line, tolerance)):
            lats = [p[0] for p in chunk]
            lons = [p[1] for p in chunk]
            chunks.append((min(lats), min(lons), max(lats), max(lons), len(points), len(chunk)))
            points.extend(chunk)
    return points, chunks


def level_bytes(points, chunks):
    return len(points) * POINT_BYTES + len(chunks) * CHUNK_BYTES


def emit_level(lines, name, points, chunks):
    lines.append(f"const float coastline_db_{name}_points[] = {{")
    for lat, lon in points:
        lines.append(f"    {lat:.5f}f, {lon:.5f}f,")
    lines += [
        "};",
        f"const size_t coastline_db_{name}_point_count = {len(points)};",
        "",
        f"const coastline_chunk_t coastline_db_{name}_chunks[] = {{",
    ]
    for min_lat, min_lon, max_lat, max_lon, first, count in chunks:
        lines.append(f"    {{{min_lat:.5f}f, {min_lon:.5f}f, {max_lat:.5f}f, "
                     f"{max_lon:.5f}f, {first}, {count}}},")
    lines += [
        "};",
        f"const size_t coastline_db_{name}_chunk_count = {len(chunks)};",
        "",
    ]


def report_window(name, chunks, lat, lon, range_km):
    lat_span = range_km / 110.5 + 0.05
    lon_span = range_km / (111.3 * abs(math.cos(math.radians(lat)))) + 0.05
    min_lat, max_lat = lat - lat_span, lat + lat_span
    min_lon, max_lon = lon - lon_span, lon + lon_span
    hits = [c for c in chunks
            if c[0] <= max_lat and c[2] >= min_lat and c[1] <= max_lon and c[3] >= min_lon]
    print(f"  {name}: {len(hits)} chunks / {sum(c[5] for c in hits)} points "
          f"in a {range_km} km window at {lat}, {lon}")


def near(chunks, lat, lon, pad=0.5):
    return any(c[0] - pad <= lat <= c[2] + pad and c[1] - pad <= lon <= c[3] + pad
               for c in chunks)


def main():
    source_lines = polylines(load_source())
    raw_points = sum(len(line) for line in source_lines)
    print(f"Source: {len(source_lines)} polylines, {raw_points} points")

    fine_tolerance, coarse_tolerance = FINE_TOLERANCE, COARSE_TOLERANCE
    while True:
        fine = build_level(source_lines, fine_tolerance)
        coarse = build_level(source_lines, coarse_tolerance)
        total = level_bytes(*fine) + level_bytes(*coarse)
        if total <= BUDGET_BYTES:
            break
        print(f"Over budget at {fine_tolerance:.4f}/{coarse_tolerance:.4f} "
              f"({total} bytes), raising tolerances")
        fine_tolerance *= 1.5
        coarse_tolerance *= 1.5

    for name, tolerance, level in (("fine", fine_tolerance, fine),
                                   ("coarse", coarse_tolerance, coarse)):
        points, chunks = level
        print(f"{name}: tolerance {tolerance:.5f} deg, {len(points)} points, "
              f"{len(chunks)} chunks, ~{level_bytes(points, chunks)} bytes")

    out = [
        "// Generated by scripts/build_coastline_db.py from Natural Earth 1:10m data.",
        '#include "coastline_db.h"',
        "",
    ]
    emit_level(out, "fine", *fine)
    emit_level(out, "coarse", *coarse)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text("\n".join(out), encoding="utf-8")
    print(f"Wrote {OUT} ({level_bytes(*fine) + level_bytes(*coarse)} bytes of data)")

    print("Dublin sanity check:",
          "fine", near(fine[1], 53.4, -6.3), "coarse", near(coarse[1], 53.4, -6.3))
    print("Worst-case view load:")
    report_window("fine", fine[1], 53.4, -6.3, 250)
    report_window("coarse", coarse[1], 53.4, -6.3, 250)


if __name__ == "__main__":
    main()
