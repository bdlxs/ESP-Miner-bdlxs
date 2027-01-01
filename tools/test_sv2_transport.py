#!/usr/bin/env python3
"""The Stratum V2 transport against bdl-sv2 (the pool's V2 server) and a scripted pool, on host.

test_sv2_transport.py BDL_SV2. Real crypto, ASan/UBSan, no miner access.
"""
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import threading

# First: a fresh checkout (CI) has neither the server nor managed_components.
if len(sys.argv) < 2:
    print('SKIPPED: needs the bdl-sv2 server, given as an argument')
    sys.exit(0)

root = Path(__file__).resolve().parents[1]
stratum = root / 'components/stratum'
cjson = next((root / 'managed_components').glob('espressif__cjson/cJSON'))
stubs = {
    'esp_transport.h': '''#pragma once
typedef struct esp_transport *esp_transport_handle_t;
typedef int (*connect_func)(esp_transport_handle_t, const char *, int, int);
typedef int (*io_func)(esp_transport_handle_t, const char *, int, int);
typedef int (*io_read_func)(esp_transport_handle_t, char *, int, int);
typedef int (*trans_func)(esp_transport_handle_t);
typedef int (*poll_func)(esp_transport_handle_t, int);
esp_transport_handle_t esp_transport_init(void);
void *esp_transport_get_context_data(esp_transport_handle_t);
int esp_transport_set_context_data(esp_transport_handle_t, void *);
int esp_transport_set_func(esp_transport_handle_t, connect_func, io_read_func, io_func, trans_func, poll_func, poll_func, trans_func);
int esp_transport_connect(esp_transport_handle_t, const char *, int, int);
int esp_transport_read(esp_transport_handle_t, char *, int, int);
int esp_transport_write(esp_transport_handle_t, const char *, int, int);
int esp_transport_poll_read(esp_transport_handle_t, int);
int esp_transport_poll_write(esp_transport_handle_t, int);
int esp_transport_close(esp_transport_handle_t);
int esp_transport_destroy(esp_transport_handle_t);
int esp_transport_get_socket(esp_transport_handle_t);
''',
    'esp_transport_ssl.h': '''#include "esp_transport.h"
esp_transport_handle_t esp_transport_ssl_init(void);
void esp_transport_ssl_crt_bundle_attach(esp_transport_handle_t, void (*)(void));
void esp_transport_ssl_set_cert_data(esp_transport_handle_t, const char *, int);
''',
    'esp_transport_tcp.h': '#include "esp_transport.h"\nesp_transport_handle_t esp_transport_tcp_init(void);\n',
    'esp_crt_bundle.h': 'void esp_crt_bundle_attach(void);\n',
    'esp_ota_ops.h': '',
    'esp_app_desc.h': '#pragma once\ntypedef struct {char version[32];} esp_app_desc_t;\n'
                      'const esp_app_desc_t *esp_app_get_description(void);\n',
    'esp_log.h': '#pragma once\n#include <stdio.h>\n#define ESP_LOGI(t,...) ((void)(t))\n#define ESP_LOGD(t,...) ((void)(t))\n'
                 '#define ESP_LOGW(t,...) ((void)(t))\n#define ESP_LOGE(t,...) ((void)(t), fprintf(stderr, __VA_ARGS__), fputc(10, stderr))\n'
                 '#define ESP_LOG_BUFFER_HEX_LEVEL(...) ((void)0)\n',
    'esp_random.h': '#include <stddef.h>\nvoid esp_fill_random(void *, size_t);\n',
    'esp_timer.h': '#include <stdint.h>\nint64_t esp_timer_get_time(void);\n',
    'freertos/FreeRTOS.h': '#pragma once\n',
    'freertos/task.h': '',
}


def job(number):
    random = lambda size: os.urandom(size).hex()
    return [f'j{number}', random(32), random(1500), random(700), [random(32) for _ in range(12)], '20000000', '1702abcd', '6b32715b', True]


def pool(server, jobs, seen):
    """Two sessions: a job, then a new difficulty with a job of the same block, then a new block."""
    while True:
        stream = server.accept()[0].makefile('rwb')
        step = 0

        def say(**message):
            stream.write(json.dumps(message).encode() + b'\n')
            stream.flush()

        for line in stream:
            question = json.loads(line)
            method, number, params = question['method'], question['id'], question['params']
            if method == 'mining.configure':
                say(id=number, result={'version-rolling': True, 'version-rolling.mask': '1fffe000'}, error=None)
            elif method == 'mining.subscribe':
                say(id=number, result=[[], '00112233', 4], error=None)
            elif method == 'mining.authorize':
                if params[0].startswith('nobody'):
                    say(id=number, result=None, error=[24, 'Unauthorized', None])
                    break
                seen.append(params)
                say(id=number, result=True, error=None)
                say(id=None, method='mining.set_difficulty', params=[2048])
                say(id=None, method='mining.notify', params=jobs[0])
            elif method == 'mining.submit':
                seen.append(params)
                step += 1
                if step == 2:
                    say(id=number, result=None, error=[21, 'Stale job', None])
                else:
                    say(id=number, result=True, error=None)
                if step == 1:
                    say(id=None, method='mining.set_difficulty', params=[3000])
                if step < 3:
                    say(id=None, method='mining.notify', params=jobs[step])


