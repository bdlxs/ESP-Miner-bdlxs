#!/usr/bin/env python3
"""Exercise the actual bounded statistics writer with a fake history and socket."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    binary = Path(work) / 'stats'
    subprocess.run([os.environ.get('CC', 'gcc'), '-std=gnu23', '-Wall', '-Wextra', '-Werror',
                    '-O1', '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                    '-I', root / 'main/tasks', '-I', root / 'main/http_server',
                    root / 'main/http_server/statistics_json.c', root / 'tools/tests/statistics_json_test.c',
                    '-lm', '-o', binary], check=True)

    def history(rows, columns):
        return json.loads(subprocess.check_output([binary, str(rows), columns]))

    full = history(720, '')
    assert full['currentTimestamp'] == 9876543210
    assert len(full['statistics']) == 720 and len(full['labels']) == 18
    for i, row in enumerate(full['statistics']):
        assert row == [i, 1, 2, 3, 0.125, 45, 50, 1100, 5000, 18, 3600, 75, 1200, 0,
                       -66, 4294967295, None, 5000000000 + i]
    subset = history(3, 'wifiRssi,unknown,power,power')
    assert subset['labels'] == ['power', 'wifiRssi', 'timestamp']
    assert subset['statistics'][2] == [18, -66, 5000000002]
    assert history(0, 'unknown')['statistics'] == []
    assert history(1, 'unknown')['labels'] == full['labels']
    subprocess.run([binary, '720', '', 'disconnect'], check=True)
    print('PASS: 720 rows, multiple chunks, filtered columns, NaN, 64-bit time, disconnect')
