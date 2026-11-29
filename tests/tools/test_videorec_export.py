#!/usr/bin/env python3
"""Tests of the export script videorec_export.py.

Code comments and docstrings are in English (explicit exception from the
project rule of Czech comments, see the header of videorec_export.py).

Pure functions are tested without ffmpeg; the E2E tests are skipped when
ffmpeg is not available (PATH, VIDEOREC_FFMPEG variable).

The test lives in tests/tools/ (not next to the script): everything under
docs/ ships in `make dist`, so no test and no bytecode may end up there.
The script is imported from docs/tools/ via sys.path relative to this file;
writing bytecode is disabled so that no docs/tools/__pycache__ is created.
Registered in ctest as `videorec_export_py` (tests/tools/CMakeLists.txt).
"""

import json
import math
from fractions import Fraction
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

# The imported script lives in docs/ (shipped in dist) - never write __pycache__ there.
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                os.pardir, os.pardir, "docs", "tools"))
import videorec_export as ve  # noqa: E402


def make_sidecar(segments, markers=(), parts=None, default="fade"):
    """Build a sidecar dict in the version 1 format (native 928x288 frame)."""
    return {
        "version": 1, "width": 928, "height": 288,
        "fps_num": 50, "fps_den": 1, "audio_rate": 48000,
        "default_transition": default, "transition_ms": 500,
        "parts": parts or [{"file": "a.avi", "first_frame": 0}],
        "segments": [{"start": s, "end": e, "transition_in": t}
                     for (s, e, t) in segments],
        "markers": [{"frame": f, "label": l} for (f, l) in markers],
    }


def make_sidecar_v2(segments, markers=(), parts=None, default="fade"):
    """Build a sidecar dict in the version 2 format (928x576 AVI with doubled lines)."""
    sc = make_sidecar(segments, markers, parts, default)
    sc.update({"version": 2, "height": 576, "line_doubled": True})
    return sc


def make_sidecar_v3(segments, markers=(), parts=None, default="fade", events=()):
    """Build a sidecar dict in the version 3 format (version 2 + state events)."""
    sc = make_sidecar_v2(segments, markers, parts, default)
    sc.update({"version": 3,
               "events": [{"frame": f, "kind": k, "value": v} for (f, k, v) in events]})
    return sc


#: Platform descriptions of sidecar version 4 as written by the emulators
#: (Task 25 recordings): AVI size, framebuffer, canvas and fps.
PLATFORMS_V4 = {
    "mz800": {"platform": "mz800", "tv_system": "pal", "width": 928, "height": 576,
              "framebuffer_width": 928, "framebuffer_height": 288,
              "canvas": {"x": 154, "y": 46, "width": 640, "height": 200}, "fps_num": 50},
    "mz700pal": {"platform": "mz700", "tv_system": "pal", "width": 704, "height": 464,
                 "framebuffer_width": 704, "framebuffer_height": 232,
                 "canvas": {"x": 32, "y": 16, "width": 640, "height": 200}, "fps_num": 50},
    "mz700ntsc": {"platform": "mz700", "tv_system": "ntsc", "width": 704, "height": 464,
                  "framebuffer_width": 704, "framebuffer_height": 232,
                  "canvas": {"x": 32, "y": 16, "width": 640, "height": 200}, "fps_num": 60},
    "mz1500": {"platform": "mz1500", "tv_system": "ntsc", "width": 704, "height": 464,
               "framebuffer_width": 704, "framebuffer_height": 232,
               "canvas": {"x": 32, "y": 16, "width": 640, "height": 200}, "fps_num": 60},
}


def make_sidecar_v4(platform, segments, markers=(), parts=None, default="fade", events=()):
    """Build a sidecar dict in the version 4 format (version 3 + platform description)."""
    sc = make_sidecar_v3(segments, markers, parts, default, events)
    sc.update({"version": 4, "line_doubled": True})
    sc.update(json.loads(json.dumps(PLATFORMS_V4[platform])))
    return sc


def find_ffmpeg():
    """Find ffmpeg (env VIDEOREC_FFMPEG, PATH, MSYS2 UCRT64)."""
    cand = os.environ.get("VIDEOREC_FFMPEG") or shutil.which("ffmpeg")
    if not cand and os.path.exists("C:/msys64/ucrt64/bin/ffmpeg.exe"):
        cand = "C:/msys64/ucrt64/bin/ffmpeg.exe"
    return cand