def main(gateway):
    with tempfile.TemporaryDirectory(prefix='axeos-sv2-') as temporary:
        work = Path(temporary)
        for name, content in stubs.items():
            target = work / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content)
        binary = work / 'sv2'
        secp = root / 'components/libsecp256k1/libsecp256k1'
        subprocess.run([os.environ.get('CC', 'gcc'), '-std=gnu23', '-O1', '-g', '-w', '-fsanitize=address,undefined',
                        '-fno-omit-frame-pointer', '-DECMULT_WINDOW_SIZE=4', '-DECMULT_GEN_PREC_BITS=2',
                        '-DENABLE_MODULE_ELLSWIFT=1', '-DENABLE_MODULE_SCHNORRSIG=1', '-DENABLE_MODULE_EXTRAKEYS=1',
                        *(f'-I{p}' for p in (work, stratum / 'include', cjson, secp / 'include', secp, secp / 'src', '/usr/include/mbedtls3')),
                        root / 'tools/tests/sv2_transport_test.c',
                        *(stratum / f'{n}.c' for n in ('stratum_api', 'sv2_transport', 'sv2_noise', 'sv2_protocol', 'utils', 'bitcoin_hash', 'base58')),
                        cjson / 'cJSON.c', *(secp / f'src/{n}.c' for n in ('secp256k1', 'precomputed_ecmult', 'precomputed_ecmult_gen')),
                        '-l:libmbedcrypto.so.16', '-lm', '-o', binary], check=True)
        jobs, seen = [job(0), job(1), job(2)], []
        jobs[1][1], jobs[1][8] = jobs[0][1], False
        upstream = socket.create_server(('127.0.0.1', 0))
        threading.Thread(target=pool, args=(upstream, jobs, seen), daemon=True).start()
        with socket.create_server(('127.0.0.1', 0)) as probe:
            port = probe.getsockname()[1]
        server = subprocess.Popen([gateway, work / 'key', '--listen', f'127.0.0.1:{port}', '--pool',
                                   f'127.0.0.1:{upstream.getsockname()[1]}'], stdout=subprocess.PIPE, text=True)
        try:
            key = server.stdout.readline().split()[-1]

            def run(key, user='bc1qx.rig', password='c=BTC,m=PROP'):
                done = subprocess.run([binary, str(port), key, user, password], capture_output=True, text=True, timeout=30)
                assert done.returncode == 0, (done.stdout[-500:], done.stderr[-3000:])
                return done.stdout.split('\n')

            def job_line(j, clean):
                return f'job={j[1]},{j[2]},{j[3]},{j[5]},{j[6]},{j[7]},{clean},' + ''.join(j[4])

            out = run(key)
            session = out[:len(out) // 2]
            assert out == session * 2 + [''], out
            assert [l for l in session if l.startswith('job')] == [job_line(jobs[0], 1), job_line(jobs[1], 0), job_line(jobs[2], 1)]
            assert [l for l in session if not l.startswith('job')] == [
                'prefix=00112233', 'setup3=ok', 'difficulty=2048', 'share100=stale-share', 'share0=accepted', 'difficulty=3000',
                'share1=stale-share', 'share2=accepted'], session
            shares = [['bc1qx.rig', f'j{i}', 'a1b2c3d4', '6b32715c', f'{0x12345678 + i:08x}', '00002000'] for i in range(3)]
            assert seen == [['bc1qx.rig', 'c=BTC,m=PROP'], *shares] * 2, seen
            seen.clear()
            run('', password='x')
            assert seen[0] == ['bc1qx.rig', 'x'], seen
            other = '9auqWEzQDVyd2oe1JVGFLMLHZtCo2FFqZwtKA5gd9xbuEu7PH72'
            for wrong in (other, other[:-1] + '3', 'nonsense', '-----BEGIN CERTIFICATE-----'):
                assert run(wrong) == ['connect=refused', ''], wrong
            assert 'setup3=unknown-user' in run(key, user='nobody')
        finally:
            server.terminate()
    print('OK: jobs, shares, difficulty, reconnection, wrong keys and refused user over Stratum V2')


if __name__ == '__main__':
    main(sys.argv[1])
