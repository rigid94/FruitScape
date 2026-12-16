#!/bin/sh
# run.sh: the app test (build/test_app) against FruitScape Host showing its stand-in window, then the phone's pictures
rm -rf build/testrun && mkdir -p build/testrun
python3 host/fruitscape_host.py --fake --code 123456 --name testpc --state build/testrun/state --events build/testrun/events.log > build/testrun/host.log 2>&1 &
echo $! > build/testrun/host.pid
sleep 1
(cd build/testrun && FSCAPE_PROBE=127.0.0.1 ../test_app)
result=$?
kill "$(cat build/testrun/host.pid)" 2>/dev/null
if [ "$result" != 0 ]; then echo "---- the host's log"; cat build/testrun/host.log; exit "$result"; fi
python3 tests/frames.py build/testrun
