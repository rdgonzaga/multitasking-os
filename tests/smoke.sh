#!/usr/bin/env bash
# Builds the app and drives it through stdin with a few MO2 scenarios.
# Run from the repo root. config.txt is restored afterwards.
set -u
mkdir -p build
g++ -static -std=c++20 -O2 -Wall -Wextra -Wno-unknown-pragmas -Isrc \
  $(find src -name '*.cpp') -lwinmm -o build/multitasking-os.exe || exit 1

cp config.txt build/config.backup
trap 'cp build/config.backup config.txt' EXIT

failures=0
expect() {
    if grep -Eq -- "$2" "$1"; then
        echo "ok   $3"
    else
        echo "FAIL $3"
        failures=$((failures + 1))
    fi
}

write_config() {
    cat > config.txt <<EOF
num-cpu 2
scheduler "rr"
quantum-cycles 5
batch-process-freq 1
min-ins 10
max-ins 20
delays-per-exec 0
x-counter 0
max-overall-mem $1
mem-per-frame $2
min-mem-per-proc $3
max-mem-per-proc $3
EOF
}

spec='DECLARE varA 10; DECLARE varB 5; ADD varA varA varB; WRITE 0x500 varA; READ varC 0x500; PRINT(\"Result: \" + varC)'

# user-defined processes
write_config 16384 256 2048
rm -f csopesy-log.txt
{
    echo initialize
    echo 'screen -s a 100'
    echo 'screen -s'
    echo 'screen -c d 256 ""'
    echo 'screen -c e 100 "DECLARE x 1"'
    echo 'screen -c b 256 "DECLARE x 1; WRITE 0x500 x"'
    echo exit
    echo "screen -c c 2048 \"$spec\""
    echo exit
    echo "screen -c g \"$spec\""
    echo exit
    echo 'screen -c f 256 "WRITE 0x500 1"'
    sleep 1
    echo process-smi
    echo exit
    sleep 1
    echo 'screen -r b'
    echo 'screen -r c'
    echo 'screen -ls'
    echo report-util
    echo exit
} | ./build/multitasking-os.exe > build/smoke1.txt 2>&1

expect build/smoke1.txt 'invalid memory allocation' 'screen -s with a bad size'
expect build/smoke1.txt 'invalid command' 'screen -c with no instructions'
expect build/smoke1.txt 'Process b shut down due to memory access violation error that occurred at [0-9]{2}:[0-9]{2}:[0-9]{2}\. 0x500 invalid\.' 'access violation message'
expect build/smoke1.txt 'Process f shut down due to memory access violation error that occurred at [0-9:]{8}\. 0x500 invalid\.' 'process-smi on a crashed screen'
expect build/smoke1.txt 'Process c not found' 'finished spec example is gone from screen -r'
expect build/smoke1.txt 'c +\(.*Finished +6 / 6' 'spec example listed as finished'
expect build/smoke1.txt 'b +\(.*Crashed' 'crashed process listed'
expect build/smoke1.txt 'g +\(.*Finished +6 / 6' 'spec sample with no memory size runs'
expect csopesy-log.txt 'c +\(.*Finished' 'report-util has the spec example'

# memory pressure from batch processes
write_config 256 64 1024
{
    echo initialize
    echo scheduler-start
    sleep 2
    echo vmstat
    echo process-smi
    echo scheduler-stop
    echo exit
} | ./build/multitasking-os.exe > build/smoke2.txt 2>&1

paged_out=$(grep -E 'pages paged out' build/smoke2.txt | grep -Eo '[0-9]+' | head -1)
if [ "${paged_out:-0}" -gt 0 ]; then echo "ok   pages paged out ($paged_out)"; else echo "FAIL pages paged out"; failures=$((failures + 1)); fi
expect build/smoke2.txt 'total memory' 'vmstat prints'
if [ -s csopesy-backing-store.txt ]; then echo "ok   backing store file has pages"; else echo "FAIL backing store file empty"; failures=$((failures + 1)); fi
expect build/smoke2.txt '^p[0-9]+ +[0-9]+B' 'process-smi lists a process'

echo "$failures failed"
[ "$failures" -eq 0 ]
