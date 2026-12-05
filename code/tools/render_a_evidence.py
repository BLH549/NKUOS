#!/usr/bin/env python3
"""Render excerpts of the recorded checks; requires Pillow."""
import json
from pathlib import Path
import textwrap

from PIL import Image, ImageDraw, ImageFont

REPORT = Path(__file__).resolve().parents[2] / "report"
EVIDENCE = REPORT / "evidence/A-lab5"


def render(name, title, lines):
    fonts = [Path("C:/Windows/Fonts/consola.ttf"),
             Path("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf")]
    font_path = next(path for path in fonts if path.exists())
    font = ImageFont.truetype(str(font_path), 21)
    heading = ImageFont.truetype(str(font_path), 27)
    rows = [part for line in lines for part in
            (textwrap.wrap(line, 108, subsequent_indent="  ",
                           replace_whitespace=False) or [""])]
    canvas = Image.new("RGB", (1480, 128 + 30 * len(rows)), "#101821")
    draw = ImageDraw.Draw(canvas)
    draw.text((32, 28), title, font=heading, fill="#a9d6fa")
    draw.text((32, 72), "Recorded logs / JSON excerpts - 2026-12-05", font=font,
              fill="#8295a8")
    for index, row in enumerate(rows):
        draw.text((32, 120 + index * 30), row, font=font, fill="#e5edf4")
    target = REPORT / "images" / name
    target.parent.mkdir(exist_ok=True)
    canvas.save(target)
    print(target)


def main():
    summary = json.loads((EVIDENCE / "summary.json").read_text())
    host = (EVIDENCE / "host-check.log").read_text().splitlines()
    probe = (EVIDENCE / "qemu-probe.log").read_text().splitlines()
    selected = [line for line in probe if any(marker in line for marker in [
        "check_alloc_page()", "check_pgdir()", "[Test Syscall]", "[A timer]",
        "[A user]", "[A callbacks]", "[A nested]", "[A case probe]"])]
    lines = ["SOURCE: host-check.log", next(x for x in host if x.startswith("[A host]")),
             "", "SOURCE: qemu-probe.log"] + selected
    lines += ["", "SOURCE: summary.json", "case                 passed       exit"]
    lines += [f"{case['case']:<21}{str(case['passed']):<13}{case['exit']}"
              for case in summary["cases"]]
    render("A-01-checks.png", "Lab5 A | syscall / trap verification", lines)

    trace = json.loads((EVIDENCE / "dual-gdb.json").read_text())
    stages = [("ECALL before", "ecall_runtime_before"),
              ("ECALL after", "ecall_runtime_after"),
              ("SRET before", "sret_runtime_before"),
              ("SRET return", "sret_runtime_after")]
    lines = ["SOURCE: dual-gdb.json (host CPU state)",
             "stage         priv pc                  sepc       a0   sp"]
    for label, key in stages:
        state = trace[key]
        lines += [f"{label:<14}{state['priv']:<5}0x{state['pc']:016x}  "
                  f"0x{state['sepc']:08x} {state['a0']:<4}0x{state['sp']:x}"]
    lines += ["", f"ECALL translated PC = 0x{trace['ecall_translation_pc']:x}",
              f"SRET translated PC  = 0x{trace['sret_translation_pc']:x}",
              f"helper_sret retpc   = 0x{trace['sret_helper_target']:x}", "",
              "SOURCE: gdb-guest.log / dual-gdb.json", "guest point    pc                  a0   sp"]
    for label, key in [("before ECALL", "user_before_ecall"),
                       ("before SRET", "guest_before_sret"),
                       ("after SRET", "user_after_sret")]:
        state = trace[key]
        lines += [f"{label:<15}0x{state['pc']:016x}  {state['a0']:<4}0x{state['sp']:x}"]
    lines += ["", "SRET return-line snapshot precedes generated code writing cpu_pc.",
              "Guest destination breakpoint confirms PC after the helper returns.",
              "Full traces: gdb-host.log, gdb-guest.log; result: " + trace["result"]]
    render("A-02-dual-gdb.png", "Lab5 A | ECALL / SRET: translation and execution", lines)


if __name__ == "__main__":
    main()
