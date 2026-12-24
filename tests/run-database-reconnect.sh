#!/bin/sh
# Isolated test with a fake database: no game or MySQL server is used.
set -eu
cd "$(dirname "$0")/.."
reconnect_test_dir=$(mktemp -d)
trap 'rm -rf "$reconnect_test_dir"' EXIT HUP INT TERM
python3 - "$reconnect_test_dir/database-reconnect-under-test.inc" <<'PY'
from pathlib import Path
import sys
def function(path, signature):
    source = Path(path).read_text().replace('\r\n', '\n')
    start = source.index(signature)
    return source[start:source.index('\n}\n', start) + 3]
Path(sys.argv[1]).write_text('\n'.join([
    function('src/db.cpp', 'void SetupMySQL( bool crash_on_failure )\n{'),
    function('src/js/js.cpp', 'void JSManager::monitorScriptImportTable('),
    function('src/js/js.cpp', 'void JSManager::monitorFileModifications('),
]))
PY
# AddressSanitizer catches the use-after-free; ThreadSanitizer catches any
# unsynchronised replacement of the shared context, whatever the timing.
for sanitizer in address,undefined thread; do
    ${CXX:-g++} -std=c++23 -O1 -g -fsanitize=$sanitizer -fno-omit-frame-pointer \
        -I"$reconnect_test_dir" tests/database-reconnect.cpp -pthread \
        -o "$reconnect_test_dir/database-reconnect"
    UBSAN_OPTIONS=halt_on_error=1 TSAN_OPTIONS=halt_on_error=1 \
        timeout 60 "$reconnect_test_dir/database-reconnect"
done
