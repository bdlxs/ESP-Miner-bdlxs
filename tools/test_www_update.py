#!/usr/bin/env python3
"""Exercise the actual HTTP upload and flash control flow without a device."""
import gzip
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
idf = Path(os.environ.get("IDF_PATH", Path.home() / "esp/esp-idf"))
http = root / "main/http_server"
source = (http / "http_server.c").read_text()
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / "handler.h").write_text(source[source.index("static esp_err_t install_www("):
                                            source.index("/*\n * Handle OTA file upload")])
    image = work / "www.bin"
    if len(sys.argv) > 1:
        image = Path(sys.argv[1])
    else:
        web = work / "web"
        web.mkdir()
        (web / "index.html.gz").write_bytes(gzip.compress(b"<html>test</html>"))
        (web / "version.txt").write_text("vtest")
        subprocess.run([sys.executable, idf / "components/spiffs/spiffsgen.py", "0x300000",
                        web, image, "--page-size=256", "--obj-name-len=64", "--meta-len=4",
                        "--use-magic", "--use-magic-len"], check=True)
    subprocess.run([os.environ.get("CC", "gcc"), "-std=gnu23", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                    "-I", work, "-I", http, root / "tools/tests/www_update_test.c",
                    "-o", work / "test"], check=True)
    subprocess.run([work / "test", image], check=True)
