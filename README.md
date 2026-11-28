# CSOPESY MO2: Multitasking OS

A multi-core CPU scheduler emulator with a command-line shell. It generates
processes with small instruction programs and runs them on 1 to 128 simulated
cores using FCFS or Round Robin, while you attach to processes and watch them run.

## Members

- Gonzaga, Rainer
- Gonzales, Aaron James
- Ramos, Richmond Jose
- Yasumuro, Mariel

## Entry point

`src/main.cpp`

## Running

**Visual Studio 2022:** open `MultitaskingOS.sln`, pick Release / x64, press Run.

**Developer prompt:**

```
msbuild MultitaskingOS.sln /p:Configuration=Release /p:Platform=x64
build\Release\multitasking-os.exe
```

The build copies `config.txt` next to the exe, and the program reads it from the
folder it runs in, so edit `build\Release\config.txt` to change parameters
without rebuilding. Type `initialize` first.

## Commands

| Command | Description |
| --- | --- |
| `initialize` | reads `config.txt` and starts the CPU cores |
| `screen -s <name> <mem>` | creates a process with `<mem>` bytes (power of 2, 64 to 65536) and attaches to its screen |
| `screen -c <name> <mem> "<instructions>"` | same, but runs 1 to 50 `;`-separated instructions you give it |
| `screen -r <name>` | reattaches to a running process, or says why it shut down |
| `screen -ls` | CPU utilization, running and finished processes |
| `scheduler-start` | generates a process every `batch-process-freq` scheduler ticks |
| `scheduler-stop` | stops generating processes |
| `report-util` | saves the `screen -ls` output to `csopesy-log.txt` |
| `process-smi` | CPU and memory use, and how much memory each running process holds |
| `vmstat` | memory in bytes, idle / active CPU ticks, pages paged in and out |
| `exit` | quits |

`screen -c` understands `DECLARE v n`, `ADD t a b`, `SUBTRACT t a b`,
`SLEEP n`, `READ v 0xADDR`, `WRITE 0xADDR v`, `PRINT("text" + v)`, for example:

```
screen -c p1 2048 "DECLARE varA 10; DECLARE varB 5; ADD varA varA varB; WRITE 0x500 varA; READ varC 0x500; PRINT(\"Result: \" + varC)"
```

A `READ` or `WRITE` outside the process's memory shuts it down, and
`screen -r` then prints the time and the bad address.

Inside a process screen, `process-smi` shows the process info and its logs, and
`exit` goes back to the main menu.

## config.txt

| Key | What it does |
| --- | --- |
| `num-cpu` | number of cores, 1 to 128 |
| `scheduler` | `"fcfs"` or `"rr"` |
| `quantum-cycles` | Round Robin time slice in ticks |
| `batch-process-freq` | scheduler ticks between generated processes (one scheduler tick is 10 CPU ticks) |
| `min-ins` / `max-ins` | instruction count range per process |
| `delays-per-exec` | busy-wait ticks between instructions |
| `x-counter` | optional, 0 by default. 1 gives every process `x = 0` and alternating `PRINT` / `ADD(x, x, 1-10)` |
| `max-overall-mem` | physical memory in bytes |
| `mem-per-frame` | frame (and page) size in bytes |
| `min-mem-per-proc` / `max-mem-per-proc` | memory range for generated processes |

Memory values are powers of 2 from 64 to 65536.

## How it works

One clock thread plus one thread per core, kept in lockstep with a
`std::barrier`:

| Thread | Job |
| --- | --- |
| Clock | advances the tick, generates batch processes, wakes sleepers, hands ready processes to idle cores |
| Core (one per CPU) | runs one instruction tick of its process, then waits on the barrier |
| Shell (main) | reads commands and prints screens |

Processes run a small instruction set (`PRINT`, `DECLARE`, `ADD`, `SUBTRACT`,
`SLEEP`, `READ`, `WRITE`). Instructions are generated in chunks as the program
counter moves on, so thousands of queued processes stay cheap in memory. Round
Robin preempts a process after `quantum-cycles` ticks and puts it at the back of
the ready queue; `SLEEP` parks it until its wake tick. One mutex guards the
scheduler state and every process reachable from it.

### Memory

Each process gets its own address space of `<mem>` bytes, split into pages of
`mem-per-frame` bytes. The first 64 bytes are its symbol table: up to 32 uint16
variables, 2 bytes each. Pages are loaded on demand: when an instruction touches
a page that isn't in a frame, that's a page fault. The fault loads the page and
uses up the tick, and the instruction runs again on the next one. With no free
frame, the page that was loaded first (FIFO) goes to the backing store.
The backing store is kept in memory and written to `csopesy-backing-store.txt`
at the end of any tick that changed it, one line per stored page. When a
process ends, its frames and stored pages are freed.

## Files

```
src/main.cpp            shell loop
src/Config.h            shared constants
src/core/Scheduler.*    clock and core threads, ready queue, FCFS / RR
src/core/Process.*      process state, instruction set, logs
src/core/MemoryManager.* frames, page tables, FIFO replacement, backing store
src/core/Parser.*       screen -c instruction parsing
src/core/Commands.*     the shell commands
src/core/SystemConfig.* config.txt parsing
src/ui/Console.*        Windows console setup and writes
src/art/AsciiArt.*      header art and group info
```
