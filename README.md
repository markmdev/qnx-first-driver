# Your first QNX 8.0 driver: no board, no root

A codelab. You build a serial port driver for QNX 8.0 with QNX's character driver kit (`io-char`) and test it in QEMU,
with your Linux host as the device on the other end of the wire. A flood of 50,000 lines of text shows the driver's
one bug, and you fix it. Then you run the driver as an ordinary user under a security policy. You need no board.

**Read it:** [markdown/first-qnx-driver-no-board/first-qnx-driver-no-board.md](markdown/first-qnx-driver-no-board/first-qnx-driver-no-board.md)

It is written in the format of [QNX's codelabs](https://qnx.github.io/codelabs/), and the repo is laid out like
[qnx/codelabs](https://github.com/qnx/codelabs).

| Path | What it is |
|---|---|
| `markdown/first-qnx-driver-no-board/` | the codelab's source |
| `docs/first-qnx-driver-no-board/` | the same, built with [QNX's `claat`](https://github.com/qnx/tools) |
| `steps/` | the driver as it stands after each page: `2-appear.c`, `3-send.c`, `4-receive.c` (with the bug) and `4-receive-fixed.c` |
| `run-bench` | starts the QNX machine in QEMU, with the spare serial port |
| `ssh.conf` | how `ssh` and `scp` reach that machine |
| `walk/walk.py` | walks the codelab: types every command of the page and checks every output it shows |

## Every command on the page was run

`walk/walk.py` reads the codelab's source, opens three terminals as the page tells a reader to, types each command
into the terminal the page names, and holds what comes back against the output the page shows. It also checks that
every piece of C on the page is in the step's file, word for word.

On a computer set up as the page's "Set up" says, from a fresh clone:

```bash
source ~/qnx800/qnxsdp-env.sh
python3 walk/walk.py
```

It builds the three QNX images of the codelab, boots each one, and takes about three minutes.

## Build the page

```bash
claat export -f html -o docs ./markdown/first-qnx-driver-no-board/first-qnx-driver-no-board.md
```

## Licence

Apache 2.0. See [LICENSE](LICENSE).
