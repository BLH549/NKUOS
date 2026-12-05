#!/usr/bin/env python3
"""Build a symbol-bearing QEMU 8.2.2 outside the submission tree."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tarfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cache", type=Path,
                        default=Path.home() / ".cache/nkuos-lab5/qemu")
    args = parser.parse_args()
    cache = args.cache.resolve()
    cache.mkdir(parents=True, exist_ok=True)
    evidence = Path(__file__).resolve().parents[2] / "report/evidence/A-lab5"
    evidence.mkdir(parents=True, exist_ok=True)
    archive = cache / "qemu-8.2.2.tar.xz"
    source = cache / "qemu-8.2.2"
    build = source / "build-nkuos"
    with (evidence / "qemu-debug-build.log").open("a") as log:
        def run(command, cwd=cache):
            print("+ " + " ".join(map(str, command)), flush=True)
            log.write("+ " + " ".join(map(str, command)) + "\n")
            log.flush()
            subprocess.run(command, cwd=cwd, stdout=log,
                           stderr=subprocess.STDOUT, check=True)
        if not archive.exists():
            run(["curl", "-L", "--fail", "--retry", "2",
                 "https://download.qemu.org/qemu-8.2.2.tar.xz", "-o", str(archive)])
        if not (source / ".nkuos-extracted").exists():
            def member_filter(member, destination):
                # This firmware source subtree contains an absolute X11 symlink.
                # The RISC-V build uses the installed OpenSBI image instead.
                if member.name.startswith("qemu-8.2.2/roms/edk2/"):
                    return None
                return tarfile.data_filter(member, destination)
            with tarfile.open(archive) as package:
                package.extractall(cache, filter=member_filter)
            (source / ".nkuos-extracted").touch()
        build.mkdir(exist_ok=True)
        configure = [str(source / "configure"), "--target-list=riscv64-softmmu",
                     "--without-default-features", "--enable-tcg", "--enable-fdt=system",
                     "--disable-tools", "--disable-docs", "--enable-debug",
                     "--disable-strip", "--disable-werror"]
        if not (build / "build.ninja").exists():
            run(configure, build)
        run(["ninja", "-j", str(min(os.cpu_count() or 2, 6)), "qemu-system-riscv64"], build)
    binary = build / "qemu-system-riscv64"
    metadata = {"source": str(source), "binary": str(binary), "configure": configure,
                "archive_sha256": hashlib.sha256(archive.read_bytes()).hexdigest(),
                "version": subprocess.check_output([binary, "--version"], text=True).splitlines()[0]}
    (evidence / "qemu-debug.json").write_text(json.dumps(metadata, indent=2) + "\n")
    print(json.dumps(metadata, indent=2), flush=True)


if __name__ == "__main__":
    main()
