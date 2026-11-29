#!/usr/bin/env python3
"""E2E test: export video záznamu s ``--clock crystal`` (tempo a výška skutečného počítače).

Soubor AVI video záznamu má jmenovitou snímkovou frekvenci (50 nebo 60
snímků za sekundu); exportní skript ``docs/tools/videorec_export.py``
s volbou ``--clock crystal`` přečasuje obraz na snímkovou frekvenci podle
krystalu (PAL 17734475/354432, NTSC 3579545/59736) a zvuk na rychlost
krystal / jmenovitý takt. Test nahraje krátký záznam v emulačním čase
a ověří výsledné MP4.

Pro každou nalezenou binárku (mz800emu povinně, mz1500emu, mz700emu-pal,
mz700emu-ntsc volitelně) a navíc pro mz800emu se zapnutým bitem CKSW:

  1  program v RAM od 3000h: na každé hraně /VBLK (PC7 obvodu 8255)
     zvýší čítač a přebarví textové řádky 12 a 13 podle čítače (každý
     snímek je jiný, čítač modulo 64; řádek 14 na začátku vyčistí); po
     MARK_FRAMES snímcích zapne tón CTC0 (režim 3, dělič N předem
     nastavený, PC0 = 1, GATE0 = 1) a týmž průchodem obarví řádek 14 bíle
     (obrazová značka náběhu tónu);
  2  záznam v emulačním čase, stop; sidecar má pole taktu (gdg_clk_hz,
     ticks_per_frame, real_clk_hz, frames_per_sec_real_num / _den) s hodnotami
     platformy;
  3  export s ``--clock crystal``: ffprobe ukazuje r_frame_rate
     i avg_frame_rate zlomkem krystalu, počet snímků = počet snímků AVI,
     délka obrazu = snímky / snímková frekvence krystalu; posloupnost čítače
     v MP4 je přesně ta z AVI (žádný snímek zahozený ani zdvojený); vzorků
     zvuku je vzorky AVI x jmenovitý takt / krystal do +-2 (zvuk se neořízne
     na celé milisekundy, -movie_timescale); výška
     tónu = krystal / 16 / N do +-PITCH_TOL_CENTS; náběh tónu proti prvnímu
     snímku se značkou do 1 snímku a o nejvýš SYNC_DRIFT_TOL_S jinak než
     v AVI (přepočteno na čas krystalu);
  4  export bez volby: 50/1 nebo 60/1 a výška tónu podle jmenovitého taktu
     (stav jako dosud).

Na MZ-800 s CKSW = 1 (port 07CFh, bit 7; snímek 349440 taktů) drží záznam
v emulačním čase pevný rastr 354432 taktů, takže asi každý 70. zkrácený
snímek do AVI nejde; export s krystalem zachová přesně snímky AVI a výšku
tónu podle krystalu (CTC0 běží z krystalu bez ohledu na CKSW).

Kmitočet se měří přes náběžné průchody nulou po odečtení klouzavého průměru
přes jednu periodu (lineární interpolace mezi vzorky), jen standardní
knihovna. Vyžaduje ffmpeg a ffprobe (PATH, VIDEOREC_FFMPEG nebo MSYS2
UCRT64), jinak SKIP. Proces emulátoru běží izolovaně (dočasný --cfg-dir
a --work-dir, --no-save-ini); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu nebo ffmpeg).
"""

import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from fractions import Fraction
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent
#: Testovaný exportní skript.
_EXPORT = _REPO_ROOT / "docs" / "tools" / "videorec_export.py"