class PureTests(unittest.TestCase):
    def test_integer_scale_full_4k(self):
        self.assertEqual(ve.integer_scale(928, 288, "emulator", "2160p"), (3, 6))

    def test_integer_scale_canvas_1440p(self):
        self.assertEqual(ve.integer_scale(640, 200, "emulator", "1440p"), (3, 6))

    def test_integer_scale_tv43(self):
        self.assertEqual(ve.integer_scale(928, 288, "tv43", "2160p"), (2, 6))

    def test_crop_rect(self):
        self.assertEqual(ve.crop_rect("full", 928, 288), (0, 0, 928, 288))
        self.assertEqual(ve.crop_rect("canvas", 928, 288), (154, 46, 640, 200))
        self.assertEqual(ve.crop_rect("reduced", 928, 288), (122, 30, 704, 232))
        self.assertEqual(ve.crop_rect("canvas", 640, 200), (0, 0, 640, 200))

    def test_integer_scale_line_doubled(self):
        # v2: the lines are already doubled in the AVI -> scale (n, n), same result as v1
        self.assertEqual(ve.integer_scale(928, 576, "emulator", "2160p", True), (3, 3))
        self.assertEqual(ve.integer_scale(640, 400, "emulator", "1440p", True), (3, 3))
        self.assertEqual(ve.integer_scale(928, 576, "emulator", "1080p", True), (1, 1))
        self.assertEqual(ve.integer_scale(928, 288, "emulator", "1080p"), (1, 2))

    def test_integer_scale_tv43_line_doubled(self):
        # same resulting height (1728) and width as v1 (928*2 x 288*6)
        self.assertEqual(ve.integer_scale(928, 576, "tv43", "2160p", True), (2, 3))

    def test_crop_rect_line_doubled(self):
        self.assertEqual(ve.crop_rect("full", 928, 576, True), (0, 0, 928, 576))
        self.assertEqual(ve.crop_rect("canvas", 928, 576, True), (154, 92, 640, 400))
        self.assertEqual(ve.crop_rect("reduced", 928, 576, True), (122, 60, 704, 464))
        # unknown size -> whole frame
        self.assertEqual(ve.crop_rect("canvas", 640, 400, True), (0, 0, 640, 400))

    def test_load_sidecar_versions(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.cuts.json")
            for sc, doubled in ((make_sidecar([(0, 10, "none")]), False),
                                (make_sidecar_v2([(0, 10, "none")]), True),
                                (make_sidecar_v3([(0, 10, "none")]), True)):
                with open(p, "w") as f:
                    json.dump(sc, f)
                self.assertEqual(ve.is_line_doubled(ve.load_sidecar(p)), doubled)

    def test_load_sidecar_v3_events(self):
        # version 3: state events are loaded; older versions get an empty list
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.cuts.json")
            ev = ((0, "timebase", "realtime"), (25, "pause_start", "user"), (25, "pause_end", ""))
            with open(p, "w") as f:
                json.dump(make_sidecar_v3([(0, 10, "none")], events=ev), f)
            sc = ve.load_sidecar(p)
            self.assertEqual([(e["frame"], e["kind"], e["value"]) for e in sc["events"]], list(ev))
            with open(p, "w") as f:
                json.dump(make_sidecar_v2([(0, 10, "none")]), f)
            self.assertEqual(ve.load_sidecar(p)["events"], [])

    def test_load_sidecar_v3_bad_events_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.cuts.json")
            for bad in ({"frame": 1}, "x", {"frame": "1", "kind": "speed", "value": "max"}):
                sc = make_sidecar_v3([(0, 10, "none")])
                sc["events"] = [bad]
                with open(p, "w") as f:
                    json.dump(sc, f)
                with self.assertRaises(ve.ExportError):
                    ve.load_sidecar(p)

    def test_filtergraph_v3_same_as_v2(self):
        _, fg2, _ = ve.build_filtergraph(make_sidecar_v2([(0, 10, "none")]), ve.Options(crop="canvas"))
        _, fg3, _ = ve.build_filtergraph(
            make_sidecar_v3([(0, 10, "none")], events=((0, "speed", "max"),)), ve.Options(crop="canvas"))
        self.assertEqual(fg2, fg3)

    def test_filtergraph_v1_v2_same_output(self):
        # v1 and v2 give the same output picture: only the scale and crop differ
        for crop, v1, v2 in (
                ("full", "crop=928:288:0:0,scale=iw*3:ih*6", "crop=928:576:0:0,scale=iw*3:ih*3"),
                ("canvas", "crop=640:200:154:46,scale=iw*5:ih*10", "crop=640:400:154:92,scale=iw*5:ih*5"),
                ("reduced", "crop=704:232:122:30,scale=iw*4:ih*8", "crop=704:464:122:60,scale=iw*4:ih*4")):
            _, fg1, _ = ve.build_filtergraph(make_sidecar([(0, 10, "none")]), ve.Options(crop=crop))
            _, fg2, _ = ve.build_filtergraph(make_sidecar_v2([(0, 10, "none")]), ve.Options(crop=crop))
            self.assertIn(v1, fg1, crop)
            self.assertIn(v2, fg2, crop)

    def test_filtergraph_two_segments_fade(self):
        sc = make_sidecar([(0, 100, "none"), (100, 300, "fade")])
        _, fg, maps = ve.build_filtergraph(sc, ve.Options())
        for s in ("trim=start_frame=0:end_frame=100",
                  "trim=start_frame=100:end_frame=300",
                  "fade=t=out", "afade=t=in", "concat=n=2:v=1:a=1"):
            self.assertIn(s, fg)
        self.assertEqual(len(maps), 2)

    def test_filtergraph_crossfade_offset(self):
        sc = make_sidecar([(0, 100, "none"), (100, 300, "crossfade")])
        sc["transition_ms"] = 1000
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("xfade=transition=fade:duration=1.000:offset=1.000", fg)
        self.assertIn("acrossfade=d=1.000", fg)

    def test_card_requires_font_if_text(self):
        sc = make_sidecar([(0, 100, "none"), (100, 300, "card")])
        with self.assertRaises(ve.ExportError):
            ve.build_filtergraph(sc, ve.Options(card_text="Hi", font=None))

    def test_total_duration(self):
        segs = [(0, 100, "none"), (100, 300, "none")]
        for tr, expect in (("cut", 6.0), ("fade", 6.0),
                           ("crossfade", 5.5), ("card", 8.0)):
            sc = make_sidecar(segs)
            plan = ve.plan_timeline(sc, ve.Options(transition=tr))
            self.assertAlmostEqual(plan["total"], expect, msg=tr)

    def test_chapters(self):
        sc = make_sidecar([(0, 4000, "none")],
                          markers=[(250, "Level 2"), (3000, "Boss")])
        self.assertEqual(ve.chapter_lines(sc, ve.Options()),
                         ["00:00 Start", "00:05 Level 2", "01:00 Boss"])

    def test_chapters_after_cut(self):
        sc = make_sidecar([(0, 100, "none"), (500, 700, "none")],
                          markers=[(300, "gone"), (600, "Kept")])
        self.assertEqual(ve.chapter_lines(sc, ve.Options(transition="cut")),
                         ["00:00 Start", "00:04 Kept"])

    def test_short_middle_segment_rejected(self):
        for tr in ("fade", "crossfade", "card"):
            sc = make_sidecar([(0, 100, "none"), (100, 140, "none"), (140, 300, "none")])
            with self.assertRaises(ve.ExportError, msg=tr):
                ve.plan_timeline(sc, ve.Options(transition=tr, transition_ms=500))
        # a short segment at the end with a single transition is fine
        sc = make_sidecar([(0, 100, "none"), (100, 140, "none")])
        ve.plan_timeline(sc, ve.Options(transition="fade", transition_ms=500))

    def test_fade_clamped_to_short_segment(self):
        # A segment shorter than the transition with a transition at one end
        # only (seam shortly after the start or shortly before the end): the
        # fade is shortened to the segment length, a negative start must not
        # appear (ffmpeg: "Value -0.14 for parameter 'st'").
        sc = make_sidecar([(0, 18, "none"), (18, 23, "fade")])
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertNotIn("st=-", fg)
        self.assertIn("fade=t=out:st=0.000:d=0.360", fg)
        self.assertIn("afade=t=out:st=0.000:d=0.360", fg)
        self.assertIn("fade=t=in:st=0:d=0.100", fg)
        self.assertIn("afade=t=in:st=0:d=0.100", fg)

    def test_chapter_warnings(self):
        self.assertEqual(ve.chapter_warnings(["00:00 Start", "00:30 A", "01:00 B"], 120), [])
        w = ve.chapter_warnings(["00:00 Start", "00:05 A"], 120)
        self.assertTrue(any("at least 3" in x for x in w))
        self.assertTrue(any("shorter than 10 s" in x and "Start" in x for x in w))
        w = ve.chapter_warnings(["00:00 Start", "00:30 A", "01:00 B"], 65)
        self.assertEqual(len(w), 1)
        self.assertIn("B", w[0])

    def test_fontfile_escaping(self):
        self.assertEqual(ve._esc_opt(r"C:\Windows\Fonts\consola.ttf"),
                         r"'C\:/Windows/Fonts/consola.ttf'")
        with self.assertRaises(ve.ExportError):
            ve._esc_opt("C:/it's.ttf")

    def test_rejects_unknown_version(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.cuts.json")
            with open(p, "w") as f:
                json.dump({"version": 5}, f)
            with self.assertRaises(ve.ExportError):
                ve.load_sidecar(p)

    def test_parts_list_escaping(self):
        sc = make_sidecar([(0, 1, "none")],
                          parts=[{"file": "it's.avi", "first_frame": 0}])
        txt = ve.build_parts_list(sc, "C:/rec")
        self.assertIn(r"file 'C:/rec/it'\''s.avi'", txt)

    def test_used_parts_skips_empty(self):
        # p3 has no frames (same first_frame as p4), p4 starts at the end of the
        # recording (retake to its first frame + stop): neither goes to concat
        sc = make_sidecar([(0, 100, "none"), (400, 600, "none")],
                          parts=[{"file": "p1.avi", "first_frame": 0},
                                 {"file": "p2.avi", "first_frame": 300},
                                 {"file": "p3.avi", "first_frame": 600},
                                 {"file": "p4.avi", "first_frame": 600}])
        self.assertEqual([p["file"] for p in ve.used_parts(sc)], ["p1.avi", "p2.avi"])
        txt = ve.build_parts_list(sc, "C:/rec")
        self.assertEqual(txt, "file 'C:/rec/p1.avi'\nfile 'C:/rec/p2.avi'\n")

    def test_used_parts_keeps_nonempty(self):
        sc = make_sidecar([(0, 100, "none"), (400, 550, "none")],
                          parts=[{"file": "p1.avi", "first_frame": 0},
                                 {"file": "p2.avi", "first_frame": 300}])
        self.assertEqual([p["file"] for p in ve.used_parts(sc)], ["p1.avi", "p2.avi"])

    def test_run_reports_missing_part(self):
        # a part with frames whose file is missing -> readable error, ffmpeg not run
        # (skipping it would shift the rest of the timeline)
        with tempfile.TemporaryDirectory() as d:
            open(os.path.join(d, "p1.avi"), "wb").close()
            p = os.path.join(d, "x.cuts.json")
            with open(p, "w") as f:
                json.dump(make_sidecar([(0, 10, "none")],
                                       parts=[{"file": "p1.avi", "first_frame": 0},
                                              {"file": "gone.avi", "first_frame": 5}]), f)
            from io import StringIO
            err, old = StringIO(), sys.stderr
            sys.stderr = err
            try:
                rc = ve.run([p, "-o", os.path.join(d, "o.mp4"), "--ffmpeg", "no-such-ffmpeg"])
            finally:
                sys.stderr = old
            self.assertEqual(rc, 2)
            self.assertIn("gone.avi", err.getvalue())
            self.assertIn("not found", err.getvalue())


class StateOverlayTests(unittest.TestCase):
    """--state-overlay: state timeline from sidecar v3 events and its burn-in."""

    def test_timeline_defaults_without_events(self):
        # v1/v2 (no events) -> one interval with the default state, no overlay
        sc = make_sidecar_v2([(0, 100, "none")])
        tl = ve.state_timeline(sc)
        self.assertEqual(tl, [{"start": 0, "end": 100, "paused": False,
                               "speed": "100", "timebase": "emulated"}])
        self.assertEqual(ve.overlay_intervals(sc), [])

    def test_timeline_from_events(self):
        ev = ((0, "timebase", "realtime"), (0, "speed", "100"),
              (50, "pause_start", "user"), (80, "pause_end", ""),
              (100, "speed", "400"), (150, "speed", "max"), (170, "speed", "100"),
              (200, "timebase", "emulated"), (220, "speed", "400"))
        sc = make_sidecar_v3([(0, 300, "none")], events=ev)
        self.assertEqual(ve.overlay_intervals(sc), [
            (0, 50, False, "real-time"),
            (50, 80, True, "real-time"),
            (80, 100, False, "real-time"),
            (100, 150, False, "real-time  \u25b6\u25b6 \u00d74"),
            (150, 170, False, "real-time  \u25b6\u25b6 MAX"),
            (170, 200, False, "real-time"),
            # emulated time: the video plays at normal speed -> no speed icon
        ])

    def test_zero_length_pause_dropped(self):
        # pause in emulated time (or realtime skip) has start == end -> not shown
        ev = ((0, "timebase", "emulated"), (40, "pause_start", "user"), (40, "pause_end", ""),
              (60, "timebase", "realtime"), (90, "pause_start", "debugger"), (90, "pause_end", ""))
        sc = make_sidecar_v3([(0, 120, "none")], events=ev)
        self.assertEqual(ve.overlay_intervals(sc), [(60, 120, False, "real-time")])

    def test_pause_in_emulated_time_with_frames(self):
        # a pause with frames is shown in any time base (icon only)
        ev = ((10, "pause_start", "user"), (30, "pause_end", ""))
        sc = make_sidecar_v3([(0, 50, "none")], events=ev)
        self.assertEqual(ve.overlay_intervals(sc), [(10, 30, True, "")])

    def test_speed_labels(self):
        self.assertEqual(ve.speed_label("100"), "")
        self.assertEqual(ve.speed_label("400"), "\u25b6\u25b6 \u00d74")
        self.assertEqual(ve.speed_label("250"), "\u25b6\u25b6 \u00d72.5")
        self.assertEqual(ve.speed_label("50"), "\u25b6 \u00d70.5")
        self.assertEqual(ve.speed_label("max"), "\u25b6\u25b6 MAX")
        self.assertEqual(ve.speed_label("bogus"), "")

    def test_events_sorted_and_unknown_ignored(self):
        ev = ((20, "pause_end", ""), (5, "pause_start", "user"), (7, "reset", ""),
              (8, "snapshot", "seam"), (9, "future_kind", "x"))
        sc = make_sidecar_v3([(0, 30, "none")], events=ev)
        self.assertEqual(ve.overlay_intervals(sc), [(5, 20, True, "")])

    def test_filtergraph_none_unchanged(self):
        ev = ((0, "timebase", "realtime"), (10, "pause_start", "user"), (20, "pause_end", ""))
        sc = make_sidecar_v3([(0, 50, "none")], events=ev)
        _, fg_default, _ = ve.build_filtergraph(sc, ve.Options())
        _, fg_none, _ = ve.build_filtergraph(sc, ve.Options(state_overlay="none"))
        self.assertEqual(fg_default, fg_none)
        self.assertNotIn("drawbox", fg_none)
        self.assertNotIn("drawtext", fg_none)

    def test_filtergraph_icons(self):
        ev = ((0, "timebase", "realtime"), (60, "pause_start", "user"), (110, "pause_end", ""))
        sc = make_sidecar_v3([(0, 100, "none"), (100, 200, "fade")], events=ev)
        files = {"real-time": "C:/tmp/ov0.txt"}
        _, fg, _ = ve.build_filtergraph(
            sc, ve.Options(target="1080p", state_overlay="icons", font="C:/f.ttf"),
            overlay_textfiles=files)
        segs = fg.split(";")
        v0 = [s for s in segs if s.endswith("[v0]")][0]
        v1 = [s for s in segs if s.endswith("[v1]")][0]
        # segment 0 (frames 0..100): pause 60..100 -> local 1.19..1.99 s
        self.assertIn("drawbox", v0)
        self.assertIn("enable='gte(t,1.190)*lt(t,1.990)'", v0)
        self.assertIn("textfile='C\\:/tmp/ov0.txt'", v0)
        # segment 1 (frames 100..200): pause continues 100..110 -> local 0..0.19 s
        self.assertIn("enable='gte(t,-0.010)*lt(t,0.190)'", v1)
        # the overlay is drawn before the fade of the segment
        self.assertLess(v1.index("drawbox"), v1.index("fade=t=in"))

    def test_icons_pause_only_needs_no_font(self):
        ev = ((10, "pause_start", "user"), (30, "pause_end", ""))
        sc = make_sidecar_v3([(0, 50, "none")], events=ev)
        _, fg, _ = ve.build_filtergraph(sc, ve.Options(state_overlay="icons"))
        self.assertIn("drawbox", fg)
        self.assertNotIn("drawtext", fg)
        self.assertEqual(ve.overlay_texts(sc), [])

    def test_icons_text_needs_font(self):
        sc = make_sidecar_v3([(0, 50, "none")], events=((0, "timebase", "realtime"),))
        with self.assertRaises(ve.ExportError) as cm:
            ve.build_filtergraph(sc, ve.Options(state_overlay="icons"),
                                 overlay_textfiles={"real-time": "x.txt"})
        self.assertIn("--font", str(cm.exception))
        self.assertEqual(ve.overlay_texts(sc), ["real-time"])

    def test_icons_on_old_sidecar_no_error(self):
        # v1/v2 have no events: --state-overlay icons is accepted, nothing is drawn
        for sc in (make_sidecar([(0, 10, "none")]), make_sidecar_v2([(0, 10, "none")])):
            _, fg, _ = ve.build_filtergraph(sc, ve.Options(state_overlay="icons"))
            _, ref, _ = ve.build_filtergraph(sc, ve.Options())
            self.assertEqual(fg, ref)

    def test_run_reports_missing_drawtext(self):
        # an ffmpeg without drawtext -> readable error, exit code 2, ffmpeg not run
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.cuts.json")
            with open(p, "w") as f:
                json.dump(make_sidecar_v3([(0, 10, "none")], events=((0, "timebase", "realtime"),)), f)
            font = os.path.join(d, "f.ttf")
            with open(font, "wb") as f:
                f.write(b"x")
            orig = ve.ffmpeg_has_filter
            ve.ffmpeg_has_filter = lambda ffmpeg, name: False
            try:
                from io import StringIO
                err, old = StringIO(), sys.stderr
                sys.stderr = err
                try:
                    rc = ve.run([p, "-o", os.path.join(d, "o.mp4"), "--ffmpeg", "no-such-ffmpeg",
                                 "--state-overlay", "icons", "--font", font])
                finally:
                    sys.stderr = old
            finally:
                ve.ffmpeg_has_filter = orig
            self.assertEqual(rc, 2)
            self.assertIn("drawtext", err.getvalue())


    def test_run_reports_missing_font_file(self):
        # a --font path that does not exist -> readable error before ffmpeg runs
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.cuts.json")
            with open(p, "w") as f:
                json.dump(make_sidecar_v3([(0, 10, "none")], events=((0, "timebase", "realtime"),)), f)
            from io import StringIO
            err, old = StringIO(), sys.stderr
            sys.stderr = err
            try:
                rc = ve.run([p, "-o", os.path.join(d, "o.mp4"), "--ffmpeg", "no-such-ffmpeg",
                             "--state-overlay", "icons", "--font", os.path.join(d, "missing.ttf")])
            finally:
                sys.stderr = old
            self.assertEqual(rc, 2)
            self.assertIn("font file not found", err.getvalue())

    def test_timeline_after_retake(self):
        # sidecar after a retake to frame 1000: the emulator re-writes the state
        # valid from the snapshot point (speed 400 set in the discarded part
        # stays in effect), then the user switches to real time at 1100
        ev = ((0, "timebase", "emulated"), (0, "speed", "100"),
              (1000, "snapshot", "retake"), (1000, "timebase", "emulated"),
              (1000, "speed", "400"), (1100, "timebase", "realtime"))
        sc = make_sidecar_v3([(0, 1200, "none")], events=ev)
        self.assertEqual(ve.overlay_intervals(sc),
                         [(1100, 1200, False, "real-time  ▶▶ ×4")])


class PlatformV4Tests(unittest.TestCase):
    """Sidecar version 4: frame geometry and fps of MZ-700 PAL/NTSC, MZ-800 and MZ-1500."""

    def load(self, sc):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.cuts.json")
            with open(p, "w") as f:
                json.dump(sc, f)
            return ve.load_sidecar(p)

    def test_load_v4_all_platforms(self):
        for name, pf in PLATFORMS_V4.items():
            sc = self.load(make_sidecar_v4(name, [(0, 10, "none")]))
            self.assertTrue(ve.is_line_doubled(sc), name)
            g = ve.frame_geometry(sc)
            c = pf["canvas"]
            self.assertEqual(g["framebuffer"], (pf["framebuffer_width"], pf["framebuffer_height"]), name)
            self.assertEqual(g["canvas"], (c["x"], c["y"], c["width"], c["height"]), name)
            self.assertTrue(g["line_doubled"], name)

    def test_geometry_old_versions_are_mz800(self):
        # versions 1-3 have no platform description: always the MZ-800 frame
        for sc in (make_sidecar([(0, 10, "none")]), make_sidecar_v2([(0, 10, "none")]),
                   make_sidecar_v3([(0, 10, "none")])):
            g = ve.frame_geometry(sc)
            self.assertEqual(g["framebuffer"], (928, 288))
            self.assertEqual(g["canvas"], (154, 46, 640, 200))

    def test_v4_bad_geometry_rejected(self):
        bad = []
        sc = make_sidecar_v4("mz1500", [(0, 10, "none")])
        sc["canvas"]["x"] = 100                      # 100 + 640 > 704
        bad.append(sc)
        sc = make_sidecar_v4("mz1500", [(0, 10, "none")])
        del sc["canvas"]
        bad.append(sc)
        sc = make_sidecar_v4("mz1500", [(0, 10, "none")])
        sc["framebuffer_height"] = "232"
        bad.append(sc)
        sc = make_sidecar_v4("mz1500", [(0, 10, "none")])
        sc["height"] = 300                           # neither 232 nor 2 * 232
        bad.append(sc)
        for b in bad:
            with self.assertRaises(ve.ExportError):
                self.load(b)

    def test_crop_rect_mz700_mz1500(self):
        sc = make_sidecar_v4("mz1500", [(0, 10, "none")])
        self.assertEqual(ve.sidecar_crop_rect(sc, "full"), (0, 0, 704, 464))
        self.assertEqual(ve.sidecar_crop_rect(sc, "canvas"), (32, 32, 640, 400))
        # reduced = canvas + 32 px / 16 lines, clipped to the frame (MZ-700 border is that thin)
        self.assertEqual(ve.sidecar_crop_rect(sc, "reduced"), (0, 0, 704, 464))
        sc = make_sidecar_v4("mz800", [(0, 10, "none")])
        self.assertEqual(ve.sidecar_crop_rect(sc, "canvas"), (154, 92, 640, 400))
        self.assertEqual(ve.sidecar_crop_rect(sc, "reduced"), (122, 60, 704, 464))

    def test_crop_rect_generic_args(self):
        # crop_rect() with an explicit framebuffer/canvas (any platform)
        self.assertEqual(ve.crop_rect("canvas", 704, 232, False, (704, 232), (32, 16, 640, 200)),
                         (32, 16, 640, 200))
        self.assertEqual(ve.crop_rect("reduced", 704, 232, False, (704, 232), (32, 16, 640, 200)),
                         (0, 0, 704, 232))
        # an AVI of a different size than the framebuffer -> whole frame
        self.assertEqual(ve.crop_rect("canvas", 640, 400, True, (704, 232), (32, 16, 640, 200)),
                         (0, 0, 640, 400))

    def test_filtergraph_v4_mz800_same_as_v3(self):
        for crop in ("full", "reduced", "canvas"):
            _, fg3, _ = ve.build_filtergraph(make_sidecar_v3([(0, 10, "none")]), ve.Options(crop=crop))
            _, fg4, _ = ve.build_filtergraph(make_sidecar_v4("mz800", [(0, 10, "none")]),
                                             ve.Options(crop=crop))
            self.assertEqual(fg3, fg4, crop)

    def test_filtergraph_mz1500_60fps(self):
        sc = make_sidecar_v4("mz1500", [(0, 60, "none"), (90, 150, "fade")])
        _, fg, _ = ve.build_filtergraph(sc, ve.Options(crop="canvas"))
        # 640x400 into 3840x2160: n = min(6, 5) = 5 (square pixels after line doubling)
        self.assertIn("crop=640:400:32:32,scale=iw*5:ih*5", fg)
        # 48000 / 60 = 800 samples per frame
        self.assertIn("atrim=start_sample=72000:end_sample=120000", fg)
        self.assertIn("trim=start_frame=90:end_frame=150", fg)
        # fade of 0.5 s ends exactly at the end of the 1 s segment
        self.assertIn("fade=t=out:st=0.500:d=0.500", fg)
        plan = ve.plan_timeline(sc, ve.Options(transition="cut"))
        self.assertAlmostEqual(plan["total"], 2.0)

    def test_filtergraph_mz700_full_scale(self):
        sc = make_sidecar_v4("mz700ntsc", [(0, 10, "none")])
        _, fg, _ = ve.build_filtergraph(sc, ve.Options(crop="full", target="1080p"))
        self.assertIn("crop=704:464:0:0,scale=iw*2:ih*2", fg)
        _, fg, _ = ve.build_filtergraph(sc, ve.Options(crop="full", target="2160p"))
        self.assertIn("crop=704:464:0:0,scale=iw*4:ih*4", fg)

    def test_card_uses_platform_fps(self):
        sc = make_sidecar_v4("mz700ntsc", [(0, 100, "none"), (100, 300, "card")])
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("r=60/1", fg)

    def test_chapters_at_60fps(self):
        sc = make_sidecar_v4("mz1500", [(0, 4000, "none")], markers=[(300, "Level 2"), (3600, "Boss")])
        self.assertEqual(ve.chapter_lines(sc, ve.Options()), ["00:00 Start", "00:05 Level 2", "01:00 Boss"])

    def test_dry_run_60fps_output(self):
        with tempfile.TemporaryDirectory() as d:
            open(os.path.join(d, "a.avi"), "wb").close()
            p = os.path.join(d, "x.cuts.json")
            with open(p, "w") as f:
                json.dump(make_sidecar_v4("mz1500", [(0, 10, "none")]), f)
            from io import StringIO
            out, old = StringIO(), sys.stdout
            sys.stdout = out
            try:
                rc = ve.run([p, "-o", os.path.join(d, "o.mp4"), "--ffmpeg", "ffmpeg", "--dry-run"])
            finally:
                sys.stdout = old
            self.assertEqual(rc, 0)
            self.assertIn("-r 60/1", out.getvalue())


#: Clock fields as the emulator writes them into the sidecar (PAL, NTSC).
CLOCK_FIELDS = {
    "pal": {"gdg_clk_hz": 17721600, "ticks_per_frame": 354432, "real_clk_hz": 17734475,
            "frames_per_sec_real_num": 17734475, "frames_per_sec_real_den": 354432},
    "ntsc": {"gdg_clk_hz": 14336640, "ticks_per_frame": 238944, "real_clk_hz": 14318180,
             "frames_per_sec_real_num": 14318180, "frames_per_sec_real_den": 238944},
}


def with_clock(sc, tv):
    """Return the sidecar with the clock fields of the TV system `tv` added."""
    sc = dict(sc)
    sc.update(CLOCK_FIELDS[tv])
    return sc


CRYSTAL = ve.Options(clock="crystal")


class ClockTests(unittest.TestCase):
    """--clock crystal: clock source, output rate, retiming filters, timeline."""

    def test_clock_from_sidecar_fields(self):
        sc = with_clock(make_sidecar_v4("mz800", [(0, 10, "none")]), "pal")
        self.assertEqual(ve.clock_info(sc), {"gdg_clk_hz": 17721600, "ticks_per_frame": 354432,
                                             "real_clk_hz": 17734475, "source": "sidecar"})

    def test_clock_from_platform(self):
        # sidecars without clock fields: v4 by tv_system, v1-3 are MZ-800 (PAL)
        for sc, xtal, tpf in ((make_sidecar_v4("mz800", [(0, 10, "none")]), 17734475, 354432),
                              (make_sidecar_v4("mz700pal", [(0, 10, "none")]), 17734475, 354432),
                              (make_sidecar_v4("mz1500", [(0, 10, "none")]), 14318180, 238944),
                              (make_sidecar_v4("mz700ntsc", [(0, 10, "none")]), 14318180, 238944),
                              (make_sidecar([(0, 10, "none")]), 17734475, 354432),
                              (make_sidecar_v3([(0, 10, "none")]), 17734475, 354432)):
            c = ve.clock_info(sc)
            self.assertEqual((c["real_clk_hz"], c["ticks_per_frame"], c["source"]),
                             (xtal, tpf, "platform"))
            self.assertEqual(c["gdg_clk_hz"] * sc["fps_den"], c["ticks_per_frame"] * sc["fps_num"])

    def test_clock_errors(self):
        sc = make_sidecar_v4("mz800", [(0, 10, "none")])
        bad_tv = dict(sc, tv_system="secam")
        with self.assertRaisesRegex(ve.ExportError, "unknown tv_system"):
            ve.clock_info(bad_tv)
        with self.assertRaisesRegex(ve.ExportError, "has 60/1 fps"):
            ve.clock_info(dict(sc, fps_num=60))
        broken = with_clock(sc, "pal")
        broken["ticks_per_frame"] = 354433
        with self.assertRaisesRegex(ve.ExportError, "do not match"):
            ve.clock_info(broken)
        partial = dict(sc, real_clk_hz=17734475)
        with self.assertRaisesRegex(ve.ExportError, "positive integers"):
            ve.clock_info(partial)
        with self.assertRaisesRegex(ve.ExportError, "positive integers"):
            ve.clock_info(dict(with_clock(sc, "pal"), real_clk_hz=True))

    def test_output_rate_nominal_lowest_terms(self):
        # 100/2 and 120/2 are the same rates as 50/1 and 60/1
        self.assertEqual(ve.output_rate(dict(make_sidecar([(0, 10, "none")]), fps_num=100, fps_den=2),
                                        ve.Options()), (50, 1))
        sc = dict(make_sidecar_v4("mz1500", [(0, 10, "none")]), fps_num=120, fps_den=2)
        self.assertEqual(ve.output_rate(sc, ve.Options()), (60, 1))
        _, fg, _ = ve.build_filtergraph(
            dict(series_lens([16, 16, 32, 64], ["cut", "crossfade", "crossfade"], 175),
                 fps_num=100, fps_den=2), ve.Options())
        self.assertIn("settb=1/50,setpts=N*1[xa2]", fg)

    def test_output_rate(self):
        pal = with_clock(make_sidecar_v4("mz800", [(0, 10, "none")]), "pal")
        ntsc = make_sidecar_v4("mz1500", [(0, 10, "none")])
        self.assertEqual(ve.output_rate(pal, ve.Options()), (50, 1))
        self.assertEqual(ve.output_rate(pal, CRYSTAL), (17734475, 354432))
        self.assertEqual(ve.output_rate(ntsc, ve.Options()), (60, 1))
        self.assertEqual(ve.output_rate(ntsc, CRYSTAL), (3579545, 59736))

    def test_retime_filters(self):
        pal = with_clock(make_sidecar_v4("mz800", [(0, 10, "none")]), "pal")
        self.assertEqual(ve.retime_filters(pal, ve.Options()), ([], []))
        self.assertEqual(ve.retime_filters(pal, CRYSTAL),
                         (["settb=1/17734475", "setpts=N*354432"],
                          ["aresample=708864", "asetrate=709379", "aresample=48000",
                           "asetpts=N/SR/TB"]))
        ntsc = with_clock(make_sidecar_v4("mz1500", [(0, 10, "none")]), "ntsc")
        ntsc["audio_rate"] = 44100
        self.assertEqual(ve.retime_filters(ntsc, CRYSTAL),
                         (["settb=1/3579545", "setpts=N*59736"],
                          ["aresample=716832", "asetrate=715909", "aresample=44100",
                           "asetpts=N/SR/TB"]))
        # crystal == nominal clock: only the video timestamps
        same = dict(pal, real_clk_hz=17721600)
        self.assertEqual(ve.retime_filters(same, CRYSTAL)[1], [])
        odd = dict(pal, real_clk_hz=17721601)
        with self.assertRaisesRegex(ve.ExportError, "intermediate sample rate"):
            ve.retime_filters(odd, CRYSTAL)

    def test_filtergraph_crystal(self):
        sc = with_clock(make_sidecar_v4("mz800", [(0, 100, "none"), (100, 300, "crossfade"),
                                                  (300, 500, "card")]), "pal")
        _, fg_n, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertNotIn("settb", fg_n)
        self.assertNotIn("asetrate", fg_n)
        _, fg, _ = ve.build_filtergraph(sc, CRYSTAL)
        # every segment: trim on the AVI grid (960 samples per frame), then retiming
        self.assertIn("trim=start_frame=100:end_frame=300,setpts=PTS-STARTPTS,"
                      "settb=1/17734475,setpts=N*354432,crop=", fg)
        self.assertIn("atrim=start_sample=96000:end_sample=288000,asetpts=PTS-STARTPTS,"
                      "aresample=708864,asetrate=709379,aresample=48000,asetpts=N/SR/TB,aformat=", fg)
        # three segments and the card (generated at 50/1 and retimed like a segment)
        self.assertEqual(fg.count("settb=1/17734475"), 4)
        self.assertIn("color=c=black:s=3840x2160:r=50/1,trim=end_frame=100,", fg)
        # crossfade on the raster: 0.5 s = 25 frames, offset = 100 - 25 frames
        # = 1.498911 s (rounded down to the microsecond)
        self.assertIn("duration=%.6f:offset=1.498911" % (25 * 354432 / 17734475), fg)

    def test_timeline_and_chapters_crystal(self):
        sc = with_clock(make_sidecar_v4("mz800", [(0, 30100, "none")],
                                        markers=[(30000, "Late")]), "pal")
        plan = ve.plan_timeline(sc, CRYSTAL)
        self.assertAlmostEqual(plan["total"], 30100 * 354432 / 17734475, places=9)
        # 30000 frames = 600 s nominal, 599.564 s on the real computer
        self.assertEqual(ve.chapter_lines(sc, ve.Options()), ["00:00 Start", "10:00 Late"])
        self.assertEqual(ve.chapter_lines(sc, CRYSTAL), ["00:00 Start", "09:59 Late"])

    def dry_run(self, sc, extra):
        """Run --dry-run on `sc`; return (exit code, stdout, stderr)."""
        from io import StringIO
        with tempfile.TemporaryDirectory() as d:
            open(os.path.join(d, "a.avi"), "wb").close()
            p = os.path.join(d, "x.cuts.json")
            with open(p, "w") as f:
                json.dump(sc, f)
            out, err = StringIO(), StringIO()
            old = sys.stdout, sys.stderr
            sys.stdout, sys.stderr = out, err
            try:
                rc = ve.run([p, "-o", os.path.join(d, "o.mp4"), "--ffmpeg", "ffmpeg",
                             "--dry-run"] + extra)
            finally:
                sys.stdout, sys.stderr = old
            return rc, out.getvalue(), err.getvalue()

    def test_dry_run_crystal(self):
        rc, out, err = self.dry_run(with_clock(make_sidecar_v4("mz800", [(0, 10, "none")]), "pal"),
                                    ["--clock", "crystal"])
        self.assertEqual(rc, 0)
        self.assertIn("-r 17734475/354432 -video_track_timescale 17734475 -movie_timescale 17734475", out)
        self.assertIn("from the sidecar", err)
        rc, out, err = self.dry_run(make_sidecar_v4("mz1500", [(0, 10, "none")]),
                                    ["--clock", "crystal"])
        self.assertEqual(rc, 0)
        self.assertIn("-r 3579545/59736 -video_track_timescale 3579545 -movie_timescale 3579545", out)
        self.assertIn("from the platform", err)
        # nominal (default) with clock fields: the same command as without them
        sc = make_sidecar_v4("mz800", [(0, 10, "none")])
        rc1, out1, err1 = self.dry_run(sc, [])
        rc2, out2, err2 = self.dry_run(with_clock(sc, "pal"), ["--clock", "nominal"])
        def strip(s):
            # the temporary directories (parts.txt, o.mp4) differ between runs
            return re.sub(r"\S*(parts\.txt|o\.mp4)", r"\1", s)
        self.assertEqual((rc1, strip(out1), err1), (rc2, strip(out2), err2))
        self.assertNotIn("video_track_timescale", out1)
        self.assertIn("-r 50/1", out1)

    def test_dry_run_crystal_error(self):
        sc = dict(make_sidecar_v4("mz800", [(0, 10, "none")]), tv_system="secam")
        rc, out, err = self.dry_run(sc, ["--clock", "crystal"])
        self.assertEqual(rc, 2)
        self.assertIn("--clock nominal", err)


def series(transitions, frames=32, markers=()):
    """Sidecar v1 with consecutive segments of `frames` frames, the given transitions and
    140 ms transitions (the series of the external review)."""
    sc = make_sidecar([(i * frames, (i + 1) * frames, t) for i, t in enumerate(transitions)],
                      markers=markers)
    sc["transition_ms"] = 140
    return sc


class RasterPlanTests(unittest.TestCase):
    """--clock crystal: cards and crossfades on the output frame raster."""

    def test_card_series(self):
        # 6 x 32 frames and 5 cards of 2 s at 50.036326 fps: 100 frames per card
        # (cumulative rounding: 5 cards = round(10 s x fps) = 500 frames)
        sc = series(["none"] + ["card"] * 5, markers=[(150, "Flash")])
        plan = ve.plan_timeline(sc, CRYSTAL)
        cards = [g["card_frames"] for g in plan["segments"][1:]]
        self.assertEqual(cards, [100] * 5)
        fps = 17734475 / 354432
        self.assertAlmostEqual(plan["total"], 692 / fps, places=9)
        # flash: input frame 150 = 22nd frame of segment 4, after 4 cards -> output frame 550
        self.assertAlmostEqual(plan["segments"][4]["out_start"] + 22 / fps, 550 / fps, places=9)
        self.assertEqual(ve.chapter_lines(sc, CRYSTAL), ["00:00 Start", "00:10 Flash"])
        # silence of the cards from the same boundaries: 100 frames ~ 95942.9 samples
        samples = [g["card_samples"] for g in plan["segments"][1:]]
        self.assertTrue(all(abs(x - 100 * 48000 / fps) <= 1 for x in samples), samples)
        _, fg, _ = ve.build_filtergraph(sc, CRYSTAL)
        self.assertIn("color=c=black:s=3840x2160:r=50/1,trim=end_frame=100,"
                      "settb=1/17734475,setpts=N*354432,", fg)
        self.assertIn("anullsrc=r=48000:cl=stereo,atrim=end_sample=%d," % samples[0], fg)
        # nominal: as before (2 s from the source, no trim)
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("color=c=black:s=3840x2160:r=50/1:d=2.000,", fg)

    def test_card_cumulative_rounding(self):
        # 2 s cards at 50.036326 fps = 100.073 frames: mostly 100, the 7th 101
        # (the running total stays round(k x 2 s x fps))
        sc = series(["none"] + ["card"] * 12)
        plan = ve.plan_timeline(sc, ve.Options(clock="crystal"))
        fps_q = Fraction(17734475, 354432)
        cum = 0
        for k, g in enumerate(plan["segments"][1:], start=1):
            cum += g["card_frames"]
            self.assertEqual(cum, round(k * 2 * fps_q))

    def test_crossfade_on_raster(self):
        # 140 ms = 7.005 frames -> 7 frames; 2 x 32 - 7 = 57 frames
        sc = dict(series(["none", "crossfade"]), transition_ms=140)
        plan = ve.plan_timeline(sc, CRYSTAL)
        fps = 17734475 / 354432
        self.assertEqual(plan["xfade_frames"], 7)
        self.assertAlmostEqual(plan["total"], 57 / fps, places=9)
        self.assertAlmostEqual(plan["segments"][1]["out_start"], 25 / fps, places=9)
        _, fg, _ = ve.build_filtergraph(sc, CRYSTAL)
        off = math.floor(25 / fps * 1e6 + 1e-6) / 1e6
        self.assertIn("xfade=transition=fade:duration=%.6f:offset=%.6f" % (7 / fps, off), fg)
        self.assertIn("acrossfade=ns=%d" % round(7 / fps * 48000), fg)
        # nominal: as before
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("xfade=transition=fade:duration=0.140:offset=0.500", fg)
        self.assertIn("acrossfade=d=0.140", fg)

    def test_low_intermediate_rate_multiplied(self):
        # crystal / nominal = 1201/1200: both multiplied by 40 -> 48040/48000
        sc = dict(make_sidecar([(0, 10, "none")]), gdg_clk_hz=17721600, ticks_per_frame=354432,
                  real_clk_hz=17736368)
        self.assertEqual(ve.retime_filters(sc, CRYSTAL)[1],
                         ["aresample=48000", "asetrate=48040", "aresample=48000",
                          "asetpts=N/SR/TB"])
        huge = dict(sc, real_clk_hz=17721600 * 50000)
        with self.assertRaisesRegex(ve.ExportError, "more than 2147483647"):
            ve.retime_filters(huge, CRYSTAL)


def series_lens(lens, transitions, ms, platform=None, parts=None):
    """Sidecar with consecutive segments of the given lengths; transitions[i] is the
    transition into segment i + 1. platform None = version 1 (MZ-800), else version 4."""
    segs, pos = [], 0
    for length, t in zip(lens, ["none"] + list(transitions)):
        segs.append((pos, pos + length, t))
        pos += length
    sc = make_sidecar_v4(platform, segs, parts=parts) if platform else make_sidecar(segs, parts=parts)
    sc["transition_ms"] = ms
    return sc


class RasterEdgeTests(unittest.TestCase):
    """--clock crystal: crossfades shorter than half a frame and length checks in frames."""

    def test_crossfade_below_half_frame_is_cut(self):
        for ms in (1, 8, 9):
            sc = dict(series(["none", "crossfade"]), transition_ms=ms)
            plan = ve.plan_timeline(sc, CRYSTAL)
            self.assertEqual(plan["xfade_frames"], 0)
            self.assertEqual(plan["segments"][1]["trans"], "cut")
            self.assertAlmostEqual(plan["total"], 64 * 354432 / 17734475, places=9)
            _, fg, _ = ve.build_filtergraph(sc, CRYSTAL)
            self.assertNotIn("acrossfade", fg)
            self.assertNotIn("xfade", fg)
        # 11 ms = 0.55 frame: one frame of overlap
        sc = dict(series(["none", "crossfade"]), transition_ms=11)
        self.assertEqual(ve.plan_timeline(sc, CRYSTAL)["xfade_frames"], 1)

    def test_length_checks_in_frames(self):
        # 500 ms = 25 frames at 50.036 fps: two segments of exactly 25 frames
        sc = series_lens([25, 25], ["crossfade"], 500)
        plan = ve.plan_timeline(sc, CRYSTAL)
        self.assertEqual(plan["xfade_frames"], 25)
        self.assertAlmostEqual(plan["total"], 25 * 354432 / 17734475, places=9)
        with self.assertRaisesRegex(ve.ExportError, "shorter than the crossfade"):
            ve.plan_timeline(series_lens([25, 24], ["crossfade"], 500), CRYSTAL)
        # a 50-frame segment between two 500 ms crossfades (exactly twice the overlap)
        ve.plan_timeline(series_lens([30, 50, 30], ["crossfade", "crossfade"], 500), CRYSTAL)
        with self.assertRaisesRegex(ve.ExportError, "shorter than twice the transition"):
            ve.plan_timeline(series_lens([30, 49, 30], ["crossfade", "crossfade"], 500), CRYSTAL)

    def test_crossfade_after_concat_on_raster(self):
        # crystal: after a concat both xfade inputs get timestamps by frame order
        sc = series_lens([1, 36, 35], ["cut", "crossfade"], 140)
        _, fg, _ = ve.build_filtergraph(sc, CRYSTAL)
        self.assertIn("[cv1]settb=1/17734475,setpts=N*354432[xa2];"
                      "[v2]settb=1/17734475,setpts=N*354432[xb2];[xa2][xb2]xfade=", fg)
        self.assertNotIn("AVTB", fg)


class NominalShortCrossfadeTests(unittest.TestCase):
    """nominal: a crossfade of at most half a frame is a cut (xfade dropped frames)."""

    def test_plan(self):
        for ms, trans in ((1, "cut"), (9, "cut"), (10, "cut"), (11, "crossfade")):
            sc = dict(series(["none", "crossfade"]), transition_ms=ms)
            self.assertEqual(ve.plan_timeline(sc, ve.Options())["segments"][1]["trans"], trans, ms)
        for ms, trans in ((8, "cut"), (9, "crossfade")):
            sc = dict(series_lens([32, 32], ["crossfade"], ms, platform="mz1500"))
            self.assertEqual(ve.plan_timeline(sc, ve.Options())["segments"][1]["trans"], trans, ms)
        sc = dict(series(["none", "crossfade"]), transition_ms=1)
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertNotIn("xfade", fg)
        self.assertIn("[v0][a0][v1][a1]concat=n=2:v=1:a=1", fg)


class ZeroFadeTests(unittest.TestCase):
    """0 ms: a fade transition adds no fade/afade filter, a card stays a card."""

    def test_fade_zero(self):
        for clock in ("nominal", "crystal"):
            sc = series_lens([16, 16], ["fade"], 0)
            _, fg, _ = ve.build_filtergraph(sc, ve.Options(clock=clock))
            self.assertNotIn("fade=t=", fg)
            sc = series_lens([16, 16], ["card"], 0)
            _, fg, _ = ve.build_filtergraph(sc, ve.Options(clock=clock))
            self.assertNotIn("fade=t=", fg)
            self.assertIn("color=c=black", fg)
        # 1 ms still fades
        _, fg, _ = ve.build_filtergraph(series_lens([16, 16], ["fade"], 1), ve.Options())
        self.assertIn("fade=t=in:st=0:d=0.001", fg)


class NominalCrossfadeChainTests(unittest.TestCase):
    """nominal: the picture of a crossfade chain overlaps in whole frames (cumulative)."""

    def test_filtergraph(self):
        # 2 x 15 ms PAL = 0.75 frame each: the first keeps the former filter, the
        # second overlaps rhd(1.5) - rhd(0.75) = 0 frames -> a picture cut
        sc = series_lens([32, 32, 64], ["crossfade", "crossfade"], 15)
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("[v0][v1]xfade=transition=fade:duration=0.015:offset=0.625[cv1]", fg)
        self.assertIn("[cv1][v2]concat=n=2:v=1:a=0[cv2]", fg)
        self.assertEqual(fg.count("acrossfade=d=0.015"), 2)
        # 3 x 175 ms = 8.75 frames: 9, 8, 9 frames (26 = rhd(26.25)); offsets from frames
        sc = series_lens([60, 60, 60, 60], ["crossfade"] * 3, 175)
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("[v0][v1]xfade=transition=fade:duration=0.175:offset=1.025[cv1]", fg)
        self.assertIn("[cv1][v2]xfade=transition=fade:duration=0.160000:offset=2.060000[cv2]", fg)
        self.assertIn("[cv2][v3]xfade=transition=fade:duration=0.180000:offset=3.080000[cv3]", fg)
        # whole-frame steps (500 ms, 140 ms PAL) keep the former filtergraph
        sc = series_lens([60, 60, 60], ["crossfade", "crossfade"], 140)
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("[cv1][v2]xfade=transition=fade:duration=0.140:offset=2.120[cv2]", fg)


class NominalSplitJoinTests(unittest.TestCase):
    """nominal: after a crossfade with a fractional step later joins concat picture and
    sound separately; an exact half step takes the first offset from the frames."""

    def test_cut_after_fractional_crossfade(self):
        sc = series_lens([32, 32, 32, 32], ["crossfade", "crossfade", "cut"], 15)
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("[cv2][v3]concat=n=2:v=1:a=0[cv3];[ca2][a3]concat=n=2:v=0:a=1[ca3]", fg)
        sc = series_lens([32, 32, 64], ["crossfade", "card"], 30)
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("[cv1][cardv2][v2]concat=n=3:v=1:a=0[cv2];[ca1][carda2][a2]concat=n=3:v=0:a=1[ca2]",
                      fg)
        # whole-frame steps and cuts before any crossfade: joined as before
        for ms, tr in ((500, ["crossfade", "cut"]), (140, ["crossfade", "cut"]), (15, ["cut", "cut"])):
            _, fg, _ = ve.build_filtergraph(series_lens([60, 60, 60], tr, ms), ve.Options())
            self.assertNotIn("a=0", fg)

    def test_half_step_first_offset(self):
        # NTSC 25 ms = 1.5 frames, 32 frames - 25 ms = 0.508333 s: offset from the frames
        sc = series_lens([32, 96], ["crossfade"], 25, platform="mz1500")
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("xfade=transition=fade:duration=0.025:offset=%.6f" % (31 / 60), fg)
        # PAL 30 ms = 1.5 frames, 0.640 - 0.030 = 0.610 s exact: as before
        _, fg, _ = ve.build_filtergraph(series_lens([32, 96], ["crossfade"], 30), ve.Options())
        self.assertIn("xfade=transition=fade:duration=0.030:offset=0.610", fg)


class JoinTimeBaseTests(unittest.TestCase):
    """xfade after a concat (cut, fade, card): both inputs get timestamps by frame order
    on the output raster (nominal 1/50 like a segment)."""

    def test_crossfade_after_concat(self):
        sc = make_sidecar([(0, 100, "none"), (100, 200, "cut"), (200, 300, "crossfade"),
                           (300, 400, "crossfade")])
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertIn("[cv1]settb=1/50,setpts=N*1[xa2];[v2]settb=1/50,setpts=N*1[xb2];"
                      "[xa2][xb2]xfade=", fg)
        # the xfade output has the time base 1/50 of the segments: no conversion
        # before the next crossfade
        self.assertIn("[cv2][v3]xfade=", fg)
        self.assertNotIn("AVTB", fg)

    def test_no_conversion_without_concat(self):
        # crossfades straight after the first segment or after another crossfade
        # worked before: their filtergraph stays as it was
        sc = make_sidecar([(0, 100, "none"), (100, 200, "crossfade"), (200, 300, "crossfade"),
                           (300, 400, "cut")])
        _, fg, _ = ve.build_filtergraph(sc, ve.Options())
        self.assertNotIn("settb=", fg)
        self.assertIn("[v0][v1]xfade=", fg)
        self.assertIn("[cv1][v2]xfade=", fg)


def measure_hz(x, rate, a, b, f_guess):
    """Tone frequency in samples [a, b): rising zero crossings after removing a
    moving average over one period, crossing times by linear interpolation."""
    w = max(2, int(round(rate / f_guess)))
    pref = [0]
    for v in x:
        pref.append(pref[-1] + v)
    half = w // 2
    times, prev = [], None
    for i in range(a, b):
        cur = x[i] - (pref[i - half + w] - pref[i - half]) / w
        if prev is not None and prev < 0.0 <= cur:
            times.append((i - 1) + (-prev) / (cur - prev))
        prev = cur
    return (len(times) - 1) * rate / (times[-1] - times[0])


@unittest.skipUnless(find_ffmpeg(), "ffmpeg not available")
class E2ETests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ffmpeg = find_ffmpeg()
        cls.ffprobe = os.path.join(os.path.dirname(cls.ffmpeg),
                                   os.path.basename(cls.ffmpeg).replace("ffmpeg", "ffprobe"))
        if not os.path.exists(cls.ffprobe):
            cls.ffprobe = shutil.which("ffprobe")
        cls.tmp = tempfile.mkdtemp()
        for name, size, rate in (("p1.avi", "928x288", 50), ("p2.avi", "928x288", 50),
                                 ("d1.avi", "928x576", 50), ("n1.avi", "704x464", 60)):
            subprocess.run(
                [cls.ffmpeg, "-y", "-v", "error",
                 "-f", "lavfi", "-i", "testsrc2=s=%s:r=%d:d=6" % (size, rate),
                 "-f", "lavfi", "-i", "sine=f=440:r=48000:d=6",
                 "-ac", "2", "-c:v", "mpeg4", "-q:v", "2",
                 "-c:a", "pcm_s16le", os.path.join(cls.tmp, name)],
                check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def probe(self, path):
        out = subprocess.run(
            [self.ffprobe, "-v", "error", "-show_entries",
             "stream=codec_type,width,height,r_frame_rate:format=duration",
             "-of", "json", path], capture_output=True, text=True, check=True).stdout
        return json.loads(out)

    def export(self, transition, extra=(), sc=None):
        # two parts of 300 frames each, segments 0..100 and 400..550 (second part)
        if sc is None:
            sc = make_sidecar([(0, 100, "none"), (400, 550, "none")],
                              parts=[{"file": "p1.avi", "first_frame": 0},
                                     {"file": "p2.avi", "first_frame": 300}])
        side = os.path.join(self.tmp, "t.cuts.json")
        with open(side, "w") as f:
            json.dump(sc, f)
        out = os.path.join(self.tmp, "o_%s.mp4" % transition)
        rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg,
                     "--transition", transition, "--transition-ms", "500"] + list(extra))
        self.assertEqual(rc, 0)
        return self.probe(out)

    def check(self, info, expected, rate="50/1"):
        v = [s for s in info["streams"] if s["codec_type"] == "video"][0]
        self.assertEqual((v["width"], v["height"]), (1920, 1080))
        self.assertEqual(v["r_frame_rate"], rate)
        self.assertAlmostEqual(float(info["format"]["duration"]), expected, delta=0.06)

    def test_e2e_fade(self):
        self.check(self.export("fade"), 5.0)

    def test_e2e_crossfade(self):
        self.check(self.export("crossfade"), 4.5)

    def test_e2e_cut(self):
        self.check(self.export("cut"), 5.0)

    def test_e2e_crossfade_after_cut(self):
        # none, cut, crossfade, crossfade: ffmpeg used to refuse the xfade after the
        # concat (time base 1/1000000 against 1/50); 4 x 100 frames - 2 x 0.5 s
        sc = make_sidecar([(0, 100, "none"), (100, 200, "cut"), (200, 300, "crossfade"),
                           (300, 400, "crossfade")],
                          parts=[{"file": "p1.avi", "first_frame": 0},
                                 {"file": "p2.avi", "first_frame": 300}])
        side = os.path.join(self.tmp, "join.cuts.json")
        with open(side, "w") as f:
            json.dump(sc, f)
        out = os.path.join(self.tmp, "o_join.mp4")
        rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg,
                     "--transition-ms", "500"])
        self.assertEqual(rc, 0)
        self.check(self.probe(out), 7.0)

    def test_e2e_v2_line_doubled(self):
        # version 2: 928x576 AVI with doubled lines, canvas crop (640x400)
        sc = make_sidecar_v2([(0, 100, "none"), (150, 250, "none")],
                             parts=[{"file": "d1.avi", "first_frame": 0}])
        self.check(self.export("fade", ["--crop", "canvas"], sc), 4.0)

    def test_e2e_v4_mz1500_60fps(self):
        # version 4 (MZ-1500 / MZ-700 NTSC): 704x464 AVI at 60 fps, canvas crop,
        # 60 fps output; segments 0..120 and 180..300 = 4 s with a fade
        sc = make_sidecar_v4("mz1500", [(0, 120, "none"), (180, 300, "none")],
                             parts=[{"file": "n1.avi", "first_frame": 0}])
        self.check(self.export("fade", ["--crop", "canvas"], sc), 4.0, "60/1")

    def test_e2e_empty_part_missing(self):
        # empty parts whose files are gone: one in the middle (no frames - same
        # first_frame as the next part) and a trailing one listed by an older
        # emulator (retake to its first frame + stop); the export ignores both
        sc = make_sidecar([(0, 100, "none"), (400, 600, "none")],
                          parts=[{"file": "p1.avi", "first_frame": 0},
                                 {"file": "gone_002.avi", "first_frame": 300},
                                 {"file": "p2.avi", "first_frame": 300},
                                 {"file": "gone_004.avi", "first_frame": 600}])
        self.check(self.export("fade", sc=sc), 6.0)

    def test_e2e_card(self):
        font = "C:/Windows/Fonts/consola.ttf"
        if not os.path.exists(font):
            self.skipTest("no font")
        self.check(self.export("card", ["--card-text", "Level 2: it's 100%", "--font", font]), 7.0)

    def crystal_export(self, sc, name, transition="cut"):
        """Export `sc` with --clock crystal; return (path, video stream info with frame count)."""
        side = os.path.join(self.tmp, name + ".cuts.json")
        with open(side, "w") as f:
            json.dump(sc, f)
        out = os.path.join(self.tmp, name + ".mp4")
        rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg,
                     "--transition", transition, "--transition-ms", "500", "--clock", "crystal"])
        self.assertEqual(rc, 0)
        info = json.loads(subprocess.run(
            [self.ffprobe, "-v", "error", "-count_frames", "-select_streams", "v:0",
             "-show_entries", "stream=r_frame_rate,avg_frame_rate,nb_read_frames,duration",
             "-of", "json", out], capture_output=True, text=True, check=True).stdout)
        return out, info["streams"][0]

    def audio_left(self, path):
        """Left channel of the audio (48 kHz s16le) as a list of ints."""
        raw = subprocess.run([self.ffmpeg, "-v", "error", "-i", path, "-map", "0:a", "-ac", "2",
                              "-f", "s16le", "-"], capture_output=True, check=True).stdout
        n = len(raw) // 4
        return list(struct.unpack("<%dh" % (2 * n), raw[:4 * n])[0::2])

    def test_e2e_crystal_pal(self):
        # 300 frames of a 50 fps AVI with a 440 Hz tone -> 300 frames at 17734475/354432,
        # tone 440 x 709379/708864 Hz (+1.257 cent)
        sc = with_clock(make_sidecar([(0, 300, "none")],
                                     parts=[{"file": "p1.avi", "first_frame": 0}]), "pal")
        out, v = self.crystal_export(sc, "crystal_pal")
        self.assertEqual((v["r_frame_rate"], v["avg_frame_rate"]),
                         ("17734475/354432", "17734475/354432"))
        self.assertEqual(int(v["nb_read_frames"]), 300)
        self.assertAlmostEqual(float(v["duration"]), 300 * 354432 / 17734475, delta=1e-4)
        x = self.audio_left(out)
        # whole sound: 288000 AVI samples x 708864/709379 (not cut to whole milliseconds)
        self.assertLessEqual(abs(len(x) - 288000 * 708864 / 709379), 2, len(x))
        f = measure_hz(x, 48000, 24000, 48000 * 5, 440)
        self.assertLess(abs(1200 * math.log2(f / (440 * 709379 / 708864))), 0.1, f)

    def test_e2e_crystal_ntsc_transitions(self):
        # 60 fps AVI (MZ-1500, clock from the platform), crossfade and fade:
        # 120 + 120 frames, 0.5 s crossfade, rate 3579545/59736
        sc = make_sidecar_v4("mz1500", [(0, 120, "none"), (180, 300, "crossfade")],
                             parts=[{"file": "n1.avi", "first_frame": 0}])
        out, v = self.crystal_export(sc, "crystal_ntsc", "crossfade")
        self.assertEqual(v["r_frame_rate"], "3579545/59736")
        exp = 240 * 59736 / 3579545 - 0.5
        self.assertAlmostEqual(float(v["duration"]), exp, delta=0.04)
        x = self.audio_left(out)
        f = measure_hz(x, 48000, 12000, 48000, 440)
        self.assertLess(abs(1200 * math.log2(f / (440 * 715909 / 716832))), 0.1, f)

    def test_e2e_crystal_card(self):
        # title card in crystal mode: 100 + 2 s card + 100 frames, PAL
        sc = with_clock(make_sidecar([(0, 100, "none"), (400, 500, "card")],
                                     parts=[{"file": "p1.avi", "first_frame": 0},
                                            {"file": "p2.avi", "first_frame": 300}]), "pal")
        _, v = self.crystal_export(sc, "crystal_card", "card")
        self.assertEqual(v["r_frame_rate"], "17734475/354432")
        self.assertAlmostEqual(float(v["duration"]), 200 * 354432 / 17734475 + 2.0, delta=0.04)

    def flash_source(self, name, frame):
        """Blue 928x288 AVI (50 fps, 4 s) with one white frame and a 2200 Hz tone."""
        path = os.path.join(self.tmp, name)
        if not os.path.exists(path):
            subprocess.run(
                [self.ffmpeg, "-y", "-v", "error", "-f", "lavfi", "-i",
                 "color=c=blue:s=928x288:r=50:d=4,drawbox=color=white:t=fill:enable='eq(n,%d)'"
                 % frame, "-f", "lavfi", "-i", "sine=f=2200:r=48000:d=4", "-ac", "2",
                 "-c:v", "mpeg4", "-q:v", "2", "-c:a", "pcm_s16le", path], check=True)
        return name

    def export_series(self, src, transitions, clock, ms=140, markers=(), extra=None):
        """Export consecutive 32-frame segments of `src`; return (mp4, video info, audio info)."""
        sc = dict(series(transitions, markers=markers), transition_ms=ms, default_transition="cut",
                  parts=[{"file": src, "first_frame": 0}])
        sc.update(extra or {})
        tag = "ser_%s_%s_%s%s" % (clock, src[:-4], "_".join(t[:2] for t in transitions),
                                  "_x" if extra else "")
        side = os.path.join(self.tmp, tag + ".cuts.json")
        with open(side, "w") as f:
            json.dump(sc, f)
        out = os.path.join(self.tmp, tag + ".mp4")
        rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg,
                     "--crf", "26", "--clock", clock])
        self.assertEqual(rc, 0)
        info = json.loads(subprocess.run(
            [self.ffprobe, "-v", "error", "-count_frames", "-show_entries",
             "stream=codec_type,nb_read_frames,duration", "-of", "json", out],
            capture_output=True, text=True, check=True).stdout)["streams"]
        v = [x for x in info if x["codec_type"] == "video"][0]
        a = [x for x in info if x["codec_type"] == "audio"][0]
        return out, v, a

    def gray_levels(self, path):
        """Mean gray level (0-255) of every output frame."""
        return list(subprocess.run(
            [self.ffmpeg, "-v", "error", "-i", path, "-map", "0:v", "-vf", "scale=1:1,format=gray",
             "-fps_mode", "passthrough", "-f", "rawvideo", "-"],
            capture_output=True, check=True).stdout)

    def test_e2e_crystal_card_series(self):
        # 6 x 32 frames, 5 cards of 2 s, flash on input frame 150, chapter there:
        # 692 frames, flash on output frame 550 = 10.992 s, chapter 00:10, both
        # tracks as long as the frames (6a81eb87: 697 frames, flash 554, plan 10.998 s)
        src = self.flash_source("flash150.avi", 150)
        out, v, a = self.export_series(src, ["none"] + ["card"] * 5, "crystal",
                                       markers=[(150, "Flash")])
        fps = 17734475 / 354432
        self.assertEqual(int(v["nb_read_frames"]), 692)
        self.assertAlmostEqual(float(v["duration"]), 692 / fps, delta=1e-4)
        self.assertAlmostEqual(float(a["duration"]), 692 / fps, delta=1e-3)
        levels = self.gray_levels(out)
        self.assertEqual(levels.index(max(levels)), 550)
        with open(os.path.splitext(out)[0] + ".chapters.txt", encoding="utf-8") as f:
            self.assertEqual(f.read().split(), ["00:00", "Start", "00:10", "Flash"])

    def test_e2e_crystal_crossfade_series(self):
        # one 140 ms crossfade (57 frames, last output frame = last input frame 63)
        # and five (157 frames); video and audio of the same length
        fps = 17734475 / 354432
        src = self.flash_source("flash63.avi", 63)
        out, v, a = self.export_series(src, ["none", "crossfade"], "crystal")
        self.assertEqual(int(v["nb_read_frames"]), 57)
        self.assertAlmostEqual(float(v["duration"]), 57 / fps, delta=1e-4)
        self.assertAlmostEqual(float(a["duration"]), 57 / fps, delta=1e-3)
        levels = self.gray_levels(out)
        self.assertEqual(len(levels), 57)
        self.assertEqual(levels.index(max(levels)), 56)
        src = self.flash_source("flash150.avi", 150)
        out, v, a = self.export_series(src, ["none"] + ["crossfade"] * 5, "crystal",
                                       markers=[(150, "Flash")])
        self.assertEqual(int(v["nb_read_frames"]), 157)
        self.assertAlmostEqual(float(v["duration"]), 157 / fps, delta=1e-4)
        self.assertAlmostEqual(float(a["duration"]), 157 / fps, delta=1e-3)

    def export_lens(self, sc, name):
        """Export `sc` with --clock crystal; return (frames, audio samples, fps)."""
        side = os.path.join(self.tmp, name + ".cuts.json")
        with open(side, "w") as f:
            json.dump(sc, f)
        out = os.path.join(self.tmp, name + ".mp4")
        rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg,
                     "--crf", "37", "--clock", "crystal"])
        self.assertEqual(rc, 0)
        info = json.loads(subprocess.run(
            [self.ffprobe, "-v", "error", "-count_frames", "-select_streams", "v:0",
             "-show_entries", "stream=nb_read_frames", "-of", "json", out],
            capture_output=True, text=True, check=True).stdout)["streams"][0]
        return int(info["nb_read_frames"]), len(self.audio_left(out))

    def test_e2e_crystal_crossfade_after_joined_segments(self):
        # the cases of the second external review: 5f8c1bab gave 385 frames and
        # 369331 samples (PAL), 65 frames (NTSC)
        fps = Fraction(17734475, 354432)
        sc = series_lens([43, 39, 37, 38, 45], ["card", "crossfade", "card", "crossfade"], 175,
                         parts=[{"file": "p1.avi", "first_frame": 0}])
        frames, samples = self.export_lens(sc, "edge_pal_cards_blend")
        exp = 202 - 2 * round(fps * Fraction(175, 1000)) + round(4 * fps)
        self.assertEqual((frames, exp), (384, 384))
        self.assertLessEqual(abs(samples - round(exp * 48000 / fps)), 2, samples)
        fps = Fraction(3579545, 59736)
        sc = series_lens([1, 36, 35], ["cut", "crossfade"], 140, platform="mz1500",
                         parts=[{"file": "n1.avi", "first_frame": 0}])
        frames, samples = self.export_lens(sc, "edge_ntsc_one_before")
        self.assertEqual(frames, 64)
        self.assertLessEqual(abs(samples - round(64 * 48000 / fps)), 2, samples)

    def test_e2e_crystal_crossfade_below_half_frame(self):
        # 1 ms and 9 ms on PAL: a cut, all 64 frames (5f8c1bab: ffmpeg error acrossfade=ns=0)
        fps = Fraction(17734475, 354432)
        for ms in (1, 9):
            sc = series_lens([32, 32], ["crossfade"], ms,
                             parts=[{"file": "p1.avi", "first_frame": 0}])
            frames, samples = self.export_lens(sc, "edge_short%d" % ms)
            self.assertEqual(frames, 64)
            self.assertLessEqual(abs(samples - round(64 * 48000 / fps)), 2, samples)

    def test_e2e_nominal_crossfade_below_half_frame(self):
        # PAL 1 ms: 8a31236b and 2.0.7 wrote 34 of 64 frames (0.68 s against 1.279 s of sound)
        sc = series_lens([32, 32], ["crossfade"], 1, parts=[{"file": "p1.avi", "first_frame": 0}])
        side = os.path.join(self.tmp, "nom_short1.cuts.json")
        with open(side, "w") as f:
            json.dump(sc, f)
        out = os.path.join(self.tmp, "nom_short1.mp4")
        rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg, "--crf", "37"])
        self.assertEqual(rc, 0)
        info = json.loads(subprocess.run(
            [self.ffprobe, "-v", "error", "-count_frames", "-select_streams", "v:0",
             "-show_entries", "stream=nb_read_frames", "-of", "json", out],
            capture_output=True, text=True, check=True).stdout)["streams"][0]
        self.assertEqual(int(info["nb_read_frames"]), 64)
        self.assertEqual(len(self.audio_left(out)), 64 * 960)

    def test_e2e_nominal_short_crossfade_after_cut(self):
        # 16 + 16 + 32 frames, cut and a crossfade of 0.75 frame (PAL 15 ms, NTSC
        # 12 ms): 63 frames (b6aa9658: 34 - the xfade offset 625 ms fell between
        # two frames after the concat and the rest of the last clip was dropped)
        for ms, platform, part in ((15, None, "p1.avi"), (12, "mz1500", "n1.avi")):
            sc = series_lens([16, 16, 32], ["cut", "crossfade"], ms, platform=platform,
                             parts=[{"file": part, "first_frame": 0}])
            name = "nom_join_%d" % ms
            side = os.path.join(self.tmp, name + ".cuts.json")
            with open(side, "w") as f:
                json.dump(sc, f)
            out = os.path.join(self.tmp, name + ".mp4")
            rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg,
                         "--crf", "37"])
            self.assertEqual(rc, 0)
            info = json.loads(subprocess.run(
                [self.ffprobe, "-v", "error", "-count_frames", "-select_streams", "v:0",
                 "-show_entries", "stream=nb_read_frames", "-of", "json", out],
                capture_output=True, text=True, check=True).stdout)["streams"][0]
            self.assertEqual(int(info["nb_read_frames"]), 63, ms)

    def test_e2e_fade_zero_keeps_picture_and_sound(self):
        # fade with 0 ms between two 16-frame clips: the second clip starts with its
        # picture and its sound (8a31236b: black first frame, tone -23 dB lower)
        for clock in ("nominal", "crystal"):
            sc = series_lens([16, 16], ["fade"], 0, parts=[{"file": "p1.avi", "first_frame": 0}])
            name = "fade0_%s" % clock
            side = os.path.join(self.tmp, name + ".cuts.json")
            with open(side, "w") as f:
                json.dump(sc, f)
            out = os.path.join(self.tmp, name + ".mp4")
            rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg,
                         "--crf", "37", "--clock", clock])
            self.assertEqual(rc, 0)
            levels = self.gray_levels(out)
            self.assertEqual(len(levels), 32)
            self.assertGreater(min(levels), 30, levels)
            x = self.audio_left(out)
            spf = 960 if clock == "nominal" else 959

            def rms(a, b):
                w = x[a * spf:b * spf]
                return 20 * math.log10(math.sqrt(sum(v * v for v in w) / len(w)) / 32768.0)
            self.assertLess(abs(rms(17, 21) - rms(2, 6)), 1.0, (rms(17, 21), rms(2, 6)))

    def test_e2e_nominal_fps_not_in_lowest_terms(self):
        # fps written as 100/2: cut, crossfade, crossfade (175 ms) exports like 50/1
        # (ca6303d3: ffmpeg refused the second xfade, time base 1/100 against 1/50)
        counts = []
        for num, den in ((50, 1), (100, 2)):
            sc = dict(series_lens([16, 16, 32, 64], ["cut", "crossfade", "crossfade"], 175,
                                  parts=[{"file": "p1.avi", "first_frame": 0}]),
                      fps_num=num, fps_den=den)
            name = "ratio_%d_%d" % (num, den)
            side = os.path.join(self.tmp, name + ".cuts.json")
            with open(side, "w") as f:
                json.dump(sc, f)
            out = os.path.join(self.tmp, name + ".mp4")
            rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg,
                         "--crf", "37"])
            self.assertEqual(rc, 0)
            counts.append(len(self.gray_levels(out)))
        self.assertEqual(counts[0], counts[1])

    def marker_source(self, name, size, rate):
        """128 frames: 120 gray, the last 8 white, with a 1200 Hz tone (the review source)."""
        path = os.path.join(self.tmp, name)
        if not os.path.exists(path):
            subprocess.run(
                [self.ffmpeg, "-y", "-v", "error", "-f", "lavfi", "-i",
                 "nullsrc=s=16x16:r=%d,trim=end_frame=128,geq=lum='if(gte(N,120),235,92)':"
                 "cb=128:cr=128,scale=%s:flags=neighbor" % (rate, size),
                 "-f", "lavfi", "-i", "sine=f=1200:r=48000:d=%.9f" % (128 / rate), "-ac", "2",
                 "-c:v", "ffv1", "-c:a", "pcm_s16le", path], check=True)
        return name

    def test_e2e_nominal_crossfade_chain(self):
        # two short crossfades in a row (32 + 32 + 64 frames) and six (6 x 16 + 32):
        # the picture keeps the end of the last clip (ca6303d3: 66 and 34 frames,
        # 3 or 0 of the 8 white frames)
        cases = (("pal", [32, 32, 64], 2, 11, 127), ("pal", [32, 32, 64], 2, 15, 127),
                 ("ntsc", [32, 32, 64], 2, 12, 127), ("pal", [16] * 6 + [32], 6, 11, 125))
        for tv, lens, n, ms, frames in cases:
            if tv == "pal":
                src, plat, spf = self.marker_source("mark_pal.avi", "928:288", 50), None, 960
            else:
                src, plat, spf = self.marker_source("mark_ntsc.avi", "704:464", 60), "mz1500", 800
            sc = series_lens(lens, ["crossfade"] * n, ms, platform=plat,
                             parts=[{"file": src, "first_frame": 0}])
            name = "chain_%s_%d_%d" % (tv, n, ms)
            side = os.path.join(self.tmp, name + ".cuts.json")
            with open(side, "w") as f:
                json.dump(sc, f)
            out = os.path.join(self.tmp, name + ".mp4")
            rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg,
                         "--crf", "37"])
            self.assertEqual(rc, 0)
            levels = self.gray_levels(out)
            self.assertEqual(len(levels), frames, (tv, n, ms))
            # mean gray of the whole 1080p frame (black padding): white frames are the
            # brightest ones, gray ones much darker
            white = max(levels)
            self.assertGreater(white, 2 * min(levels) + 20, levels[-10:])
            self.assertEqual(sum(v >= white - 3 for v in levels), 8, (tv, n, ms, levels[-10:]))
            self.assertTrue(all(v >= white - 3 for v in levels[-8:]), (tv, n, ms, levels[-10:]))
            # the sound keeps the exact overlaps: 128 frames - n x D
            exp = 128 * spf - n * ms * 48
            self.assertLessEqual(abs(len(self.audio_left(out)) - exp), n + 1, (tv, n, ms))

    def export_marker(self, tv, lens, transitions, ms, name):
        """Export clips of the 128-frame marker source (nominal); return (levels, left channel)."""
        if tv == "pal":
            src, plat = self.marker_source("mark_pal.avi", "928:288", 50), None
        else:
            src, plat = self.marker_source("mark_ntsc.avi", "704:464", 60), "mz1500"
        sc = series_lens(lens, transitions, ms, platform=plat, parts=[{"file": src, "first_frame": 0}])
        side = os.path.join(self.tmp, name + ".cuts.json")
        with open(side, "w") as f:
            json.dump(sc, f)
        out = os.path.join(self.tmp, name + ".mp4")
        rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg, "--crf", "37"])
        self.assertEqual(rc, 0)
        return self.gray_levels(out), self.audio_left(out)

    def assert_white_end(self, levels, frames, what):
        white = max(levels)
        self.assertEqual(len(levels), frames, what)
        self.assertEqual(sum(v >= white - 3 for v in levels), 8, (what, levels[-10:]))
        self.assertTrue(all(v >= white - 3 for v in levels[-8:]), (what, levels[-10:]))

    def test_e2e_nominal_cut_after_short_crossfades(self):
        # 4 x 32 frames, two short crossfades and a cut (PAL 15 ms, NTSC 12 ms): the
        # tone goes on through the cut (0c789286: 10 / 7.33 ms of silence, 121920 /
        # 101600 samples); six 15 ms crossfades with the middle clips split by cuts
        def rms(x, a, b):
            w = x[a:b]
            return 20 * math.log10(math.sqrt(sum(v * v for v in w) / len(w)) / 32768.0)
        for tv, ms, spf in (("pal", 15, 960), ("ntsc", 12, 800)):
            levels, x = self.export_marker(tv, [32] * 4, ["crossfade", "crossfade", "cut"], ms,
                                           "cutafter_%s" % tv)
            self.assert_white_end(levels, 127, tv)
            cut = 96 * spf - 2 * ms * 48
            before, inside = rms(x, cut - 480, cut - 240), rms(x, cut + 48, cut + 288)
            self.assertLess(abs(inside - before), 1.0, (tv, before, inside))
            exp = 128 * spf - 2 * ms * 48
            self.assertLessEqual(abs(len(x) - exp), 2, (tv, len(x), exp))
        levels, x = self.export_marker("pal", [16] + [8] * 10 + [32],
                                       ["crossfade", "cut"] * 5 + ["crossfade"], 15, "split_six")
        self.assert_white_end(levels, 124, "six")
        self.assertLessEqual(abs(len(x) - (128 * 960 - 6 * 15 * 48)), 3, len(x))

    def test_e2e_nominal_half_step_consistent(self):
        # NTSC 32 + 96 frames, one 25 ms crossfade (126.5 frames), with and without the
        # second clip split by a cut: 127 frames both (0c789286: 126 and 127)
        for name, lens, tr in (("half_one", [32, 96], ["crossfade"]),
                               ("half_split", [32, 32, 64], ["crossfade", "cut"])):
            levels, x = self.export_marker("ntsc", lens, tr, 25, name)
            self.assert_white_end(levels, 127, name)
            self.assertLessEqual(abs(len(x) - (128 * 800 - 25 * 48)), 2, (name, len(x)))

    def rms_db(self, path):
        """RMS level of the left channel between 0.2 s and 1.6 s [dBFS]."""
        x = self.audio_left(path)[9600:76800]
        return 20 * math.log10(math.sqrt(sum(v * v for v in x) / len(x)) / 32768.0)

    def test_e2e_crystal_low_intermediate_rate(self):
        # clock fields with crystal / nominal = 1201/1200: the 2200 Hz tone keeps its
        # level (6a81eb87 resampled to 1200 Hz: -68 dB instead of -24 dB) and the length
        src = self.flash_source("flash150.avi", 150)
        out_n, _, _ = self.export_series(src, ["none", "cut", "cut"], "nominal")
        odd = {"gdg_clk_hz": 17721600, "ticks_per_frame": 354432, "real_clk_hz": 17736368}
        out_c, v, a = self.export_series(src, ["none", "cut", "cut"], "crystal", extra=odd)
        self.assertLess(abs(self.rms_db(out_c) - self.rms_db(out_n)), 1.0,
                        (self.rms_db(out_c), self.rms_db(out_n)))
        n_exp = 96 * 960 * 1200 / 1201
        self.assertLessEqual(abs(len(self.audio_left(out_c)) - n_exp), 2)

    def frame_rgb(self, path, t):
        """Decode one output frame at time t as raw RGB24 bytes (1920x1080)."""
        return subprocess.run(
            [self.ffmpeg, "-v", "error", "-ss", "%.3f" % t, "-i", path, "-frames:v", "1",
             "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
            capture_output=True, check=True).stdout

    @staticmethod
    def region_mean(rgb, x0, y0, x1, y1, width=1920):
        """Mean value of all RGB components in the rectangle [x0,x1) x [y0,y1)."""
        total, count = 0, 0
        for y in range(y0, y1):
            row = rgb[(y * width + x0) * 3:(y * width + x1) * 3]
            total += sum(row)
            count += len(row)
        return total / count

    def test_e2e_state_overlay_icons(self):
        # sidecar v3: pause with frozen picture at frames 50..150, real-time from 200
        font = "C:/Windows/Fonts/seguisym.ttf"
        if not os.path.exists(font):
            self.skipTest("no font with the play symbol")
        ev = ((0, "timebase", "emulated"), (0, "speed", "100"),
              (50, "pause_start", "user"), (150, "pause_end", ""),
              (200, "timebase", "realtime"))
        sc = make_sidecar_v3([(0, 250, "none")], parts=[{"file": "d1.avi", "first_frame": 0}],
                             events=ev)
        side = os.path.join(self.tmp, "ov.cuts.json")
        with open(side, "w") as f:
            json.dump(sc, f)
        out = os.path.join(self.tmp, "o_overlay.mp4")
        rc = ve.run([side, "-o", out, "--target", "1080p", "--ffmpeg", self.ffmpeg,
                     "--state-overlay", "icons", "--font", font])
        self.assertEqual(rc, 0)
        self.check(self.probe(out), 5.0)
        g = ve.overlay_geometry(1920, 1080)
        bx, by, bw, bh = g["bars"][0]
        bar = (bx + 1, by + 1, bx + bw - 1, by + bh - 1)
        # the corner of the 1080p output is black padding: pause bars only while paused
        self.assertGreater(self.region_mean(self.frame_rgb(out, 2.0), *bar), 200)
        self.assertLess(self.region_mean(self.frame_rgb(out, 0.5), *bar), 40)
        self.assertLess(self.region_mean(self.frame_rgb(out, 3.5), *bar), 40)
        # "real-time" text (with its box) appears in the top right corner from frame 200
        tx = (1920 - g["margin"] - 8 * g["unit"], g["margin"], 1920 - g["margin"], g["margin"] + g["unit"])
        self.assertGreater(self.region_mean(self.frame_rgb(out, 4.5), *tx),
                           self.region_mean(self.frame_rgb(out, 3.5), *tx) + 5)


if __name__ == "__main__":
    unittest.main()
