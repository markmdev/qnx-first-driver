id: first-qnx-driver-no-board
title: Your first QNX 8.0 driver: no board, no root
summary: Build a serial port driver with QNX's character driver kit, test it in QEMU with your Linux host as the device, fix its interrupt bug, and run it without root under a security policy.
categories: qnx, drivers, qemu, security
tags: intermediate
difficulty: 3
status: published
authors: Mark Morgan
feedback_link: https://github.com/markmdev/qnx-first-driver/issues


# Your first QNX 8.0 driver: no board, no root

## What you will build
Duration: 3:00

### Overview

> **The result, in one line:** before the fix, 50,000 lines pushed down the wire stop partway (`nc ended with 124`; in our runs after 292 lines once, after 40,464 another time). After the fix, the host and QNX print the same checksum: `2937936293 288894`. [`walk/walk.py`](https://github.com/markmdev/qnx-first-driver/blob/main/walk/walk.py) types every command on these pages into the three terminals and checks every output.

In this codelab you build a real device driver for QNX 8.0, and you need no hardware to do it. You build it one part at a time. You read every part, you test every part, and you find and fix the one bug that only a hard test shows.

The driver is for a serial port: the 16550 chip, which has been the PC's serial port since the late 1980s. QEMU gives your QNX machine one more of these chips, and QNX's own drivers leave it alone. Your Linux host holds the other end of the wire, so the host plays the sensor that would be plugged into a real board.

![Three terminals on your Linux computer, and the QNX machine in QEMU with its spare serial chip, your driver and the device](img/terminals.png)

You work through six pages. Each one ends in checks that you run:

1. **A machine with a spare serial port.** No QNX driver holds the chip yet.
2. **Make the device appear.** `/dev/sersensor1` exists, and `stty` reads its settings.
3. **Send.** `echo hello > /dev/sersensor1` arrives on the host.
4. **Receive, by interrupt.** What the host sends arrives in QNX. A flood of 50,000 lines of text then shows a bug, and you fix it.
5. **Take root away.** The driver runs as an ordinary user with four abilities.
6. **Run it under a security policy.** The driver runs under a policy type of its own. A start on the wrong interrupt is refused, and root over ssh cannot open the device.

The finished driver is about 180 lines of C. It is built on QNX's **Character I/O and UART driver kit**, the library `io-char`. The kit handles `open()`, `read()`, `write()` and `stty` for you. Your code is the part that touches the chip.

### What you need

- A Linux computer with an Intel or AMD processor and KVM.
- QNX Software Development Platform 8.0. The licence is free for non-commercial use: see [Get QNX](https://www.qnx.com/getqnx). Install it with QNX Software Center.
- About 100 minutes.

You need no board and no cable. You need `sudo` once on Linux, to install QEMU.

Every command and every output on these pages was checked on Ubuntu 24.04. A script in the codelab's repo, `walk/walk.py`, types each command into three terminals and compares what comes back with what the page shows.

### Three terminals

You work in three terminals. Every command in this codelab says which one it is for.

- **The host terminal** is a Linux shell. You build and copy the driver here.
- **The QNX terminal** is the QNX machine's console, a root shell that starts with a `#`.
- **The wire terminal** is the host's end of the serial wire. What QNX sends shows up here, and what you type here goes to QNX.

---

## Set up
Duration: 5:00

All of this is in **the host terminal**.

### Install QEMU and netcat

<!-- walk: skip -->
```bash
sudo apt install qemu-system-x86 netcat-openbsd git
```

Your user must be able to use KVM. This prints nothing when it can:

<!-- host -->
```bash
test -w /dev/kvm || echo "no access to /dev/kvm: run 'sudo adduser $USER kvm' and log in again"
```

### Load QNX's tools into the shell

Do this in every new host terminal. Change the path if you installed QNX somewhere else.

<!-- host -->
```bash
source ~/qnx800/qnxsdp-env.sh
```

The driver kit comes with the platform. Check that its header and its library are there:

<!-- host -->
```bash
ls $QNX_TARGET/usr/include/sys/io-char.h $QNX_TARGET/x86_64/usr/lib/libio-char.a
```

Both paths are printed. If `ls` says "No such file", open QNX Software Center and install the driver kit. Its package there is called "Character I/O and UART DDK".

### Get the codelab's files

<!-- walk: skip -->
```bash
git clone https://github.com/markmdev/qnx-first-driver.git
cd qnx-first-driver
```

The folder holds the driver as it stands after each page (`steps/`), the script that starts QEMU (`run-bench`), and the settings that `ssh` and `scp` use to reach the QNX machine (`ssh.conf`). Stay in this folder for the whole codelab.

### An ssh key

You copy the driver into QNX with `scp`, and QNX lets root in only with a key. This makes one if you have none:

<!-- host -->
```bash
test -f ~/.ssh/id_ed25519.pub || ssh-keygen -q -t ed25519 -N '' -f ~/.ssh/id_ed25519
```

---

## A machine with a spare serial port
Duration: 10:00

### Build a QNX image

`mkqnximage` is QNX's tool that makes a small, complete QNX system for a virtual machine. In **the host terminal**:

<!-- host -->
```bash
mkdir vm
cd vm
mkqnximage --type=qemu --arch=x86_64 --hostname=bench --ssh-ident=$HOME/.ssh/id_ed25519.pub
cd ..
```

It takes a few seconds and ends with a list of the options it used. The image is in `vm/output`. The machine is called `bench`, because it is your test bench. `ssh.conf` uses the same name.

### Read how the machine is started

`mkqnximage` can also start QEMU for you. Here you start it yourself, because the machine needs one thing `mkqnximage` does not give it: a serial chip that no QNX driver holds. Look at the script:

<!-- host -->
```bash
cat run-bench
```

Four parts of the QEMU command matter for this codelab.

**The spare serial chip.** A PC's first two serial ports are at I/O ports `0x3f8` and `0x2f8`, with interrupts 4 and 3. QNX's own serial driver takes those two. This part adds one more 16550 chip at I/O port `0x2e8`, on interrupt 5:

<!-- code: run-bench -->
```text
-device isa-serial,chardev=sensor,iobase=0x2e8,irq=5
```

**The wire.** The far end of that chip is a socket file on the host, `sensor.sock`. Whatever connects to the file is plugged into the chip:

<!-- code: run-bench -->
```text
-chardev socket,id=sensor,path=sensor.sock,server=on,wait=off
```

**The chip's own log.** QEMU writes to `chip.log` each time a driver sets a serial chip's speed, data bits, parity or stop bits. You will use the log on the page "Send", to see what your driver told the chip:

<!-- code: run-bench -->
```text
-D chip.log -trace serial_update_parameters
```

**QEMU's monitor.** Through a second socket file, `monitor.sock`, you can ask QEMU about the machine. You do that once, below:

<!-- code: run-bench -->
```text
-monitor unix:monitor.sock,server=on,wait=off
```

The rest gives the machine two processors, a disk, and a network card. QEMU passes TCP port 2222 of the host on to QNX's `sshd`.

### Start the machine

Open a second terminal in the same folder. This is **the QNX terminal** from now on:

<!-- bench: start -->
```bash
./run-bench
```

QNX boots in a few seconds and prints `Startup complete`. Press Enter and you have a `#` prompt: a root shell on the machine's console.

> **Note:** If QNX stops during boot and prints nothing after `Booting from ROM`, your processor is newer than QNX 8.0 expects. Stop QEMU with Ctrl-a x and start it with an older processor model: `CPU=Icelake-Server ./run-bench`. An Intel Xeon 6 host needs this.

To stop the machine later, press **Ctrl-a**, then **x**.

### Check: the chip is there, and no driver holds it

First the hardware. Ask QEMU for its serial chips, in **the host terminal**:

<!-- host -->
```bash
echo "info qtree" | nc -U -N monitor.sock | grep -A 3 "dev: isa-serial"
```

<!-- expect: host -->
```text
          dev: isa-serial, id ""
            index = 1 (0x1)
            iobase = 744 (0x2e8)
            irq = 5 (0x5)
--
          dev: isa-serial, id ""
            index = 0 (0x0)
            iobase = 1016 (0x3f8)
            irq = 4 (0x4)
```

The machine has two serial chips. The second one in the list is the console you type in. The first one is yours: I/O port `0x2e8`, interrupt 5.

Now the software. In **the QNX terminal**, list the serial devices:

<!-- qnx -->
```sh
ls /dev/ser*
```

<!-- expect: qnx -->
```text
/dev/ser1  /dev/ser2
```

Those are the two serial ports that QNX's own driver takes. There is no device for your chip. Then ask which interrupts that driver holds. `pidin` is QNX's `ps`, and `pidin irq` lists each thread with the interrupts it holds:

<!-- qnx -->
```sh
pidin irq | grep -A 1 devc-ser8250
```

<!-- expect: qnx -->
```text
   ...   1 proc/boot/devc-ser8250
   ...   2 proc/boot/devc-ser8250
                1            0x4    0 ----- =PULSE ...
   ...   3 proc/boot/devc-ser8250
                2            0x3    0 ----- =PULSE ...
```

In the outputs on these pages, `...` stands for a value that differs from machine to machine, such as a process ID.

`devc-ser8250` is QNX's own serial driver. QNX names its character drivers `devc-` and then the hardware. Each line that starts with a process ID is one of its threads, and the line under a thread is an interrupt that the thread holds: `0x4` and `0x3`. Nothing holds interrupt 5.

You have a chip with no driver. The rest of the codelab builds one.

---

## Make the device appear
Duration: 12:00

A QNX driver is an ordinary program. On this page the driver touches no hardware at all. It only tells the kit that a device exists, and the kit does the rest.

In **the host terminal**, take this page's file as your driver:

<!-- host -->
```bash
cp steps/2-appear.c devc-sensor.c
```

Open `devc-sensor.c` in your editor. These are the parts to read.

### One structure for the driver, one for each device

<!-- code: steps/2-appear.c -->
```c
TTYCTRL ttyctrl;                    /* one for the whole driver; the kit's macros use this name */
static TTYDEV tty;                  /* one for each device */
```

`TTYCTRL` is the kit's state for the whole driver. The kit's locking macros refer to a variable with exactly the name `ttyctrl`, so you cannot call it anything else. `TTYDEV` is one device: its buffers, its name, its speed, and the `termios` settings that `stty` shows.

### The one function the kit calls

<!-- code: steps/2-appear.c -->
```c
/* The kit calls this when a program wrote, or changed the line settings with stty. Nothing to do yet. */
int tto(TTYDEV *dev, int action, int arg) {
    (void)dev, (void)action, (void)arg;
    return 0;
}
```

The kit calls `tto()` when there is something to do on the output side. Every driver built on the kit must have this function, even a driver that does nothing.

### Start the kit

<!-- code: steps/2-appear.c -->
```c
    /* The kit fills in a raw line's settings, then reads the options every serial driver takes, such as -b. */
    ttc(TTC_INIT_RAW, &init, 0);
    while ((opt = getopt(argc, argv, IO_CHAR_SERIAL_OPTIONS)) != -1) ttc(TTC_SET_OPTION, &init, opt);

    /* The kit sets up its message handling. */
    ttyctrl.max_devs = 1;
    if (ttc(TTC_INIT_PROC, &ttyctrl, PRIORITY) == -1) { perror("devc-sensor: the driver kit didn't start"); return EXIT_FAILURE; }
```

The driver controls the kit with `ttc()`. `TTC_INIT_RAW` fills `init` with the settings of a raw line: bytes pass through unchanged, with no line editing. `TTC_SET_OPTION` gives the kit one command-line option at a time. These two statements give your driver the options that all QNX serial drivers share, such as `-b 115200` for the speed and `-I` for the size of the input buffer. You write no code for them.

The statements that come next in the file give the device its three buffers and copy the first settings from `init`. Leave them as they are. One of them is worth a look: it clears the two flow control flags, because this first driver has no flow control, and `stty` should not say that it has.

### Describe the device and give it a name

<!-- code: steps/2-appear.c -->
```c
    if (ttc(TTC_INIT_CC, &tty, 0) == -1
        || ttc(TTC_INIT_TTYNAME, &tty, SET_NAME_NUMBER(1) | NUMBER_DEV_FROM_USER) == -1
        || ttc(TTC_INIT_ATTACH, &tty, 0) == -1) {
        perror("devc-sensor: can't take /dev/sersensor1");
        return EXIT_FAILURE;
    }

    /* The kit takes over this thread, and the program goes on running in the background. */
    ttc(TTC_INIT_START, &ttyctrl, 0);
```

`TTC_INIT_TTYNAME` puts the number 1 after the name `/dev/sersensor`.

`TTC_INIT_ATTACH` registers the name with QNX. From now on, each `open()` of `/dev/sersensor1` on the machine sends a message to your program. QNX calls a program that answers such messages a **resource manager**. Every QNX driver is one, and the kit is most of yours.

`TTC_INIT_START` lets the kit start to answer messages. Your `main()` does not go on after it.

> **Note:** The name starts with `ser` on purpose. `stty` shows a device as `Type: serial` only when its name starts with `/dev/ser`.

> **Note:** QNX's guide to the kit also lists a call with `TTC_INIT_POWER`. The kit in the QNX 8.0 platform that we installed does not know that command: it answers `Unknown ttc option type`. So this driver does not make the call.

### Build it and copy it to QNX

In **the host terminal**:

<!-- host -->
```bash
qcc -Vgcc_ntox86_64 -Wall -o devc-sensor devc-sensor.c -lio-char -lsmmu -lsecpol
scp -F ssh.conf devc-sensor bench:/data/
```

`qcc` is QNX's compiler driver, and `-Vgcc_ntox86_64` picks the build for QNX on an Intel or AMD processor. `-lio-char` is the kit. The kit itself needs the other two libraries. `/data` is the image's writable disk.

### Check: the device exists and stty reads it

In **the QNX terminal**, start the driver. It goes to the background by itself:

<!-- qnx -->
```sh
/data/devc-sensor
ls /dev/ser*
```

<!-- expect: qnx -->
```text
/dev/ser1  /dev/ser2  /dev/sersensor1
```

Now ask for the serial line's settings:

<!-- qnx -->
```sh
stty < /dev/sersensor1
```

<!-- expect: qnx -->
```text
Name:  /dev/sersensor1
Type:  serial
Opens: 1
+raw
+imaxbel
+onlcr
 intr=^C  quit=^\ erase=^?  kill=^U   eof=^D start=^Q  stop=^S  susp=^Z
lnext=^V   min=01  time=00   pr1=^[   pr2=5B  left=44 right=43    up=41
 down=42   ins=40   del=50  home=48   end=59
par=none bits=8 stopb=1 baud=9600 rows=0,0
```

The last line of the output is the one to remember: no parity, 8 data bits, 1 stop bit, 9,600 baud. You wrote no code for `open()` or for `stty`. The kit answered both. Nothing reaches the chip yet: that is the next page.

---

## Send
Duration: 12:00

Now the driver talks to the chip. Stop the old driver first, because only one program can hold the name. `slay` stops a program by its name, like `pkill` on Linux. In **the QNX terminal**:

<!-- qnx -->
```sh
slay devc-sensor
```

In **the host terminal**, take this page's file:

<!-- host -->
```bash
cp steps/3-send.c devc-sensor.c
```

Open it. These are the new parts.

### The chip's registers

A 16550's registers sit at eight I/O ports in a row. The file's first lines name each register by its distance from the first I/O port, and the driver reads and writes them through two small functions:

<!-- code: steps/3-send.c -->
```c
static uint8_t reg(int r) { return in8(port + r); }
static void set(int r, uint8_t value) { out8(port + r, value); }
```

`in8()` and `out8()` read and write one I/O port. A program must do two things before it can use them. Both are in this page's file:

<!-- code: steps/3-send.c -->
```c
    /* The chip: eight ports from the first one. This gives the handle that in8() and out8() take. */
    port = mmap_device_io(8, init.port);
```

<!-- code: steps/3-send.c -->
```c
    if (ThreadCtl(_NTO_TCTL_IO_LEVEL, (void *)(uintptr_t)_NTO_IO_LEVEL_1) == -1) return -1;
```

`mmap_device_io()` gives the handle that `in8()` and `out8()` take. On a PC nothing is mapped: the handle is the I/O port's number. The call is there so that the same code works on processors where a chip's registers are in memory. `ThreadCtl()` asks the kernel for I/O privilege, the right to use I/O port instructions at all. On the page "Take root away" you will see that QNX can refuse it.

### The speed and the character format

When a program runs `stty baud=19200`, the kit stores the new speed in `tty.baud` and calls `tto()` with the action `TTO_STTY`. The driver turns the kit's numbers into the chip's:

<!-- code: steps/3-send.c -->
```c
/* The speed and the character format (data bits, parity, stop bits), from what stty left in the kit's device. */
static void line_settings(void) {
    unsigned divisor = CLOCK / 16 / (tty.baud ? tty.baud : 9600);
    if (divisor == 0) divisor = 1;                     /* 115,200 baud is as fast as this chip goes */
    uint8_t format = (tty.c_cflag & CSIZE) == CS5 ? 0 : (tty.c_cflag & CSIZE) == CS6 ? 1 : (tty.c_cflag & CSIZE) == CS7 ? 2 : 3;
    if (tty.c_cflag & CSTOPB) format |= LC_STOP2;
    if (tty.c_cflag & PARENB) format |= LC_PARITY | (tty.c_cflag & PARODD ? 0 : LC_EVEN);
    set(LINE_CTRL, format | LC_DIVISOR);
    set(DIVISOR_LOW, divisor & 0xff);
    set(DIVISOR_HIGH, divisor >> 8);
    set(LINE_CTRL, format);
}
```

The chip makes its speed by dividing a clock. While the `LC_DIVISOR` bit is set, the first two I/O ports hold the divisor. When the bit is cleared, they are the data register and the interrupt enable register again.

### Sending

When a program writes to the device, the kit puts the bytes in the device's output buffer and calls `tto()` with `TTO_DATA`:

<!-- code: steps/3-send.c -->
```c
/* Moves what the kit has queued for sending into the chip, as much as the chip's buffer takes. */
static void send(void) {
    if (!(reg(LINE_STATUS) & LS_CAN_SEND)) return;
    dev_lock(&tty);
    for (int n = 0; n < FIFO && tty.obuf.cnt > 0; n++) set(DATA, tto_getchar(&tty));
    dev_unlock(&tty);
}

/* The kit calls this when a program wrote, or changed the line settings with stty. */
int tto(TTYDEV *dev, int action, int arg) {
    (void)arg;
    switch (action) {
    case TTO_DATA:
        send();
        return tto_checkclients(dev);
    case TTO_STTY:
        line_settings();
        break;
    }
    return 0;
}
```

The chip has a send buffer of 16 bytes. When the chip says the buffer is empty (`LS_CAN_SEND`), the driver may give it 16 bytes and no more. `tto_getchar()` takes the next byte out of the kit's output buffer, and `dev_lock()` guards that buffer meanwhile. `tto_checkclients()` asks the kit whether a program is waiting for what just happened, for example for room to write more.

### Build and copy

In **the host terminal**:

<!-- host -->
```bash
qcc -Vgcc_ntox86_64 -Wall -o devc-sensor devc-sensor.c -lio-char -lsmmu -lsecpol
scp -F ssh.conf devc-sensor bench:/data/
```

### Check: hello crosses the wire

Open a third terminal in the same folder. This is **the wire terminal**. Plug it into the chip:

<!-- wire: open -->
```bash
nc -U sensor.sock
```

It prints nothing and waits. In **the QNX terminal**, start the new driver and write to the device:

<!-- qnx -->
```sh
/data/devc-sensor
echo hello > /dev/sersensor1
```

Look at **the wire terminal**:

<!-- expect: wire -->
```text
hello
```

Your driver moved five letters and a line end from a QNX program into a chip, and QEMU carried them out to the host.

### Check: stty reaches the chip

In **the QNX terminal**:

<!-- qnx -->
```sh
stty baud=19200 par=even bits=7 < /dev/sersensor1
```

In **the host terminal**, look in the chip's own log. The console's chip writes to that log too, so pick out your chip's entry by its speed. The chip writes one entry for each register that `line_settings()` sets, and `uniq` shows the same entry only once:

<!-- host -->
```bash
grep baudrate=19200 chip.log | uniq
```

<!-- expect: host -->
```text
serial_update_parameters baudrate=19200 parity='E' data=7 stop=1
```

That entry was written by the emulated chip, not by your driver. The chip was told 19,200 baud, even parity and 7 data bits, because `line_settings()` worked out the right divisor and bits. Put the settings back as they were, in **the QNX terminal**:

<!-- qnx -->
```sh
stty baud=9600 par=none bits=8 < /dev/sersensor1
```

### What does not work yet

Send a longer text, in **the QNX terminal**:

<!-- qnx -->
```sh
echo "The quick brown fox jumps over the lazy dog" > /dev/sersensor1
```

Look at **the wire terminal**. The text stops after 16 characters:

<!-- wire: lacks lazy dog -->
<!-- expect: wire -->
```text
The quick brown
```

The driver filled the chip's buffer of 16 bytes once, and then nobody called `tto()` again. The rest of the text is still in the kit's output buffer. The chip must tell the driver when it has room for more. A chip does that with an interrupt.

---

## Receive, by interrupt
Duration: 20:00

Stop the driver in **the QNX terminal**:

<!-- qnx -->
```sh
slay devc-sensor
```

In **the host terminal**, take this page's file:

<!-- host -->
```bash
cp steps/4-receive.c devc-sensor.c
```

### An interrupt that arrives as a message

On QNX a driver does not need code that runs inside the kernel. It asks the kernel to turn the interrupt into a **pulse**, a small message, and handles it in an ordinary thread:

<!-- code: steps/4-receive.c -->
```c
    int me = message_connect(ttyctrl.dpp, MSG_FLAG_SIDE_CHANNEL);
    int pulse = pulse_attach(ttyctrl.dpp, MSG_FLAG_ALLOC_PULSE, 0, interrupted, NULL);
```

<!-- code: steps/4-receive.c -->
```c
    SIGEV_PULSE_INIT(&event, me, PRIORITY, pulse, 0);
    interrupt = InterruptAttachEvent(irq, &event, 0);
    if (interrupt == -1) return -1;
    set(INT_ENABLE, INT_RECEIVED | INT_LINE);
```

`ttyctrl.dpp` is the kit's own message loop. `pulse_attach()` adds one more kind of message to it, with your function `interrupted()` as its handler. `InterruptAttachEvent()` tells the kernel: when interrupt 5 happens, send that pulse. The kernel then masks the interrupt. That means it shuts the interrupt out until the driver lets it in again. The last statement tells the chip what to interrupt for: a received byte, and an error on the serial line.

### Taking what the chip received

<!-- code: steps/4-receive.c -->
```c
/* Takes everything the chip received and gives it more to send, until it has nothing more to say. */
static int serve_chip(void) {
    int wake = 0;
    while (!(reg(INT_ID) & INT_NOTHING)) {
        for (uint8_t status; (status = reg(LINE_STATUS)) & (LS_RECEIVED | LS_BREAK);) {
            unsigned c = reg(DATA);
            if (status & LS_BREAK) c |= TTI_BREAK;
            else if (status & LS_OVERRUN) c |= TTI_OVERRUN;
            else if (status & LS_FRAME) c |= TTI_FRAME;
            else if (status & LS_PARITY) c |= TTI_PARITY;
            wake |= tti(&tty, c);
        }
        if (tty.obuf.cnt > 0 || (reg(INT_ENABLE) & INT_CAN_SEND)) wake |= tto(&tty, TTO_DATA, 0);
    }
    return wake;
}
```

`tti()` is the other half of the kit's interface. The kit calls your `tto()` about output, and you call the kit's `tti()` with input. You hand it one received byte, with an error flag if the chip reported one. The kit puts the byte in the device's input buffer. It returns 1 when the kit then has work to do, such as waking a program that waits to read.

The last statement of the loop is the answer to the text that was cut off on the page "Send". The same interrupt also happens when the chip's send buffer is empty, and the driver then calls its own `tto()` to give the chip the next 16 bytes. `send()` now switches that interrupt on only while there is something left to send:

<!-- code: steps/4-receive.c -->
```c
    /* The chip says when it can take more only while there is more to give it. */
    uint8_t enabled = reg(INT_ENABLE);
    set(INT_ENABLE, tty.obuf.cnt > 0 ? enabled | INT_CAN_SEND : enabled & ~INT_CAN_SEND);
```

### The handler

<!-- code: steps/4-receive.c -->
```c
/* The chip's interrupt arrives here as a pulse, and is shut out until this lets it in again. */
static int interrupted(message_context_t *ctp, int code, unsigned flags, void *handle) {
    (void)ctp, (void)code, (void)flags, (void)handle;
    int wake = serve_chip();
    InterruptUnmask(0, interrupt);
    if (wake) iochar_send_event(&tty);
    return 0;
}
```

The handler serves the chip, lets the interrupt in again with `InterruptUnmask()`, and wakes the kit with `iochar_send_event()` if `tti()` or `tto()` asked for that.

The driver also takes one more argument now, in the form that QNX's own serial drivers use: the chip's I/O port in hex, a comma, and its interrupt. `devc-sensor 2e8,5` is the same as `devc-sensor`, because `2e8,5` is the default. You will use the argument on the next page.

### Build and copy

In **the host terminal**:

<!-- host -->
```bash
qcc -Vgcc_ntox86_64 -Wall -o devc-sensor devc-sensor.c -lio-char -lsmmu -lsecpol
scp -F ssh.conf devc-sensor bench:/data/
```

### Check: the driver holds interrupt 5

In **the QNX terminal**, start the driver and ask what you asked on the page "A machine with a spare serial port":

<!-- qnx -->
```sh
/data/devc-sensor
pidin irq | grep -A 1 devc-sensor
```

<!-- expect: qnx -->
```text
   ...   1 data/devc-sensor
   ...   2 data/devc-sensor
                1            0x5    0 ----- =PULSE ...
```

Interrupt 5 has a driver now, and it is yours. Thread 1 is your program. Thread 2 is the interrupt service thread that QNX 8 made when you called `InterruptAttachEvent()`. It delivers the pulse.

### Check: the long text arrives whole

In **the QNX terminal**:

<!-- qnx -->
```sh
echo "The quick brown fox jumps over the lazy dog" > /dev/sersensor1
```

In **the wire terminal**, the whole text follows the cut text that the page "Send" left there:

<!-- expect: wire -->
```text
The quick brown The quick brown fox jumps over the lazy dog
```

### Check: the host talks, QNX hears

In **the QNX terminal**, read from the device. `cat` waits:

<!-- qnx: stays -->
```sh
cat /dev/sersensor1
```

In **the wire terminal**, be the sensor. Type a reading and press Enter:

<!-- wire: type -->
```text
temperature 21.5
```

Look at **the QNX terminal**:

<!-- expect: qnx -->
```text
temperature 21.5
```

When you pressed Enter, `nc` sent the text. Each byte went through the chip and into `tti()`, each interrupt reached the driver as a pulse, and `cat` woke up to print what the kit had. Stop `cat` with **Ctrl-C** in the QNX terminal, and stop `nc` with **Ctrl-C** in the wire terminal: the next check needs the wire for itself.

<!-- qnx: ctrl-c -->
<!-- wire: ctrl-c -->

The driver sends, receives and takes its settings from `stty`. It looks finished.

### Check: 50,000 lines of text

A few typed characters do not show that the interrupt handling is right. A flood does.

The driver gives the kit an input buffer of 2,048 bytes: that is `.isize` in `main()`. A real serial line at 9,600 baud brings 960 bytes a second, and a program that reads has plenty of time. QEMU's wire has no speed at all. It delivers as fast as the driver takes, and that is faster than `cat` reads. When the input buffer is full, the kit drops what comes next, and this driver has no flow control to hold the host back. So for this test, start the driver with an input buffer that holds the whole flood. `-I` is one of the options that the kit reads for you.

In **the QNX terminal**:

<!-- qnx -->
```sh
slay devc-sensor
/data/devc-sensor -I 400000
cat /dev/sersensor1 > /data/got &
```

In **the host terminal**, make 50,000 numbered lines of text and push them down the wire. The `sleep` keeps the connection open until QEMU has passed everything on, and `timeout` stops `nc` if it is still there after 20 seconds:

<!-- host -->
```bash
seq 1 50000 > lines.txt
(cat lines.txt; sleep 8) | timeout 20 nc -U -N sensor.sock > /dev/null; echo "nc ended with $?"
```

<!-- expect: host -->
```text
nc ended with 124
```

124 is `timeout` saying that it had to stop `nc`. You may also see `cat: write error: Broken pipe`: the `cat` on the host was still writing when `nc` was stopped. The wire filled up because the driver stopped taking bytes. See how far it got, in **the QNX terminal**:

<!-- qnx -->
```sh
wc -l < /data/got
```

Fewer than 50,000, and a different number each time you try. In our runs the driver stopped every time: once after 292 lines of text, once after 40,464. If `nc` ended with 0 and you have all 50,000, you were lucky: send them again.

This driver passed the test by hand. Only the flood shows that it is broken.

### The trap

On this machine's interrupt controller, a serial chip's interrupt is **edge-triggered**: the controller notices it only at the moment the chip's interrupt line rises. And while the interrupt is masked, it does not notice a rise at all.

Now think about a byte that arrives after `serve_chip()` returned and before `InterruptUnmask()`. The chip raises its interrupt line. The interrupt is still masked, so nobody sees the rise. And the interrupt line now stays up, because nobody takes the byte. It can never rise again. The driver waits for an interrupt that will not come, and the device is dead until the driver is started again.

![Two timelines of the interrupt line of the chip. In the first, a byte arrives while the interrupt is masked, the line stays up and never rises again. In the second, the driver serves the chip once more after InterruptUnmask, the line falls, and the next byte is seen.](img/trap.png)

The way out is to serve the chip once more after `InterruptUnmask()`. Whatever arrived while the interrupt was masked is taken then, and the interrupt line goes down.

### Fix it

Open `devc-sensor.c`, find `interrupted()`, and add one statement after `InterruptUnmask()`:

<!-- add: devc-sensor.c after "    InterruptUnmask(0, interrupt);" -->
```c
    wake |= serve_chip();   /* a byte that came while the interrupt was shut out raised its line unseen */
```

This call looks useless. It is the most important call in the driver.

Check your edit against the finished file, in **the host terminal**. `diff` prints nothing when the two files are the same. If you wrote a comment of your own, it prints only that:

<!-- host -->
```bash
diff devc-sensor.c steps/4-receive-fixed.c
```

Stop the broken driver in **the QNX terminal**:

<!-- qnx -->
```sh
slay cat devc-sensor
```

Build and copy, in **the host terminal**:

<!-- host -->
```bash
qcc -Vgcc_ntox86_64 -Wall -o devc-sensor devc-sensor.c -lio-char -lsmmu -lsecpol
scp -F ssh.conf devc-sensor bench:/data/
```

### Check: 50,000 lines of text, none lost

The same test again. In **the QNX terminal**:

<!-- qnx -->
```sh
/data/devc-sensor -I 400000
cat /dev/sersensor1 > /data/got &
```

In **the host terminal**:

<!-- host -->
```bash
(cat lines.txt; sleep 8) | timeout 20 nc -U -N sensor.sock > /dev/null; echo "nc ended with $?"
cksum < lines.txt
```

<!-- expect: host -->
```text
nc ended with 0
2937936293 288894
```

This time `nc` ended by itself. `cksum` prints a checksum and a size in bytes. Now the same for what QNX received, in **the QNX terminal**:

<!-- qnx -->
```sh
cksum < /data/got
```

<!-- expect: qnx -->
```text
2937936293 288894
```

The same checksum and the same 288,894 bytes. Every one of them passed through the chip's 16-byte buffer and your interrupt handling, and not one was lost.

Start the driver again with its normal buffer, in **the QNX terminal**:

<!-- qnx -->
```sh
slay cat devc-sensor
/data/devc-sensor
```

You have a complete driver: it sends, it receives, and it takes its settings from `stty`.

---

## Take root away
Duration: 12:00

So far the driver ran as root, because you started it from a root shell. A driver for one chip does not need to be root. This page finds out what it does need.

### An ordinary user, and nothing else

The image has an ordinary user called `qnxuser`. `on -u` starts a program as another user. In **the QNX terminal**:

<!-- qnx -->
```sh
slay devc-sensor
```

<!-- qnx: stays -->
```sh
on -u qnxuser /data/devc-sensor
```

The command does not come back, and it prints nothing. Wait a few seconds, then press **Ctrl-C** and look for the device:

<!-- qnx: ctrl-c -->
<!-- qnx -->
```sh
ls /dev/sersensor1
```

<!-- expect: qnx -->
```text
ls: /dev/sersensor1: No such file or directory
```

No device, and no error message either. The driver was stuck.

On QNX, root's power is split into about 70 separate **abilities**. An ordinary user starts with only a few of them. The driver needs four more:

| Ability | What the driver does with it | Without it |
|---|---|---|
| `pathspace` | registers the name `/dev/sersensor1` | `can't take /dev/sersensor1: Operation not permitted` |
| `rsrcdbmgr` | reserves the device's number | no message: the driver waits for ever, as you just saw |
| `io` | gets I/O privilege, to use I/O port instructions | `no access to port 2e8 or interrupt 5: Operation not permitted` |
| `interrupt` | attaches to the chip's interrupt | the same message |

### An ordinary user with four abilities

`on -A` gives the program one ability. `nonroot,allow,pathspace` reads: for a program that is not root, allow `pathspace`. The `interrupt` ability can be held to one interrupt number, and the driver needs only number 5:

<!-- qnx -->
```sh
on -u qnxuser -A nonroot,allow,pathspace -A nonroot,allow,rsrcdbmgr -A nonroot,allow,io -A nonroot,allow,interrupt:5 /data/devc-sensor
ls -l /dev/sersensor1
```

<!-- expect: qnx -->
```text
crw-rw-rw-  1 qnxuser qnxuser 6,   1 ... /dev/sersensor1
```

The device is there, and it belongs to `qnxuser`. Check who the driver runs as:

<!-- qnx -->
```sh
pidin -p devc-sensor -F "%N %U"
```

<!-- expect: qnx -->
```text
name                      uid
devc-sensor              1000
```

1000 is `qnxuser`'s user ID. Check that the driver still works. Plug in again, in **the wire terminal**:

<!-- wire: open -->
```bash
nc -U sensor.sock
```

In **the QNX terminal**:

<!-- qnx -->
```sh
echo "sent without root" > /dev/sersensor1
```

Look at **the wire terminal**:

<!-- expect: wire -->
```text
sent without root
```

### Check: another interrupt is refused

Use the same command, but tell the driver that its chip is on interrupt 7. The driver holds the `interrupt` ability for number 5 only:

<!-- qnx -->
```sh
slay devc-sensor
on -u qnxuser -A nonroot,allow,pathspace -A nonroot,allow,rsrcdbmgr -A nonroot,allow,io -A nonroot,allow,interrupt:5 /data/devc-sensor 2e8,7
```

<!-- expect: qnx -->
```text
devc-sensor: no access to port 2e8 or interrupt 7: Operation not permitted
```

### What the four abilities are worth

Be exact about what you gave away. Suppose an attacker takes over this driver through a bug. The attacker does not get root. The attacker gets these four abilities:

- `interrupt:5` is narrow: one interrupt.
- `rsrcdbmgr` lets the driver use QNX's resource database, where device numbers are reserved.
- `pathspace` is wide: the driver could register any name, not only its own.
- `io` is wide too. QNX cannot hold it to one chip's I/O ports. A program with I/O privilege can use every I/O port of the machine.

The next page makes the name narrow. Nothing makes `io` narrow: that is the price of a driver that uses I/O ports.

---

## Run it under a security policy
Duration: 25:00

A long `on` command works, but nobody wants to keep a machine's security in command lines. QNX has a better place for it: a **security policy**, one file for the whole machine that says what each program may do. Each program runs under a **type**, and the policy has the rules for each type.

You do not write the policy from nothing. QNX can watch the machine and write down what each program really did. You read what it wrote, take out what you do not want, and build the image again with that policy enforced.

### Build the image again, in developer mode

Stop the machine: press **Ctrl-a**, then **x**, in the QNX terminal.

<!-- bench: stop -->

In **the host terminal**, build the image with a security policy in developer mode. `mkqnximage` keeps the options from its first run, so you give only the new one:

<!-- host -->
```bash
cd vm
mkqnximage --secpol=develop
cd ..
```

Start the machine again in **the QNX terminal**:

<!-- bench: start -->
```bash
./run-bench
```

A new image has an empty `/data`. Copy the driver again, in **the host terminal**:

<!-- host -->
```bash
scp -F ssh.conf devc-sensor bench:/data/
```

In developer mode every system program already runs under a type, and nothing is refused yet. QNX's policy generator, `secpolgenerate`, records every ability that any program uses.

### Show the generator everything you will want to do

The generator only knows what it saw. So do each thing that you will later want to be allowed: start the driver, write, change the speed, read, and stop the driver.

Plug in first, in **the wire terminal**:

<!-- wire: open -->
```bash
nc -U sensor.sock
```

`on -T` starts a program under a type. The type `devc_sensor_t` does not exist yet. In developer mode you may simply use the name. In **the QNX terminal**:

<!-- qnx -->
```sh
on -T devc_sensor_t -u qnxuser /data/devc-sensor
echo hello > /dev/sersensor1
stty baud=19200 < /dev/sersensor1
```

<!-- qnx: stays -->
```sh
cat /dev/sersensor1
```

Type a reading in **the wire terminal**:

<!-- wire: type -->
```text
temperature 21.5
```

It shows in **the QNX terminal**:

<!-- expect: qnx -->
```text
temperature 21.5
```

Stop `cat` there with **Ctrl-C**. Then stop the driver, and save what the generator wrote:

<!-- qnx: ctrl-c -->
<!-- qnx -->
```sh
slay devc-sensor
cat /dev/secpolgenerate/policy > /data/learned.txt
```

### Read what the generator wrote

In **the host terminal**, fetch the file and print your driver's part of it:

<!-- host -->
```bash
scp -F ssh.conf bench:/data/learned.txt .
sed -n '/Rules for type devc_sensor_t /,/^derive_type/p' learned.txt
```

<!-- expect: host -->
```text
# === Rules for type devc_sensor_t ============
allow_attach devc_sensor_t {
    /dev/sersensor1
};
allow devc_sensor_t self:ability {
    nonroot
    pathspace
    rsrcdbmgr
    prot_exec
    interrupt:5
    io:0
    map_fixed
    public_channel
    settypeid:devc_sensor_t__run
};
derive_type devc_sensor_t run devc_sensor_t__run;
```

The file is a policy for the whole machine, and it is about 500 lines long. This part is your driver's, and you know most of it from the last page:

- `allow_attach` is the one name the driver may register. This makes `pathspace` narrow.
- `nonroot` is not an ability. It says that the abilities in this block also hold when the driver runs as an ordinary user. Without it, they would hold only for root.
- `pathspace`, `rsrcdbmgr`, `interrupt:5` and `io` are your four abilities. The `0` after `io` is a level of I/O privilege, the one that the driver asked for. It is not an I/O port.
- `prot_exec`, `map_fixed` and `public_channel` are new. They are among the few abilities that every program has when there is no policy, so you did not have to give them with `on -A`. Under a policy, a type has only what its rules say. A resource manager needs `public_channel` for the channel on which programs send it messages. Without it, the driver stops at once with `Unable to create dispatch structure`.
- `settypeid` and `derive_type` come from the kit. Inside your driver, the kit calls `secpol_transition_type()` to drop privileges, and `derive_type` says which type that leads to: `devc_sensor_t__run`. That type has no `allow` rules at all, as this shows:

<!-- host -->
```bash
grep devc_sensor_t__run learned.txt
```

<!-- expect: host -->
```text
type devc_sensor_t__run;
    settypeid:devc_sensor_t__run
derive_type devc_sensor_t run devc_sensor_t__run;
```

A running driver keeps what it already took, its I/O privilege included, and may ask for nothing more.

The generator also wrote down what the console did, because the console's shell runs under a type too:

<!-- host -->
```bash
sed -n '/Rules for type console_t /,/^};/p' learned.txt
```

<!-- expect: host -->
```text
# === Rules for type console_t ============
allow console_t self:ability {
    spawn_setuid:1000
    spawn_setgid:1000
    setgid:1000
    spawn
    fork
    prot_exec
    signal:15
    pgrp
    map_fixed
    xprocess_query:...
    channel_connect:devb_t,devc_sensor_t
    settypeid:devc_sensor_t
};
```

Five of these rules are about your driver:

- `spawn_setuid:1000` and `spawn_setgid:1000`: the console may start a program as user 1000. That was your `on -u qnxuser`.
- `settypeid:devc_sensor_t`: it may start a program under the driver's type. That was your `on -T`.
- `channel_connect:devb_t,devc_sensor_t`: it may send messages to the disk driver and to your driver. `echo`, `stty` and `cat` on `/dev/sersensor1` are messages to your driver.
- `signal:15`: it may send signal 15, `SIGTERM`, to another user's process. That was your `slay`.

### Trim it

> **Important:** The generator writes down what happened, not what should be allowed. On a real product you run the product's real work while the generator watches, and you read every rule before you use the file. QNX's guide to that is [Developing systems with a security policy](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/tuning.html).

One rule is there only because you stopped the driver while the generator watched. Suppose that on the finished machine, nobody at the console may stop the driver. Take `signal:15` out of the console's block, and keep the result as the machine's policy. In **the host terminal**:

<!-- host: nonzero -->
```bash
sed '/Rules for type console_t /,/^};/{/signal:15/d}' learned.txt > sensor.policy
diff learned.txt sensor.policy
```

`diff` prints where the two files differ, and then the one rule that is gone:

<!-- expect: host -->
```text
<     signal:15
```

### Build the image with the policy enforced

Stop the machine with **Ctrl-a**, then **x**, in the QNX terminal.

<!-- bench: stop -->

In **the host terminal**:

<!-- host -->
```bash
cd vm
mkqnximage --secpol=secure --policy=../sensor.policy
cd ..
```

Start the machine in **the QNX terminal**:

<!-- bench: start -->
```bash
./run-bench
```

Copy the driver once more, in **the host terminal**:

<!-- host -->
```bash
scp -F ssh.conf devc-sensor bench:/data/
```

### Check: another interrupt is refused

In **the QNX terminal**, start the driver under its type, on the wrong interrupt:

<!-- qnx -->
```sh
on -T devc_sensor_t -u qnxuser /data/devc-sensor 2e8,7
```

<!-- expect: qnx -->
```text
devc-sensor: no access to port 2e8 or interrupt 7: Operation not permitted
```

The policy says `interrupt:5`. And this time nobody can add an ability on the command line. Try the long command from the last page:

<!-- qnx -->
```sh
on -u qnxuser -A nonroot,allow,pathspace -A nonroot,allow,rsrcdbmgr -A nonroot,allow,io -A nonroot,allow,interrupt:5 /data/devc-sensor
```

<!-- expect: qnx -->
```text
on: Operation not permitted (/data/devc-sensor)
```

Even the root shell on the console may not hand out abilities any more. The only way to start the driver is the way the policy describes.

### Check: the driver runs under its own type

<!-- qnx -->
```sh
on -T devc_sensor_t -u qnxuser /data/devc-sensor
pidin -p devc-sensor -F "%N %U %30_"
```

<!-- expect: qnx -->
```text
name                      uid type
devc-sensor              1000 devc_sensor_t__run
```

It runs as user 1000 under `devc_sensor_t__run`, the type with no rules. It still works. Plug in again, in **the wire terminal**:

<!-- wire: open -->
```bash
nc -U sensor.sock
```

In **the QNX terminal**:

<!-- qnx -->
```sh
echo "sent under a policy" > /dev/sersensor1
```

Look at **the wire terminal**:

<!-- expect: wire -->
```text
sent under a policy
```

### Check: root over ssh cannot reach the device

The policy holds every program on the machine, root's programs too. Over ssh you are root, under a type called `user_root_t`. While the generator watched, that type copied files, and it never opened the sensor's device. Try to write to the device over ssh, in **the host terminal**:

<!-- host: nonzero -->
```bash
ssh -F ssh.conf bench 'echo intruder > /dev/sersensor1'
```

<!-- wire: lacks intruder -->
<!-- expect: host -->
```text
sh: cannot create /dev/sersensor1: Operation not permitted
```

Nothing arrived in the wire terminal. The policy has no rule that lets `user_root_t` send a message to your driver, so root cannot even open the device.

### Check: the console cannot stop the driver

This is the rule you took out. In **the QNX terminal**:

<!-- qnx -->
```sh
slay devc-sensor
pidin -p devc-sensor -F "%N %U %30_"
```

<!-- expect: qnx -->
```text
kill(..., 15) : Operation not permitted
devc-sensor              1000 devc_sensor_t__run
```

`slay` is refused, and the driver is still there.

> **Note:** The console is held to the policy like everything else. It can do what it did while the generator watched, and little more. A command with a pipe now fails with `can't create pipe`, because you used no pipe at the console in developer mode. When something you need is refused on a machine with a generated policy, the generator did not see enough.

---

## What you built
Duration: 3:00

You built a driver for a chip, tested it against a device that was never on your desk, fixed a bug that a test by hand did not show, and took the driver from root down to a policy type that may register one name, attach to one interrupt and use I/O ports.

### What you learned

- A QNX driver is an ordinary program, a resource manager. It registers a name and answers messages.
- With the character driver kit, your code is `tto()` for output, `tti()` for input, and the chip between them. The kit does `open()`, `read()`, `write()` and `stty`.
- An interrupt can arrive as a pulse in a normal thread. When the interrupt is edge-triggered, as a PC serial chip's is, the chip must be served once more after `InterruptUnmask()`.
- A test that floods the driver finds what a test by hand does not.
- A driver needs four abilities, not root. A security policy holds it to one name and one interrupt. It cannot hold I/O privilege to one chip.
- The policy generator writes down what it saw. You read it, trim it, and test what the machine then refuses.

### What this driver leaves out

It is a first driver. A serial driver for a product also needs these:

- Flow control. This driver has none, which is why the flood needed a big buffer. A full driver stops sending while the kit says that the other side asked for a pause, tells the kit when the CTS line changes, and lowers RTS when the kit asks through the `TTO_CTRL` action of `tto()`.
- The other modem control lines and break: the `TTO_CTRL` and `TTO_LINESTATUS` actions.
- A clean stop. After `slay`, this driver leaves the chip's interrupts switched on.
- A start at boot, from the image's startup script, under the driver's type.
- More than one serial port in one driver, and power management.

### If something goes wrong

| What you see | What it means |
|---|---|
| QNX prints nothing after `Booting from ROM` | Your processor is newer than QNX 8.0 expects. Start the machine with `CPU=Icelake-Server ./run-bench`. |
| `scp: dest open "/data/devc-sensor": Failure` | The old driver still runs, or stopped less than a second ago. Run `slay devc-sensor` in the QNX terminal, then copy again. |
| A command at the QNX console does not come back | Press Ctrl-C. A driver that waits for ever lacks the `rsrcdbmgr` ability. |
| `Operation not permitted`, on a machine with an enforced policy | The policy has no rule for what you tried. That is the policy at work. |
| `ksh: can't create pipe - try again` | The same: you used no pipe at the console while the generator watched. |

### Clean up

Stop the machine with **Ctrl-a**, then **x**, in the QNX terminal. To remove the image, in **the host terminal**:

<!-- walk: skip -->
```bash
cd vm
mkqnximage --wipe
cd ..
```

### Where to go next

- [Developing a char driver](https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.ddk/topic/char/driver_Char.html), the kit's own guide, with a stub driver and a driver for the Raspberry Pi 4's mini UART.
- [The io-char library reference](https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.ddk/topic/char/lib_ref.html): every `ttc()` command and `TTYDEV` field.
- [Security policies](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/security_policies.html) in the QNX 8.0 documentation, and its [tutorial that builds a system with a security policy](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/tutorial.html).
- [The abilities reference](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/abilities_reference.html): what each ability lets a program do.
