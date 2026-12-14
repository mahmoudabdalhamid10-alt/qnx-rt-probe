# rtprobe

A small probe that measures what a QNX 8.0 target actually delivers in real
time, and prints the numbers on the console.

It answers two questions that come up in every hard real-time design review:

1. How closely does a periodic thread keep its schedule when the CPU is busy?
2. What does priority inheritance buy you when three threads share a lock?

Both are measured on the target, not on the build machine.

## What it measures

**Periodic wakeup jitter.** The main thread runs at SCHED_FIFO priority 20 and
is woken every 10 ms by a `SIGEV_PULSE` timer created with
`SIGEV_PULSE_PRIO_INHERIT`. For every wakeup the probe records the difference
between the time it was scheduled for and the time it actually ran, and reports
the mean offset, median, 99th percentile and worst case. It runs twice: once
with nothing else to do, and once while a CPU-bound thread at a lower priority
keeps the processor busy.

**Priority inversion.** Three threads share one mutex: a low-priority holder
(10) that does 200 ms of work inside the critical section, a medium-priority
thread (15) that is CPU-bound for 400 ms and never touches the lock, and a
high-priority thread (20) that needs the lock. The probe runs this twice, once
with a plain mutex and once with `PTHREAD_PRIO_INHERIT`, and prints how long
the high-priority thread waited each time. The threads report the priority they
actually got, so the setup is visible in the output rather than assumed.

## Target and toolchain

| | |
|---|---|
| QNX version | QNX Software Development Platform 8.0 (`com.qnx.qnx800`), QNX 8.0.0 |
| Target | QEMU x86_64, single CPU, `-kernel` multiboot image, no board required |
| Toolchain | QNX SDP 8.0 `qcc`, GCC variant `gcc_ntox86_64` |
| Build host | Linux x86_64 |

QNX 8.0 is free for non-commercial use through QNX Everywhere.

## Build

Install QNX SDP 8.0 with the QNX Software Center, then source its environment:

```sh
source ~/qnx800/qnxsdp-env.sh
make
```

`make` cross-compiles `src/rtprobe.c` with `qcc -Vgcc_ntox86_64` into
`build/rtprobe`, a statically linked QNX ELF for x86_64.

## Make a bootable image

```sh
make ifs
```

This runs `mkifs` on `target/rtprobe.build`, which packs `procnto-smp-instr`,
`startup-x86`, the C library, a shell and the probe into `build/rtprobe.ifs`.
The image's startup script runs the probe as soon as the system is up, then
leaves you in a shell.

## Run

```sh
./scripts/run-qemu.sh
```

which is:

```sh
qemu-system-x86_64 -smp 1 -m 512 -kernel build/rtprobe.ifs -serial stdio
```

Use one CPU. On a multi-core target the inversion test cannot happen: the
low-priority and medium-priority threads run at the same time on different
cores, the high-priority thread never queues behind the medium one, and the
difference between the two mutex types disappears.

To record the console without a display, `./scripts/run-qemu.sh -capture`
saves one frame per second into `img/`.

## Output from a real run

![rtprobe report on the QNX console](docs/report.png)

Captured from the QNX console of the image above, on QEMU 6.2 with software
emulation only (no KVM available on the build host):

```
QNX real-time probe
===================
  system            : QNX 8.0.0 2026/10/30-09:10:05EDT
  machine           : x86pc
  online cpus       : 1
  cycles per second : 2698409163

[1] periodic wakeup jitter, SCHED_FIFO priority 20
    a) no other load
  period            : 10000 us, 200 samples
  mean offset       : +979.5 us
  median            : +965.7 us
  p99               : +1346.3 us
  worst absolute    : 1976.1 us
    b) with one CPU-bound thread at a lower priority
  period            : 10000 us, 100 samples
  mean offset       : +467.9 us
  median            : +464.7 us
  p99               : +495.6 us
  worst absolute    : 519.6 us

[2] priority inversion: low=10 medium=15 high=20
  thread priorities low/medium/high  : 10 / 15 / 20
  high-priority wait without inheritance :  601.4 ms
  high-priority wait with inheritance    :  200.5 ms
```

## What these numbers do and do not prove

The inversion result is structural and it is the point of the probe. Without
inheritance the high-priority thread waits 601 ms: the 400 ms of the
medium-priority thread plus the 200 ms the low-priority holder still needs.
With `PTHREAD_PRIO_INHERIT` it waits 200 ms, because the holder runs at the
waiter's priority and cannot be pushed aside by the medium thread. Those two
numbers are set by the test's own work amounts, so they should reproduce
closely on any target.

Numbers move between runs on the same host, because the host is shared: the
run recorded in the demo video, on the same machine minutes later, reported a
mean offset of +1277 us (p99 +1716 us) with no load, and 601.7 ms / 200.4 ms
for the two inversion cases. The inversion split stays put; the jitter figures
drift with whatever else the host is doing.

The jitter numbers are not a hardware latency figure and should not be quoted
as one. This host has no KVM, so QEMU translates every guest instruction, and
the ~1 ms mean offset is mostly the cost of that translation. The loaded case
even comes out slightly better than the idle case, which is the emulator
behaving differently when it is busy, not the RTOS improving under load. Use
the jitter figures to compare runs on the same host, or as a starting point for
a measurement on real hardware, where the same probe should show offsets in
the low microseconds.

## Layout

```
src/rtprobe.c        the probe
target/rtprobe.build mkifs buildfile for the bootable image
scripts/run-qemu.sh  boot the image
scripts/capture.py   boot headless and save console frames
CODELAB.md           step-by-step walkthrough, from license to boot
```

## License

MIT, see LICENSE.
