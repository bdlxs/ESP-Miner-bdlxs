#!/usr/bin/env python3
"""Serial resynchronization, fan counters and DNS names, on host under ASan/UBSan.

Functions are extracted verbatim from production files. One argument runs one case.
"""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]


def function(path, start):
    source = (root / path).read_text()
    return re.search(r'^' + re.escape(start) + r'.*?^\}', source, re.S | re.M)[0]


with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    define = re.findall(r'^#define RESPONSE_TAIL.*$', (root / 'components/asic/asic_common.c').read_text(), re.M)
    (work / 'extracted.h').write_text('\n'.join(define + [
        function('components/asic/asic_common.c', 'esp_err_t receive_work('),
        function('main/thermal/EMC2101.c', 'uint16_t EMC2101_get_fan_speed('),
        function('main/thermal/EMC2103.c', 'uint16_t EMC2103_get_fan_speed('),
        function('main/thermal/EMC2302.c', 'static uint16_t get_fan_speed('),
        function('components/dns_server/dns_server.c', 'static char * parse_dns_name('),
    ]))
    binary = work / 'test'
    subprocess.run([os.environ.get('CC', 'gcc'), '-std=gnu23', '-g', '-O1', '-Wall', '-Wno-unused-variable',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(work), '-I', str(root / 'components/asic/include'),
                    str(root / 'tools/tests/robustness_test.c'), str(root / 'components/asic/crc.c'),
                    '-o', str(binary)], check=True)
    subprocess.run([str(binary), *sys.argv[1:]], check=True, timeout=30)
