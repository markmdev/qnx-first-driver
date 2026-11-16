id: first-qnx-driver-no-board
title: Your first QNX 8.0 driver with no board
summary: Write a serial port driver with QNX's character driver kit, test it in QEMU with the host as the device, and run it without root under a security policy.
categories: qnx, drivers, qemu
tags: beginner
difficulty: 2
status: published
authors: Mark Morgan
feedback_link: https://github.com/markmdev/qnx-first-driver/issues


# Your first QNX 8.0 driver with no board

## What you will build
Duration: 3:00

### Overview

In this codelab you write a real device driver for QNX 8.0, and you need no hardware to do it.

The device is a serial port: the 16550 chip that every PC has had since the 1980s. QEMU gives your QNX machine one more of them, and QNX's own drivers leave it alone. Your Linux host holds the other end of the wire, so the host plays the sensor that would be plugged into a real board.

You build the driver in four steps. Each step ends in a check that you run:

1. **A machine with a spare serial port.** Nothing in QNX drives the port yet.
2. **Make the device appear.** `/dev/sersensor1` exists and `stty` reads its settings.
3. **Send.** `echo hello > /dev/sersensor1` arrives on the host.
4. **Receive, by interrupt.** What the host sends arrives in QNX, with nothing lost.

Then you take root away:

5. **An ordinary user, and a security policy.** The driver runs as `qnxuser` under a policy type of its own. A start that asks for one more right is refused, and root over ssh cannot open the device.

The finished driver is about 180 lines of C. It is built on QNX's **Character I/O and UART driver kit**, the library `io-char`. The kit answers the programs: `open()`, `read()`, `write()`, `stty`. Your code is the part that touches the chip.

### What you need

