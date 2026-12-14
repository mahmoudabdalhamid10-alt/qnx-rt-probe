# Codelab: measure real-time behaviour on QNX 8.0

A step-by-step walkthrough that takes you from a fresh QNX SDP 8.0 install to
a booting QNX image that measures its own scheduling behaviour, in about an
hour. Everything runs on QEMU, so no board is needed.

You will end up with two numbers from your own machine: the wakeup jitter of a
periodic thread, and how long a high-priority thread waits for a lock with and
without priority inheritance.

## What you need

- A 64-bit Linux host (Windows with WSL2 works the same way).
- About 6 GB of disk for the QNX SDP 8.0 installation.
- A free non-commercial QNX license from QNX Everywhere.
- QEMU 6.2 or newer.

## Step 1: get a QNX Everywhere license

1. Create a myQNX account at qnx.com and confirm the email.
2. Open qnx.com/getqnx, tick the QNX Development License box and submit.
3. Wait for the confirmation email, then open the myQNX License Manager at
   qnx.com/account/dashboard.
4. Accept the license, then deploy it to your own email address.
5. Your license key appears on your myQNX profile page.

## Step 2: install QNX Software Center and the SDP

The Software Center has a command line, which is all you need on a headless
host.

```sh
chmod +x qnx-setup-lin.run
./qnx-setup-lin.run force-override disable-auto-start agree-to-license-terms ~/qnxinstall
```

Put your credentials in an options file so they never sit in your shell
history:

```sh
umask 077
printf -- '-myqnx.user\nYOU@example.com\n-myqnx.password\nYOURPASSWORD\n' > ~/.qsc_opts
```

Then add the license and install the SDP:

```sh
QSC=~/qnxinstall/qnxsoftwarecenter/qnxsoftwarecenter_clt
$QSC @$HOME/.qsc_opts -syncLicenseKeys -addLicenseKey YOUR-LICENSE-KEY
$QSC @$HOME/.qsc_opts -mirrorBaseline qnx800
$QSC @$HOME/.qsc_opts -destination "$HOME/qnx800" -installBaseline com.qnx.qnx800
```

The install is about 3.6 GB and took under three minutes here.

## Step 3: build the probe

```sh
source ~/qnx800/qnxsdp-env.sh
make
```

`make` runs `qcc -Vgcc_ntox86_64`, which is the QNX 8.0 cross compiler. The
output is a QNX ELF, not a Linux one:

```sh
file build/rtprobe
# ELF 64-bit LSB ... interpreter /usr/lib/ldqnx-64.so.2
```

## Step 4: build a bootable image

```sh
make ifs
```

`mkifs` reads `target/rtprobe.build` and packs the kernel, the startup, the C
library, a shell and the probe into `build/rtprobe.ifs`. The buildfile is short
enough to read in one go:

```
[virtual=x86_64,multiboot] .bootstrap = {
    startup-x86
    PATH=/proc/boot:/bin LD_LIBRARY_PATH=/proc/boot:/lib:/usr/lib
    procnto-smp-instr
}
[+script] .script = {
    display_msg "QNX 8.0 rtprobe image - starting measurement"
    rtprobe
    [+session] sh &
}
libc.so
sh
rtprobe = ./build/rtprobe
```

## Step 5: boot it

```sh
qemu-system-x86_64 -smp 1 -m 512 -kernel build/rtprobe.ifs -serial stdio
```

Use one CPU. With two or more, the priority inversion test cannot happen,
because the low-priority and medium-priority threads simply run at the same
time on different cores, and the interesting number disappears.

## Step 6: read the numbers

The probe prints a report and leaves you at a shell.

- **Jitter.** The mean offset is how late the periodic thread woke up on
  average, measured against the 10 ms schedule it asked for. The p99 and worst
  case tell you what the tail looks like. On emulated hardware the offset is
  dominated by the emulator, so treat it as a comparison between runs on the
  same host, not as a hardware figure.
- **Inversion.** The two wait times should be far apart. The high-priority
  thread waits for the medium-priority thread to finish when the mutex is a
  plain one, and only for the low-priority holder when the mutex inherits
  priority.

## Step 7: change one thing

Try `PTHREAD_PRIO_PROTECT` instead of `PTHREAD_PRIO_INHERIT` in
`src/rtprobe.c`, or move the periodic thread to `SCHED_RR`. Rebuild with
`make && make ifs` and boot again. The report tells you what changed.
