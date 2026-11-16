# Your first QNX 8.0 driver with no board

A codelab. You write a serial port driver for QNX 8.0 with QNX's character driver kit (`io-char`), test it in QEMU
with your Linux host as the device on the other end of the wire, and then run it as an ordinary user under a security
policy. You need no board.

**Read it:** [markdown/first-qnx-driver-no-board/first-qnx-driver-no-board.md](markdown/first-qnx-driver-no-board/first-qnx-driver-no-board.md)

It is written in the format of [QNX's codelabs](https://qnx.github.io/codelabs/), and the repo is laid out like
[qnx/codelabs](https://github.com/qnx/codelabs).

| Path | What it is |
|---|---|
| `markdown/first-qnx-driver-no-board/` | the codelab's source |
| `docs/first-qnx-driver-no-board/` | the same, built with [QNX's `claat`](https://github.com/qnx/tools) |
| `steps/` | the driver as it stands after steps 2, 3 and 4 |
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
