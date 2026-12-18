"""Run the production PLL, ramp and board limit checks without ESP hardware."""
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / "freertos").mkdir()
    (work / "freertos/FreeRTOS.h").write_text("#define pdMS_TO_TICKS(x) (x)\n")
    (work / "freertos/task.h").write_text("#define vTaskDelay(x) ((void)(x))\n")
    (work / "esp_err.h").write_text("typedef int esp_err_t;\n")
    (work / "esp_log.h").write_text("#define ESP_LOGI(tag, ...) ((void)(tag))\n")
    subprocess.run([
        "gcc", "-std=gnu23", "-Wall", "-Wextra", "-Werror", "-Wno-unused-const-variable",
        "-fsanitize=address,undefined", "-I", tmp, "-Imain", "-Imain/power",
        "-Icomponents/asic/include", "components/asic/pll.c",
        "components/asic/frequency_transition_bmXX.c", "tools/tests/overclock_test.c",
        "-lm", "-o", str(work / "test")
    ], check=True, cwd=root)
    subprocess.run([work / "test"], check=True)
