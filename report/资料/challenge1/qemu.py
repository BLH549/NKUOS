"""Run without editing the working tree. Requires the course toolchain on PATH."""
from pathlib import Path
import os
import select
import shutil
import subprocess
import tempfile
import time

root = Path(__file__).resolve().parents[3]
out = root / 'report/evidence/challenge1'
out.mkdir(exist_ok=True, parents=True)


def boot(code, policy):
    subprocess.run(['make', '-j6', 'SCHED=' + policy, 'build-schedbench'],
                   cwd=code, stdout=subprocess.DEVNULL, check=True)
    cmd = 'qemu-system-riscv64 -machine virt -nographic -bios default -kernel bin/ucore.img'
    data = b''
    with subprocess.Popen(cmd.split(), cwd=code, stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as p:
        try:
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                if not select.select([p.stdout], [], [], 1)[0]:
                    continue
                chunk = os.read(p.stdout.fileno(), 4096)
                data += chunk
                if not chunk or b'init check memory pass.' in data or b'panic' in data:
                    break
        finally:
            p.terminate()
    log = data.decode(errors='replace').split('init check memory pass.')[0]
    if b'init check memory pass.' in data:
        log += 'init check memory pass.'
    (out / (policy + '.log')).write_text('\n'.join(x.rstrip() for x in log.splitlines())+'\n')
    label = 'RR' if policy == 'rr' else policy
    assert 'sched class: ' + label + '_scheduler' in log
    assert 'schedbench pass.' in log and 'init check memory pass.' in log and 'panic' not in log
    for i in range(4):
        assert log.count(f'job {i} start') == log.count(f'job {i} done') == 1
    print(policy, [s for s in log.splitlines() if s.startswith('job ')], 'PASS')


with tempfile.TemporaryDirectory() as tmp:
    code = Path(tmp)/'code'
    shutil.copytree(root/'code', code, ignore=shutil.ignore_patterns('obj', 'bin'))
    for name in ('fifo', 'sjf', 'priority', 'hrrn', 'srtf', 'rr', 'stride'):
        boot(code, name)