#: Adresa programu v RAM.
_PROG = 0x3000
#: Snímků programu od spuštění do značky (náběh tónu a bílý řádek 14).
MARK_FRAMES = 200
#: Snímků před startem záznamu (doznění pípnutí ROM po resetu a střídavé vazby).
_PREROLL = 150
#: Snímků záznamu (asi 50 před značkou, zbytek s tónem; asi 6 s).
_REC_FRAMES = 300
#: Vzorkovací kmitočet zvuku záznamu (výchozí [VIDEOREC] audio_rate).
_RATE = 48000
#: Tolerance výšky tónu [cent] (rozdíl krystalu a jmenovitého taktu je 1,26 / 2,23 centu).
PITCH_TOL_CENTS = 0.1
#: Největší rozdíl posunu zvuku proti obrazu mezi MP4 a AVI [s].
SYNC_DRIFT_TOL_S = 0.003
#: Vynechaný začátek tónu před měřením výšky [s] a rezerva před koncem [s].
_SKIP_S, _TAIL_S = 0.5, 0.2

#: Platformy: binárka, krystal [Hz], takty snímku, jmenovité fps, dělič CTC0 N.
_PLATFORMS = (
    ("mz800emu", 17734475, 354432, 50, 2519),
    ("mz1500emu", 14318180, 238944, 60, 2034),
    ("mz700emu-pal", 17734475, 354432, 50, 2519),
    ("mz700emu-ntsc", 14318180, 238944, 60, 2034),
)

#: Barvy 0 až 7, jak je zapisuje AVI (viz test_videorec_e2e.py); hodnota pixelu = nejbližší barva.
_PAL8 = [(0, 0, 0), (0, 140, 232), (255, 0, 0), (240, 84, 204), (84, 255, 84),
         (128, 255, 255), (255, 255, 40), (255, 255, 255)]


def _assemble(items):
    """Sestaví program z bajtů (str hex) a návěští; ("JR", cc, návěští) = relativní skok.

    @param items Seznam: str s hex bajty, ("L", jméno) návěští, ("JR", opcode, jméno).
    @return bytes programu.
    """
    labels, pos = {}, 0
    for it in items:
        if isinstance(it, str):
            pos += len(bytes.fromhex(it))
        elif it[0] == "L":
            labels[it[1]] = pos
        else:
            pos += 2
    out, pos = bytearray(), 0
    for it in items:
        if isinstance(it, str):
            b = bytes.fromhex(it)
            out += b
            pos += len(b)
        elif it[0] == "JR":
            rel = labels[it[2]] - (pos + 2)
            if not -128 <= rel <= 127:
                raise ValueError("JR out of range")
            out += bytes((it[1], rel & 0xFF))
            pos += 2
    return bytes(out)


def _program(n, cksw):
    """Program čítače snímků se značkou a tónem CTC0 (viz docstring modulu).

    @param n     Dělič CTC0.
    @param cksw  True = nejdřív zapnout bit CKSW (jen MZ-800: OUT 07CFh, 80h).
    """
    items = ["F3",                              # DI
             "3E00" "3203E0" "3208E0",          # PC0 = 0, GATE0 = 0 (ticho)
             "3E36" "3207E0",                   # CT0 režim 3, LSB a MSB
             f"3E{n & 0xFF:02X}" "3204E0" f"3E{n >> 8:02X}" "3204E0"]
    if cksw:
        items.append("01CF07" "3E80" "ED79")    # LD BC,07CFh; LD A,80h; OUT (C),A
    items += ["AF" "2130DA" "0628",             # řádek 14 (0DA30h) černě (na MZ-800 je tam text IPL)
              ("L", "L0"), "77" "23", ("JR", 0x10, "L0")]
    items += ["1E00", f"16{MARK_FRAMES:02X}",   # E = čítač, D = snímků do značky
              ("L", "L1"), "3A02E0" "17", ("JR", 0x30, "L1"),   # čekej na PC7 = 1
              ("L", "L2"), "3A02E0" "17", ("JR", 0x38, "L2"),   # čekej na PC7 = 0
              "1C" "7B" "E607" "4F" "07070707" "B1",           # A = (E & 7) * 11h
              "21E0D9" "0628",                                  # řádek 12 (0D9E0h), 40 bajtů
              ("L", "L3"), "77" "23", ("JR", 0x10, "L3"),       # DJNZ; HL pak 0DA08h = řádek 13
              "7B" "0F0F0F" "E607" "4F" "07070707" "B1" "0628",
              ("L", "L4"), "77" "23", ("JR", 0x10, "L4"),
              "15", ("JR", 0x20, "L1"),                         # DEC D; JR NZ,L1
              "3E01" "3203E0" "3208E0",                         # PC0 = 1, GATE0 = 1: tón
              "3E77" "21" "30DA" "0628",                        # řádek 14 (0DA30h) bíle
              ("L", "L5"), "77" "23", ("JR", 0x10, "L5"),
              ("JR", 0x18, "L1")]
    return _assemble(items)


