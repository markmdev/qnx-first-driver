/* devc-sensor, step 2: a driver that does nothing yet, except exist.
 *
 * QNX's character driver kit (io-char) answers the programs: open, read, write, stty. This file only tells the
 * kit that there is one device and what to call it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/io-char.h>

enum { PRIORITY = 24 };             /* the priority of the kit's own thread */

TTYCTRL ttyctrl;                    /* one for the whole driver; the kit's macros use this name */
static TTYDEV tty;                  /* one for each device */

/* The kit calls this when a program wrote, or changed the line settings with stty. Nothing to do yet. */
int tto(TTYDEV *dev, int action, int arg) {
    (void)dev, (void)action, (void)arg;
    return 0;
}

static unsigned char *buffer(TTYBUF *b, unsigned size) {
    b->size = size;
    return b->head = b->tail = b->buff = malloc(size);
}

int main(int argc, char **argv) {
    TTYINIT init = { .baud = 9600, .isize = 2048, .osize = 2048, .csize = 256, .name = "/dev/sersensor" };
    int opt;

    /* The kit fills in a raw line's settings, then reads the options every serial driver takes, such as -b. */
    ttc(TTC_INIT_RAW, &init, 0);
    while ((opt = getopt(argc, argv, IO_CHAR_SERIAL_OPTIONS)) != -1) ttc(TTC_SET_OPTION, &init, opt);

    /* The kit sets up its message handling. */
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
    tty.flags = EDIT_INSERT;
    tty.c_cflag = init.c_cflag & ~(IHFLOW | OHFLOW);   /* this driver has no flow control */
    tty.c_iflag = init.c_iflag;
    tty.c_lflag = init.c_lflag;
    tty.c_oflag = init.c_oflag;
    if (ttc(TTC_INIT_CC, &tty, 0) == -1
        || ttc(TTC_INIT_TTYNAME, &tty, SET_NAME_NUMBER(1) | NUMBER_DEV_FROM_USER) == -1
        || ttc(TTC_INIT_ATTACH, &tty, 0) == -1) {
        perror("devc-sensor: can't take /dev/sersensor1");
        return EXIT_FAILURE;
    }

    /* The kit takes over this thread, and the program goes on running in the background. */
    ttc(TTC_INIT_START, &ttyctrl, 0);
    return 0;
}