- A Linux computer with an Intel or AMD processor and KVM. This codelab was walked on Ubuntu 24.04.
- QNX Software Development Platform 8.0. The licence is free for non-commercial use: see [Get QNX](https://www.qnx.com/getqnx). Install it with QNX Software Center.
- About 100 minutes.

You do not need a board, a cable or root on QNX's side of things. You need `sudo` once on Linux, to install QEMU.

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

Both paths are printed. If `ls` says "No such file", open QNX Software Center and install the package "Character I/O and UART DDK".

### Get the codelab's files

<!-- walk: skip -->
```bash
git clone https://github.com/markmdev/qnx-first-driver.git
cd qnx-first-driver
```

The folder holds the driver as it stands after each step (`steps/`), the script that starts QEMU (`run-bench`), and the settings that `ssh` and `scp` use to reach the QNX machine (`ssh.conf`). Stay in this folder for the whole codelab.

### An ssh key

You copy the driver into QNX with `scp`, and QNX lets root in only with a key. This makes one if you have none:

<!-- host -->
```bash
test -f ~/.ssh/id_ed25519.pub || ssh-keygen -q -t ed25519 -N '' -f ~/.ssh/id_ed25519
```

---

## Step 1: a machine with a spare serial port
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

It takes a few seconds and ends with a list of the options it used. The image is in `vm/output`.

### Read how the machine is started

`mkqnximage` can also start QEMU for you. Here you start it yourself, because the machine needs one thing `mkqnximage` does not give it: a serial port that nothing drives. Look at the script:

<!-- host -->
```bash
cat run-bench
```

Three parts of the QEMU command matter for this codelab.

**The spare serial port.** A PC's first two serial ports are at I/O ports `0x3f8` and `0x2f8`, with interrupts 4 and 3. QNX's own serial driver takes those two. This line adds one more 16550 chip at I/O port `0x2e8`, on interrupt 5:

<!-- code: run-bench -->
```text
-device isa-serial,chardev=sensor,iobase=0x2e8,irq=5
```

**The wire.** The far end of that port is a socket file on the host, `sensor.sock`. Whatever connects to the file is plugged into the port:

<!-- code: run-bench -->
```text
-chardev socket,id=sensor,path=sensor.sock,server=on,wait=off
```

**The chip's own log.** QEMU writes a line to `chip.log` each time a serial chip is given a new speed or character shape. You will use it in step 3 to see what your driver told the chip:

<!-- code: run-bench -->
```text
-D chip.log -trace serial_update_parameters
```

The rest gives the machine two processors, a disk, and a network card that forwards the host's port 2222 to QNX's `sshd`.

### Start the machine

Open a second terminal in the same folder. This is **the QNX terminal** from now on:

<!-- bench: start -->
```bash
./run-bench
```

QNX boots in a few seconds and prints `Startup complete`. Press Enter and you have a `#` prompt: a root shell on the machine's console.

> **Note:** If QNX stops during boot and prints nothing after `Booting from ROM`, your processor is newer than QNX 8.0 expects. Stop QEMU with Ctrl-a x and start it with an older processor model: `CPU=Icelake-Server ./run-bench`. We needed this on an Intel Xeon 6.

To stop the machine later, press **Ctrl-a**, then **x**.

### Check: the port is there, and no driver holds it

First the hardware. Ask QEMU for its devices, in **the host terminal**:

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

Those are the two ports that QNX's own driver takes. There is no device for your chip. Then ask which interrupts that driver holds:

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

`devc-ser8250` is QNX's own serial driver. Each line that starts with a process ID is one of its threads, and the line under a thread is an interrupt that the thread holds: `0x4` and `0x3`. Nothing holds interrupt 5.

You have a chip with no driver. The rest of the codelab writes one.

---

## Step 2: make the device appear
Duration: 12:00

A QNX driver is an ordinary program. This step's driver touches no hardware at all. It only tells the kit that a device exists, and the kit does the rest.

In **the host terminal**, take the step's file as your driver:

<!-- host -->
```bash
cp steps/2-appear.c devc-sensor.c
```

Open `devc-sensor.c` in your editor. It has four parts.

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
/* The kit calls this when a program wrote, or changed the line with stty. Nothing to do yet. */
int tto(TTYDEV *dev, int action, int arg) {
    (void)dev, (void)action, (void)arg;
    return 0;
}
```

`tto()` is the kit's way to tell your driver that there is something to do on the output side. Every driver built on the kit must have it, even one that does nothing.

### Start the kit

<!-- code: steps/2-appear.c -->
```c
    /* The kit fills in a raw line's settings, then reads the options every serial driver takes, such as -b. */
    ttc(TTC_INIT_RAW, &init, 0);
    while ((opt = getopt(argc, argv, IO_CHAR_SERIAL_OPTIONS)) != -1) ttc(TTC_SET_OPTION, &init, opt);

    /* The kit starts its message handling. */
    ttyctrl.max_devs = 1;
    if (ttc(TTC_INIT_PROC, &ttyctrl, PRIORITY) == -1) { perror("devc-sensor: the driver kit didn't start"); return EXIT_FAILURE; }
```

`ttc()` is how the driver controls the kit. `TTC_INIT_RAW` fills `init` with the settings of a raw line: bytes pass through unchanged, with no line editing. `TTC_SET_OPTION` gives the kit one command-line option at a time. Because of these two lines your driver takes the same options as QNX's own serial drivers, such as `-b 115200` for the speed, with no code of yours.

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

`TTC_INIT_TTYNAME` puts the number 1 after the name `/dev/sersensor`. `TTC_INIT_ATTACH` takes that path in QNX's pathname space: from this moment every `open("/dev/sersensor1")` on the machine is a message to your program. `TTC_INIT_START` never returns. The kit now waits for messages and answers them.

> **Note:** The name starts with `ser` on purpose. `stty` treats a device as a serial port only when its name starts with `/dev/ser`.

### Build it and copy it to QNX

In **the host terminal**:

<!-- host -->
```bash
qcc -Vgcc_ntox86_64 -Wall -o devc-sensor devc-sensor.c -lio-char -lsmmu -lsecpol
scp -F ssh.conf devc-sensor bench:/data/
```

`qcc` is QNX's compiler driver, and `-Vgcc_ntox86_64` picks the build for QNX on an Intel or AMD processor. `-lio-char` is the kit. The kit itself needs the other two libraries.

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

Now ask for the line's settings:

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
+ihflow
+ohflow
 intr=^C  quit=^\ erase=^?  kill=^U   eof=^D start=^Q  stop=^S  susp=^Z
lnext=^V   min=01  time=00   pr1=^[   pr2=5B  left=44 right=43    up=41
 down=42   ins=40   del=50  home=48   end=59
par=none bits=8 stopb=1 baud=9600 rows=0,0
```

The last line is the one to remember: no parity, 8 data bits, 1 stop bit, 9,600 baud. You wrote no code for `open()` or for `stty`. The kit answered both. Nothing reaches the chip yet: that is the next step.

---

## Step 3: send
Duration: 12:00

Now the driver talks to the chip. Stop the old driver first, in **the QNX terminal**:

<!-- qnx -->
```sh
slay devc-sensor
```

In **the host terminal**, take this step's file:

<!-- host -->
```bash
cp steps/3-send.c devc-sensor.c
```

Open it. These are the new parts.

### The chip's registers

A 16550 has eight registers, at eight I/O ports in a row. The driver names the ones it uses by their distance from the first port:

<!-- code: steps/3-send.c -->
```c
static uint8_t reg(int r) { return in8(port + r); }
static void set(int r, uint8_t value) { out8(port + r, value); }
```

`in8()` and `out8()` read and write one I/O port. A program may not touch I/O ports just like that. It has to do two things first, and both are in this step's file:

<!-- code: steps/3-send.c -->
```c
    /* The chip: eight ports from the first one, mapped so that in8() and out8() reach them. */
    port = mmap_device_io(8, init.port);
```

<!-- code: steps/3-send.c -->
```c
    if (ThreadCtl(_NTO_TCTL_IO_LEVEL, (void *)(uintptr_t)(_NTO_IO_LEVEL_1 | _NTO_TCTL_IO_LEVEL_INHERIT)) == -1) return -1;
```

`mmap_device_io()` gives the address at which the program reaches the eight ports. `ThreadCtl()` asks the kernel for the right to use port instructions at all. In step 5 you will see that QNX can refuse that right.

### The speed and shape of a character

When a program runs `stty baud=19200`, the kit stores the new speed in `tty.baud` and calls `tto()` with the action `TTO_STTY`. The driver turns the kit's numbers into the chip's:

<!-- code: steps/3-send.c -->
```c
/* The speed and the shape of a character, from what stty left in the kit's device. */
static void line_settings(void) {
    unsigned divisor = CLOCK / 16 / (tty.baud ? tty.baud : 9600);
    uint8_t shape = (tty.c_cflag & CSIZE) == CS5 ? 0 : (tty.c_cflag & CSIZE) == CS6 ? 1 : (tty.c_cflag & CSIZE) == CS7 ? 2 : 3;
    if (tty.c_cflag & CSTOPB) shape |= LC_STOP2;
    if (tty.c_cflag & PARENB) shape |= LC_PARITY | (tty.c_cflag & PARODD ? 0 : LC_EVEN);
    set(LINE_CTRL, shape | LC_DIVISOR);
    set(DIVISOR_LOW, divisor & 0xff);
    set(DIVISOR_HIGH, divisor >> 8);
    set(LINE_CTRL, shape);
}
```

The chip makes its speed by dividing a clock. The first two registers hold the divisor while the `LC_DIVISOR` bit is set, and are the data register again when it is cleared.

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

/* The kit calls this when a program wrote, or changed the line with stty. */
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

The chip has a send buffer of 16 bytes. When it says the buffer is empty (`LS_CAN_SEND`), the driver may give it 16 bytes and no more. `tto_getchar()` takes the next byte out of the kit's buffer, and `dev_lock()` keeps the kit's other threads away from the buffer meanwhile. `tto_checkclients()` tells the kit to look for programs that wait for room to write.

### Build and copy

In **the host terminal**:

<!-- host -->
```bash
qcc -Vgcc_ntox86_64 -Wall -o devc-sensor devc-sensor.c -lio-char -lsmmu -lsecpol
scp -F ssh.conf devc-sensor bench:/data/
```

### Check: hello crosses the wire

Open a third terminal in the same folder. This is **the wire terminal**. Plug it into the port:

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

In **the host terminal**, look in the chip's own log. The console's chip writes to that log too, so pick out your line by its speed:

<!-- host -->
```bash
grep baudrate=19200 chip.log | uniq
```

<!-- expect: host -->
```text
serial_update_parameters baudrate=19200 parity='E' data=7 stop=1
```

That line was written by the emulated chip, not by your driver. The chip was told 19,200 baud, even parity and 7 data bits, because `line_settings()` worked out the right divisor and bits. Put the line back as it was, in **the QNX terminal**:

<!-- qnx -->
```sh
stty baud=9600 par=none bits=8 < /dev/sersensor1
```

### What does not work yet

Send a longer line, in **the QNX terminal**:

<!-- qnx -->
```sh
echo "The quick brown fox jumps over the lazy dog" > /dev/sersensor1
```

Look at **the wire terminal**. The line stops after 32 characters:

<!-- wire: lacks lazy dog -->
<!-- expect: wire -->
```text
The quick brown fox jumps over t
```

The driver filled the chip's buffer of 16 bytes twice, and then nobody called `tto()` again. The rest of the line is still in the kit's buffer. The chip has to say when it has room for more, and a chip says things with an interrupt.

---

## Step 4: receive, by interrupt
Duration: 20:00

Stop the driver in **the QNX terminal**:

<!-- qnx -->
```sh
slay devc-sensor
```

In **the host terminal**, take this step's file:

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
    interrupt = InterruptAttachEvent(irq, &event, _NTO_INTR_FLAGS_TRK_MSK);
    if (interrupt == -1) return -1;
    set(INT_ENABLE, INT_RECEIVED | INT_LINE);
```

`ttyctrl.dpp` is the kit's own message loop. `pulse_attach()` adds one more kind of message to it, with your function `interrupted()` as its handler. `InterruptAttachEvent()` tells the kernel: when interrupt 5 happens, send that pulse. The kernel then shuts the interrupt out (it "masks" it) until the driver lets it in again. The last line tells the chip what to interrupt for: a received byte, and a line error.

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

`tti()` is the other half of the kit's interface: `tto()` is the kit calling you about output, and `tti()` is you giving the kit input. You hand it one received byte, with an error flag if the chip reported one. The kit puts the byte in the device's input buffer and returns 1 when a waiting program should be woken up.

The last line of the loop is the answer to step 3's cut-off line. The same interrupt also fires when the chip's send buffer is empty, and the driver then calls its own `tto()` to give the chip the next 16 bytes. `send()` now switches that interrupt on only while there is something left to send:

<!-- code: steps/4-receive.c -->
```c
    /* The chip says when it can take more only while there is more to give it. */
    uint8_t enabled = reg(INT_ENABLE);
    set(INT_ENABLE, tty.obuf.cnt > 0 ? enabled | INT_CAN_SEND : enabled & ~INT_CAN_SEND);
```

### The handler, and a trap

<!-- code: steps/4-receive.c -->
```c
static int interrupted(message_context_t *ctp, int code, unsigned flags, void *handle) {
    (void)ctp, (void)code, (void)flags, (void)handle;
    int wake = serve_chip();
    InterruptUnmask(irq, interrupt);
#ifndef FALL_INTO_THE_TRAP
    wake |= serve_chip();
#endif
    if (wake) iochar_send_event(&tty);
    return 0;
}
```

The handler serves the chip, lets the interrupt in again with `InterruptUnmask()`, and wakes the kit with `iochar_send_event()` if `tti()` or `tto()` asked for it.

Then it serves the chip a second time. That line looks like it does nothing, and it is the most important line in the driver.

On a PC, this interrupt is seen only at the moment the chip's interrupt line **rises**. Think about a byte that arrives after `serve_chip()` returned and before `InterruptUnmask()`. The chip raises its line. The interrupt is still shut out, so nobody sees the line rise. And the line now stays up, because nobody takes the byte. It can never rise again. The driver waits for an interrupt that will not come, and the port is dead until the driver is started again.

The second `serve_chip()` closes that gap: whatever arrived while the interrupt was shut out is taken now, and the line goes down.

You will fall into the trap on purpose in a moment. That is what the `#ifndef` is for.

### Build two drivers

In **the host terminal**, build the driver, and build it once more without the second look at the chip:

<!-- host -->
```bash
qcc -Vgcc_ntox86_64 -Wall -o devc-sensor devc-sensor.c -lio-char -lsmmu -lsecpol
qcc -Vgcc_ntox86_64 -Wall -DFALL_INTO_THE_TRAP -o devc-sensor-trap devc-sensor.c -lio-char -lsmmu -lsecpol
scp -F ssh.conf devc-sensor devc-sensor-trap bench:/data/
```

### Check: the driver holds interrupt 5

In **the QNX terminal**, start the driver and ask what you asked in step 1:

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

Interrupt 5 has a driver now, and it is yours.

### Check: the long line arrives whole

In **the QNX terminal**:

<!-- qnx -->
```sh
echo "The quick brown fox jumps over the lazy dog" > /dev/sersensor1
```

In **the wire terminal**, the whole line follows the half line that step 3 left there:

<!-- expect: wire -->
```text
The quick brown fox jumps over tThe quick brown fox jumps over the lazy dog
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

Each key you pressed was an interrupt, a pulse, a call to `tti()` and a woken `cat`. Stop `cat` with **Ctrl-C** in the QNX terminal, and stop `nc` with **Ctrl-C** in the wire terminal: the next check needs the wire for itself.

<!-- qnx: ctrl-c -->
<!-- wire: ctrl-c -->

### Check: 50,000 lines, none lost

A few typed characters do not show that the interrupt handling is right. A flood does.

The driver gives the kit an input buffer of 2,048 bytes: that is `.isize` in `main()`. A real line at 9,600 baud brings 960 bytes a second, and a program that reads has plenty of time. QEMU's wire has no speed at all: it delivers as fast as the driver takes. So for this test, start the driver with an input buffer that holds the whole flood. `-I` is one of the options the kit reads for you.

In **the QNX terminal**:

<!-- qnx -->
```sh
slay devc-sensor
/data/devc-sensor -I 400000
cat /dev/sersensor1 > /data/got &
```

In **the host terminal**, make 50,000 numbered lines and push them down the wire. The `sleep` keeps the connection open until QEMU has passed everything on:

<!-- host -->
```bash
seq 1 50000 > lines.txt
(cat lines.txt; sleep 8) | nc -U -N sensor.sock > /dev/null
cksum < lines.txt
```

<!-- expect: host -->
```text
2937936293 288894
```

`cksum` prints a checksum and a size in bytes. Now the same for what QNX received, in **the QNX terminal**:

<!-- qnx -->
```sh
cksum < /data/got
```

<!-- expect: qnx -->
```text
2937936293 288894
```

The same checksum and the same 288,894 bytes. The chip's buffer holds 16 bytes, so that was at least 18,000 interrupts, and not one byte was lost.

### Check: fall into the trap

Now the driver without the second look at the chip. In **the QNX terminal**:

<!-- qnx -->
```sh
slay cat devc-sensor
/data/devc-sensor-trap -I 400000
cat /dev/sersensor1 > /data/got-trap &
```

In **the host terminal**, send the same lines. This time give `nc` at most 20 seconds:

<!-- host -->
```bash
(cat lines.txt; sleep 8) | timeout 20 nc -U -N sensor.sock > /dev/null; echo "nc ended with $?"
```

<!-- expect: host -->
```text
nc ended with 124
```

124 is `timeout` saying that it had to stop `nc`. The wire filled up because the driver stopped taking bytes. You may also see `cat: write error: Broken pipe`: `cat` was still writing when `nc` was stopped. See how far it got, in **the QNX terminal**:

<!-- qnx -->
```sh
wc -l < /data/got-trap
```

Fewer than 50,000 lines, and a different number each time you try. In our runs it stopped every time: once after 292 lines, once after 40,464. This driver would have passed the typing test. Only the flood shows that it is broken.

Put the good driver back, in **the QNX terminal**:

<!-- qnx -->
```sh
slay cat devc-sensor-trap
/data/devc-sensor
```

You have a complete driver: it sends, it receives, and it takes its settings from `stty`.

---

## Step 5: take root away
Duration: 12:00

So far the driver ran as root, because you started it from a root shell. A driver that touches one chip does not need to be root. This step finds out what it does need.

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
| `pathspace` | takes the name `/dev/sersensor1` | `can't take /dev/sersensor1: Operation not permitted` |
| `rsrcdbmgr` | reserves the device's number | no message: the driver waits for ever, as you just saw |
| `io` | uses the chip's I/O ports | `no access to port 2e8 or interrupt 5: Operation not permitted` |
| `interrupt` | attaches to the chip's interrupt | the same message |

### An ordinary user with four abilities

`on -A` gives one ability to the program it starts. The `interrupt` ability can be narrowed to one interrupt number, and the driver needs only number 5:

<!-- qnx -->
```sh
on -u qnxuser -A nonroot,allow,pathspace -A nonroot,allow,rsrcdbmgr -A nonroot,allow,io -A nonroot,allow,interrupt:5 /data/devc-sensor
ls -l /dev/sersensor1
```

<!-- expect: qnx -->
```text
crw-rw-rw-  1 qnxuser qnxuser 6,   1 ... /dev/sersensor1
```

The device is there, and it belongs to `qnxuser`. Check who the driver runs as, and that it still works:

<!-- qnx -->
```sh
pidin -p devc-sensor -F "%N %U"
echo "sent without root" > /dev/sersensor1
```

<!-- expect: qnx -->
```text
name                      uid
devc-sensor              1000
```

1000 is `qnxuser`'s user ID.

### Check: one more right is refused

The same start, but tell the driver that its chip is on interrupt 7. It may attach to interrupt 5 and to no other:

<!-- qnx -->
```sh
slay devc-sensor
on -u qnxuser -A nonroot,allow,pathspace -A nonroot,allow,rsrcdbmgr -A nonroot,allow,io -A nonroot,allow,interrupt:5 /data/devc-sensor 2e8,7
```

<!-- expect: qnx -->
```text
devc-sensor: no access to port 2e8 or interrupt 7: Operation not permitted
```

If this driver had a bug that an attacker could use, the attacker would hold four narrow rights on one chip, and not the machine.

---

## Step 5, continued: a security policy
Duration: 25:00

A long `on` command works, but nobody wants to keep a machine's security in command lines. QNX has a better place for it: a **security policy**, one file for the whole machine that says what each program may do. Each program runs under a **type**, and the policy lists the rights of each type.

You do not write the policy from nothing. QNX can watch the machine and write down what each program really did. You read what it wrote, take out what you do not want, and build the machine again with that policy enforced.

### Build the machine again, in learning mode

Stop the machine: press **Ctrl-a**, then **x**, in the QNX terminal.

<!-- bench: stop -->

In **the host terminal**, build the image with a policy in development mode:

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

In this mode every system program already runs under a type, and a program called `secpolgenerate` records every right that any program uses.

### Show the learner everything you will want to do

The learner only knows what it saw. So do each thing you will later want to be allowed: start the driver, write, change the speed, read, and stop the driver.

Plug in first, in **the wire terminal**:

<!-- wire: open -->
```bash
nc -U sensor.sock
```

`on -T` starts a program under a type. The type `devc_sensor_t` does not exist yet. In this mode you may simply use the name. In **the QNX terminal**:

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

Type a line in **the wire terminal**:

<!-- wire: type -->
```text
temperature 21.5
```

It shows in **the QNX terminal**:

<!-- expect: qnx -->
```text
temperature 21.5
```

Stop `cat` there with **Ctrl-C**. Then stop the driver, and save what the learner wrote:

<!-- qnx: ctrl-c -->
<!-- qnx -->
```sh
slay devc-sensor
cat /dev/secpolgenerate/policy > /data/learned.txt
```

### Read what the learner wrote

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

The file is a policy for the whole machine, about 500 lines. These lines are your driver's, and you know most of them from the last page:

- `allow_attach` is the one name the driver may take.
- `nonroot` says the type may run as an ordinary user.
- `pathspace`, `rsrcdbmgr`, `interrupt:5` and `io:0` are your four abilities. The learner narrowed `io` too, to the level of port access that the driver asked for.
- `prot_exec`, `map_fixed` and `public_channel` are new. They are among the few abilities that every program has when there is no policy, so you did not have to give them with `on -A`. Under a policy, a type has only what its rules say. We tried the policy without `public_channel`: the driver then stops at once with `Unable to create dispatch structure`.
- `settypeid` and `derive_type` are the kit's doing. Once the driver has its ports, its interrupt and its name, the kit moves it to a second type, `devc_sensor_t__run`. Look for that type in the file: it has no `allow` rules at all. A running driver keeps what it took at the start and may ask for nothing more.

The learner also wrote down what the console did, because the console's shell runs under a type too:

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

Four of these lines are about your driver:

- `spawn_setuid:1000` and `spawn_setgid:1000`: the console may start a program as user 1000. That was your `on -u qnxuser`.
- `settypeid:devc_sensor_t`: it may start a program under the driver's type. That was your `on -T`.
- `channel_connect:devb_t,devc_sensor_t`: it may send messages to the disk driver and to your driver. `echo`, `stty` and `cat` on `/dev/sersensor1` are messages to your driver.
- `signal:15`: it may send signal 15, `SIGTERM`, to another user's process. That was your `slay`.

### Trim it

> **Important:** The learner writes down what happened, not what should be allowed. On a real product you read every line of this file before you use it. QNX's guide to that is [Developing systems with a security policy](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/tuning.html).

One line is there only because you stopped the driver while the learner watched. Say that on the finished machine nobody at the console may stop the sensor's driver. Take `signal:15` out of the console's block, and keep the result as the machine's policy. In **the host terminal**:

<!-- host: nonzero -->
```bash
sed '/Rules for type console_t /,/^};/{/signal:15/d}' learned.txt > sensor.policy
diff learned.txt sensor.policy
```

`diff` prints where the two files differ, and then the one line that is gone:

<!-- expect: host -->
```text
<     signal:15
```

### Build the machine with the policy enforced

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

### Check: one more right is refused

In **the QNX terminal**, start the driver under its type, on the wrong interrupt:

<!-- qnx -->
```sh
on -T devc_sensor_t -u qnxuser /data/devc-sensor 2e8,7
```

<!-- expect: qnx -->
```text
devc-sensor: no access to port 2e8 or interrupt 7: Operation not permitted
```

The policy says `interrupt:5`. And this time nobody can add a right on the command line. Try the long command from the last page:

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

It runs as user 1000 under `devc_sensor_t__run`, the type with no rights. It still works. Plug in again, in **the wire terminal**:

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

The policy holds every program on the machine, root's programs too. Over ssh you are root, under a type called `user_root_t`. During the learning session that type copied files, and it never opened the sensor's device. Try to write to the device over ssh, in **the host terminal**:

<!-- host: nonzero -->
```bash
ssh -F ssh.conf bench 'echo intruder > /dev/sersensor1'
```

<!-- wire: lacks intruder -->
<!-- expect: host -->
```text
sh: cannot create /dev/sersensor1: Operation not permitted
```

Nothing arrived in the wire terminal. The policy has no line that lets `user_root_t` send a message to your driver, so root cannot even open the device.

### Check: the console cannot stop the driver

This is the line you took out. In **the QNX terminal**:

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

> **Note:** The console is held to the policy like everything else. It can do what it did while the learner watched, and little more. A command with a pipe now fails with `can't create pipe`, because you used no pipe at the console during the learning session. When something you need is refused on a machine with a learned policy, the learning session was too short.

---

## What you built
Duration: 3:00

You wrote a driver for a chip, tested it against a device that was never on your desk, and took it from root down to a policy type that may hold one name, eight I/O ports and one interrupt.

### What you learned

- A QNX driver is an ordinary program. It takes a name in the pathname space and answers messages.
- With the character driver kit, your code is `tto()` for output, `tti()` for input, and the chip between them. The kit does `open()`, `read()`, `write()` and `stty`.
- An interrupt can arrive as a pulse in a normal thread, and after `InterruptUnmask()` the chip has to be served once more.
- A test that floods the driver finds what a test by hand does not.
- A driver needs four abilities, not root, and a security policy can hold it to exactly those.
- The policy learner writes down what it saw. You read it, trim it, and test what the enforced machine refuses.

### What this driver leaves out

It is a first driver. A serial driver for a product also needs these:

- The modem control lines and break: the `TTO_CTRL` and `TTO_LINESTATUS` actions of `tto()`.
- Flow control. The kit keeps the state, and the driver has to hold back its sending when the kit says the other side asked for a pause.
- More than one port in one driver, and power management.

### Clean up

Stop the machine with **Ctrl-a**, then **x**. `mkqnximage --wipe`, run in the `vm` folder, removes the image.

### Where to go next

- [Developing a char driver](https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.ddk/topic/char/driver_Char.html), the kit's own guide, with a stub driver and a driver for the Raspberry Pi 4's mini UART.
- [The io-char library reference](https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.ddk/topic/char/lib_ref.html): every `ttc()` command and `TTYDEV` field.
- [Security policies](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/security_policies.html) in the QNX 8.0 documentation, and its [tutorial that builds a system with a security policy](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/tutorial.html).
