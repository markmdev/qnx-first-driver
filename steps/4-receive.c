/* devc-sensor, step 4: the driver receives, by interrupt.
 *
 * New in this step: the chip's interrupt, delivered to the driver as a pulse, and tti(), which hands each received
 * byte to the kit. The same interrupt also tells the driver when the chip has room for more to send.
 *
 *   devc-sensor [the kit's options, such as -b 9600] [port,irq]
 *
 * The port is in hex and the interrupt in decimal, as QNX's own serial drivers take them. The default is 2e8,5.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/io-char.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <hw/inout.h>

/* The 16550's registers, as offsets from its first port. */
enum { DATA = 0, INT_ENABLE = 1, INT_ID = 2, FIFO_CTRL = 2, LINE_CTRL = 3, MODEM_CTRL = 4, LINE_STATUS = 5,
       DIVISOR_LOW = 0, DIVISOR_HIGH = 1 };
enum { INT_RECEIVED = 0x01, INT_CAN_SEND = 0x02, INT_LINE = 0x04 };      /* what the chip may interrupt for */
enum { INT_NOTHING = 0x01 };                                             /* in INT_ID: the chip has nothing to say */
enum { LS_RECEIVED = 0x01, LS_OVERRUN = 0x02, LS_PARITY = 0x04, LS_FRAME = 0x08, LS_BREAK = 0x10, LS_CAN_SEND = 0x20 };
enum { MC_DTR = 0x01, MC_RTS = 0x02, MC_INTERRUPTS = 0x08 };
enum { LC_STOP2 = 0x04, LC_PARITY = 0x08, LC_EVEN = 0x10, LC_DIVISOR = 0x80 };
enum { FIFO = 16, CLOCK = 1843200, PRIORITY = 24 };

TTYCTRL ttyctrl;                    /* one for the whole driver; the kit's macros use this name */
static TTYDEV tty;                  /* one for each device */
static uintptr_t port;
static int irq, interrupt;             /* the interrupt's number, and what the kernel calls our hold on it */

static uint8_t reg(int r) { return in8(port + r); }
static void set(int r, uint8_t value) { out8(port + r, value); }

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

/* Moves what the kit has queued for sending into the chip, as much as the chip's buffer takes. */
static void send(void) {
    if (reg(LINE_STATUS) & LS_CAN_SEND) {
        dev_lock(&tty);
        for (int n = 0; n < FIFO && tty.obuf.cnt > 0; n++) set(DATA, tto_getchar(&tty));
        dev_unlock(&tty);
    }
    /* The chip says when it can take more only while there is more to give it. */
    uint8_t enabled = reg(INT_ENABLE);
    set(INT_ENABLE, tty.obuf.cnt > 0 ? enabled | INT_CAN_SEND : enabled & ~INT_CAN_SEND);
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

/* The chip's interrupt arrives here as a pulse, and is shut out until this lets it in again. The interrupt is seen
 * only when the chip's line rises. A byte that arrives while it is shut out raises the line unseen, and the line then
 * stays up: so the chip is served once more after the interrupt is let in. */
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

/* Asks for the right to use the chip's ports, sets the chip up and takes its interrupt. */
static int start_chip(void) {
    struct sigevent event;
    int me = message_connect(ttyctrl.dpp, MSG_FLAG_SIDE_CHANNEL);
    int pulse = pulse_attach(ttyctrl.dpp, MSG_FLAG_ALLOC_PULSE, 0, interrupted, NULL);
    if (me == -1 || pulse == -1) return -1;
    if (ThreadCtl(_NTO_TCTL_IO_LEVEL, (void *)(uintptr_t)(_NTO_IO_LEVEL_1 | _NTO_TCTL_IO_LEVEL_INHERIT)) == -1) return -1;
    set(INT_ENABLE, 0);
    line_settings();
    set(FIFO_CTRL, 0x07);                              /* the chip's buffers on, and emptied */
    set(MODEM_CTRL, MC_DTR | MC_RTS | MC_INTERRUPTS);  /* on a PC, the chip's interrupt line is wired through this bit */
    SIGEV_PULSE_INIT(&event, me, PRIORITY, pulse, 0);
    interrupt = InterruptAttachEvent(irq, &event, _NTO_INTR_FLAGS_TRK_MSK);
    if (interrupt == -1) return -1;
    set(INT_ENABLE, INT_RECEIVED | INT_LINE);
    return 0;
}

static unsigned char *buffer(TTYBUF *b, unsigned size) {
    b->size = size;
    return b->head = b->tail = b->buff = malloc(size);
}

int main(int argc, char **argv) {
    TTYINIT init = { .port = 0x2e8, .intr = 5, .baud = 9600, .isize = 2048, .osize = 2048, .csize = 256,
                     .clk = CLOCK, .div = 16, .name = "/dev/sersensor" };
    int opt;

    /* The kit fills in a raw line's settings, then reads the options every serial driver takes, such as -b. */
    ttc(TTC_INIT_RAW, &init, 0);
    while ((opt = getopt(argc, argv, IO_CHAR_SERIAL_OPTIONS)) != -1) ttc(TTC_SET_OPTION, &init, opt);
    if (optind < argc) {
        char *comma;
        init.port = strtoul(argv[optind], &comma, 16);
        if (*comma == ',') init.intr = strtoul(comma + 1, NULL, 10);
    }

    /* The kit starts its message handling. */
    ttyctrl.max_devs = 1;
    if (ttc(TTC_INIT_PROC, &ttyctrl, PRIORITY) == -1) { perror("devc-sensor: the driver kit didn't start"); return EXIT_FAILURE; }

    /* The device: its three buffers (in, out, and the line being edited), its name and its first settings. */
    if (!buffer(&tty.ibuf, init.isize) || !buffer(&tty.obuf, init.osize) || !buffer(&tty.cbuf, init.csize)) {
        perror("devc-sensor");
        return EXIT_FAILURE;
    }
    tty.highwater = init.isize - 32;
    strcpy(tty.name, init.name);
    tty.baud = init.baud;
    tty.flags = EDIT_INSERT | LOSES_TX_INTR;
    tty.c_cflag = init.c_cflag;
    tty.c_iflag = init.c_iflag;
    tty.c_lflag = init.c_lflag;
    tty.c_oflag = init.c_oflag;
    if (ttc(TTC_INIT_CC, &tty, 0) == -1
        || ttc(TTC_INIT_TTYNAME, &tty, SET_NAME_NUMBER(1) | NUMBER_DEV_FROM_USER) == -1) {
        perror("devc-sensor");
        return EXIT_FAILURE;
    }

    /* The chip: eight ports from the first one, mapped so that in8() and out8() reach them. */
    port = mmap_device_io(8, init.port);
    irq = init.intr;
    if (port == (uintptr_t)MAP_FAILED || start_chip() == -1) {
        fprintf(stderr, "devc-sensor: no access to port %lx or interrupt %d: %s\n", (unsigned long)init.port, irq, strerror(errno));
        return EXIT_FAILURE;
    }

    if (ttc(TTC_INIT_ATTACH, &tty, 0) == -1) { perror("devc-sensor: can't take /dev/sersensor1"); return EXIT_FAILURE; }

    /* The kit takes over this thread, and the program goes on running in the background. */
    ttc(TTC_INIT_START, &ttyctrl, 0);
    return 0;
}