def _find_ff(name):
    """Najde ffmpeg / ffprobe (VIDEOREC_FFMPEG, PATH, MSYS2 UCRT64), jinak None."""
    env = os.environ.get("VIDEOREC_FFMPEG")
    if env and Path(env).is_file():
        cand = Path(env).with_name(Path(env).name.replace("ffmpeg", name))
        if cand.is_file():
            return str(cand)
    p = shutil.which(name)
    if p:
        return p
    c = Path(f"C:/msys64/ucrt64/bin/{name}.exe")
    return str(c) if c.is_file() else None


def _wait_saved(emu, after_seq, timeout=60.0):
    """Počká na událost saved novější než after_seq; vrátí status (jinak FAIL)."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        st = emu.call("videorec_status")
        ev = st.get("last_event")
        if st["state"] == "idle" and ev and ev["seq"] > after_seq and ev["kind"] in ("saved", "failed"):
            check(ev["kind"] == "saved", f"recording saved ({ev})")
            return st
        time.sleep(0.1)
    raise TestFailure("recording was not saved in time")


def _record(exe, tmp, n, cksw):
    """Nahraje záznam programu v emulačním čase; vrátí (AVI, sidecar)."""
    avi = tmp / "rec.avi"
    emu = PipeEmu(exe, tmp)
    try:
        emu.call("reset")
        emu.call("pause")
        emu.call("run", {"frames": 5}, timeout=60.0)
        emu.call("pause")
        emu.call("mem_write", {"addr": _PROG, "data_hex": _program(n, cksw).hex()})
        emu.call("set_register", {"reg": "PC", "value": _PROG})
        emu.call("set_speed", {"mode": "max"})
        emu.call("run", {"frames": _PREROLL}, timeout=120.0)
        emu.call("pause")
        emu.call("videorec_start", {"path": str(avi)})
        emu.call("run", {"frames": _REC_FRAMES + 1}, timeout=120.0)  # 1. konec snímku start zpracuje
        emu.call("pause")
        st = emu.call("videorec_status")
        seq = (st.get("last_event") or {"seq": 0})["seq"]
        emu.call("videorec_stop")
        _wait_saved(emu, seq)
    finally:
        emu.close()
    return avi, tmp / "rec.cuts.json"


def _export(ffmpeg, sidecar, out, clock):
    """Spustí exportní skript (1080p, jen canvas); clock None = bez volby."""
    cmd = [sys.executable, "-B", str(_EXPORT), str(sidecar), "-o", str(out), "--target", "1080p",
           "--crop", "canvas", "--ffmpeg", ffmpeg]
    if clock:
        cmd += ["--clock", clock]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=240,
                       env=dict(os.environ, PYTHONDONTWRITEBYTECODE="1"))
    if r.returncode != 0:
        raise TestFailure(f"export failed ({r.returncode}): {r.stderr[-2000:]}")
    return r.stderr


def _probe_video(ffprobe, path):
    """Údaje obrazového proudu (r_frame_rate, avg_frame_rate, nb_read_frames, duration)."""
    out = subprocess.run([ffprobe, "-v", "error", "-count_frames", "-select_streams", "v:0", "-show_entries",
                          "stream=r_frame_rate,avg_frame_rate,nb_read_frames,duration,time_base",
                          "-of", "json", str(path)], capture_output=True, text=True, timeout=120, check=True)
    return json.loads(out.stdout)["streams"][0]


def _column(ffmpeg, path, x, y0, h):
    """Sloupec pixelů (x, y0 .. y0 + h - 1) každého snímku jako seznam bytes RGB24.

    Převod na RGB je před výřezem: výřez šířky 1 px z yuv420p ffmpeg odmítne.
    """
    out = subprocess.run([ffmpeg, "-v", "error", "-i", str(path), "-vf", f"format=rgb24,crop=1:{h}:{x}:{y0}",
                          "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, timeout=180)
    if out.returncode != 0:
        raise TestFailure(f"ffmpeg cannot decode video of {path}")
    raw = out.stdout
    return [raw[i:i + 3 * h] for i in range(0, len(raw) - 3 * h + 1, 3 * h)]


def _color(px):
    """Index nejbližší barvy z _PAL8 pro pixel (r, g, b)."""
    return min(range(8), key=lambda k: sum((px[j] - _PAL8[k][j]) ** 2 for j in range(3)))


def _frames_info(ffmpeg, path, x, y12, step):
    """Pro každý snímek (čítač 0..63, značka) z řádků 12, 13 a 14 (rozteč řádků `step` px)."""
    res = []
    for col in _column(ffmpeg, path, x, y12, 2 * step + 1):
        lo, hi, mk = (_color(col[3 * k:3 * k + 3]) for k in (0, step, 2 * step))
        res.append((lo + 8 * hi, mk == 7))
    return res


def _audio_left(ffmpeg, path):
    """Levý kanál zvuku (dekódovaný ffmpeg, 48 kHz, s16le) jako seznam int."""
    out = subprocess.run([ffmpeg, "-v", "error", "-i", str(path), "-map", "0:a", "-ar", str(_RATE),
                          "-ac", "2", "-f", "s16le", "-"], capture_output=True, timeout=180)
    if out.returncode != 0:
        raise TestFailure(f"ffmpeg cannot decode audio of {path}")
    n = len(out.stdout) // 4
    v = struct.unpack(f"<{2 * n}h", out.stdout[:4 * n])
    return list(v[0::2])


def _onset(x):
    """Index prvního vzorku nad 25 % špičky (náběh tónu po tichu)."""
    peak = max(abs(v) for v in x)
    if peak < 1000:
        raise TestFailure(f"no tone in the audio (peak {peak})")
    thr = 0.25 * peak
    return next(i for i, v in enumerate(x) if abs(v) > thr)


def _measure_hz(x, a, b, f_guess):
    """Kmitočet tónu ve vzorcích [a, b) (náběžné průchody nulou); vrátí (Hz, počet period)."""
    w = max(2, int(round(_RATE / f_guess)))
    pref = [0]
    for v in x:
        pref.append(pref[-1] + v)
    half = w // 2

    def y(i):
        return x[i] - (pref[i - half + w] - pref[i - half]) / w

    times = []
    prev = y(a)
    for i in range(a + 1, b):
        cur = y(i)
        if prev < 0.0 <= cur:
            times.append((i - 1) + (-prev) / (cur - prev))
        prev = cur
    if len(times) < 100:
        raise TestFailure("not enough tone periods for the pitch measurement")
    return (len(times) - 1) * _RATE / (times[-1] - times[0]), len(times) - 1


def _cents(f, ref):
    """Odchylka kmitočtu `f` od `ref` v centech."""
    return 1200.0 * math.log2(f / ref)


def _pitch(x, onset, f_ref, label):
    """Změří výšku tónu od onset + _SKIP_S do konce a porovná s f_ref."""
    a = onset + int(_SKIP_S * _RATE)
    b = len(x) - int(_TAIL_S * _RATE) - _RATE // 100
    f, periods = _measure_hz(x, a, b, f_ref)
    dev = _cents(f, f_ref)
    check(abs(dev) <= PITCH_TOL_CENTS,
          f"{label}: tone {f:.4f} Hz over {periods} periods, expected {f_ref:.4f} Hz "
          f"({dev:+.3f} cent, tolerance +-{PITCH_TOL_CENTS})")
    return f


def run_case(exe, xtal, tpf, fps, n, cksw, ffmpeg, ffprobe):
    """Jeden záznam a jeho exporty; vyhodí TestFailure při chybě."""
    tag = exe.name + (" CKSW=1" if cksw else "")
    tmp = Path(tempfile.mkdtemp(prefix="mztest-vrclk-"))
    try:
        avi, side = _record(exe, tmp, n, cksw)
        sc = json.loads(side.read_text(encoding="utf-8"))
        nom = tpf * fps
        check((sc.get("gdg_clk_hz"), sc.get("ticks_per_frame"), sc.get("real_clk_hz"),
               sc.get("frames_per_sec_real_num"), sc.get("frames_per_sec_real_den"))
              == (nom, tpf, xtal, xtal, tpf) and (sc["fps_num"], sc["fps_den"]) == (fps, 1),
              f"{tag}: sidecar clock fields {nom} / {tpf} / {xtal} Hz, fps {fps}/1")
        total = max(s["end"] for s in sc["segments"])

        # geometrie: canvas 640x200 (v AVI 640x400), řádek 12 textu = řádky canvasu 96 až 103
        cx, cy = sc["canvas"]["x"], sc["canvas"]["y"]
        avi_info = _frames_info(ffmpeg, avi, cx + 320, 2 * cy + 12 * 16 + 8, 16)
        # s CKSW běží run po zkrácených snímcích: do rastru AVI jich padne asi o 1/70 méně
        check(len(avi_info) == total and (_REC_FRAMES - 10 <= total < _REC_FRAMES if cksw else total == _REC_FRAMES),
              f"{tag}: AVI has {len(avi_info)} frames (sidecar {total})")
        deltas = [(b[0] - a[0]) % 64 for a, b in zip(avi_info, avi_info[1:])]
        allowed = {1, 2} if cksw else {1}
        check(set(deltas) <= allowed,
              f"{tag}: AVI counter steps {sorted(set(deltas))} (allowed {sorted(allowed)}, "
              f"{deltas.count(2)} steps of 2)")
        mark_avi = next((i for i, (_, m) in enumerate(avi_info) if m), None)
        check(mark_avi is not None and 10 < mark_avi < total - 150, f"{tag}: mark in AVI frame {mark_avi}")
        a_avi = _audio_left(ffmpeg, avi)
        check(len(a_avi) == total * _RATE // fps, f"{tag}: AVI audio {len(a_avi)} samples = {total} frames")
        on_avi = _onset(a_avi)
        off_avi = on_avi / _RATE - mark_avi / fps
        print(f"  info: {tag}: AVI tone onset {on_avi / _RATE:.6f} s, mark frame {mark_avi}, "
              f"audio - video {off_avi * 1000:+.2f} ms")
        check(abs(off_avi) < 1.0 / fps, f"{tag}: AVI audio/video offset within 1 frame")
        _pitch(a_avi, on_avi, nom / 16.0 / n, f"{tag} AVI (nominal clock)")

        # export s krystalem
        mp4 = tmp / "crystal.mp4"
        msg = _export(ffmpeg, side, mp4, "crystal")
        check("from the sidecar" in msg, f"{tag}: export takes the clock from the sidecar")
        rate = Fraction(xtal, tpf)
        rs = f"{rate.numerator}/{rate.denominator}"
        v = _probe_video(ffprobe, mp4)
        check(v["r_frame_rate"] == rs and v["avg_frame_rate"] == rs,
              f"{tag}: MP4 r_frame_rate {v['r_frame_rate']}, avg_frame_rate {v['avg_frame_rate']} == {rs}")
        check(int(v["nb_read_frames"]) == total, f"{tag}: MP4 has {v['nb_read_frames']} frames == {total}")
        dur = float(v["duration"])
        exp = float(total / rate)
        check(abs(dur - exp) < 1e-4, f"{tag}: MP4 video duration {dur:.6f} s == {exp:.6f} s")
        # canvas 640x400 v 1080p: měřítko 2, okraje (320, 140)
        out_info = _frames_info(ffmpeg, mp4, 960, 140 + 2 * (12 * 16 + 8), 32)
        check([c for c, _ in out_info] == [c for c, _ in avi_info],
              f"{tag}: MP4 frame sequence equals the AVI (no frame dropped or repeated)")
        mark_mp4 = next((i for i, (_, m) in enumerate(out_info) if m), None)
        check(mark_mp4 == mark_avi, f"{tag}: mark in MP4 frame {mark_mp4} (AVI {mark_avi})")
        a_mp4 = _audio_left(ffmpeg, mp4)
        on_mp4 = _onset(a_mp4)
        off_mp4 = on_mp4 / _RATE - float(mark_mp4 / rate)
        scaled = off_avi * nom / xtal
        print(f"  info: {tag}: MP4 tone onset {on_mp4 / _RATE:.6f} s, mark at {float(mark_mp4 / rate):.6f} s, "
              f"audio - video {off_mp4 * 1000:+.2f} ms (AVI scaled to crystal {scaled * 1000:+.2f} ms), "
              f"audio {len(a_mp4)} samples")
        n_exp = len(a_avi) * nom / xtal
        check(abs(len(a_mp4) - n_exp) <= 2,
              f"{tag}: MP4 audio {len(a_mp4)} samples == AVI samples x nominal / crystal ({n_exp:.1f}, +-2)")
        check(abs(off_mp4) < float(1 / rate), f"{tag}: MP4 audio/video offset within 1 frame")
        check(abs(off_mp4 - scaled) <= SYNC_DRIFT_TOL_S,
              f"{tag}: MP4 offset differs from the AVI by {(off_mp4 - scaled) * 1000:+.2f} ms "
              f"(tolerance {SYNC_DRIFT_TOL_S * 1000:.0f} ms)")
        _pitch(a_mp4, on_mp4, xtal / 16.0 / n, f"{tag} MP4 --clock crystal")

        # export bez volby (jmenovitě, jako dosud)
        mp4n = tmp / "nominal.mp4"
        _export(ffmpeg, side, mp4n, None)
        v = _probe_video(ffprobe, mp4n)
        check(v["r_frame_rate"] == f"{fps}/1" and int(v["nb_read_frames"]) == total,
              f"{tag}: nominal MP4 {v['r_frame_rate']}, {v['nb_read_frames']} frames")
        a_n = _audio_left(ffmpeg, mp4n)
        _pitch(a_n, _onset(a_n), nom / 16.0 / n, f"{tag} MP4 nominal")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    """Spustí případy pro nalezené binárky; 0 = PASS, 1 = FAIL, 77 = SKIP."""
    emu_test_proc.install(deadline_s=290)
    ffmpeg, ffprobe = _find_ff("ffmpeg"), _find_ff("ffprobe")
    if not ffmpeg or not ffprobe:
        print("SKIP: ffmpeg or ffprobe not found")
        return 77
    if _find_exe("mz800emu") is None:
        print("SKIP: no mz800emu binary found")
        return 77
    cases = [(p, False) for p in _PLATFORMS] + [(_PLATFORMS[0], True)]
    ok = True
    for (name, xtal, tpf, fps, n), cksw in cases:
        exe = _find_exe(name)
        if exe is None:
            print(f"\n=== {name}: binary not found, skipped ===")
            continue
        print(f"\n=== {name}{' CKSW=1' if cksw else ''} ===")
        try:
            run_case(exe, xtal, tpf, fps, n, cksw, ffmpeg, ffprobe)
        except TestFailure as e:
            print(f"  FAIL: {e}")
            ok = False
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
