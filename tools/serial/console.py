#!/usr/bin/env python3
"""The far end of the serial console, for tests against picocalc-sim's --uart0-tcp.

  console.py capture PORT FILE          saves every byte the console sends until the simulator quits
  console.py screen FILE [COLS ROWS]    prints what a terminal of that size (default 80 by 45) shows
                                       after receiving FILE, with the rows that scrolled off its
                                       top, or were cleared, first
"""
import socket
import sys
import time


def capture(port, path):
    deadline = time.time() + 30
    while True:
        try:
            sock = socket.create_connection(("127.0.0.1", port), timeout=1)
            break
        except OSError:
            if time.time() > deadline:
                sys.exit("nothing is listening on port %d" % port)
            time.sleep(0.02)
    sock.settimeout(None)
    with open(path, "wb") as out:
        while True:
            data = sock.recv(4096)
            if not data:
                break
            out.write(data)
            out.flush()


class Terminal:
    """The few control sequences the console sends, handled as xterm and the like handle them."""

    def __init__(self, cols, rows):
        self.cols, self.rows = cols, rows
        self.screen = [[" "] * cols for _ in range(rows)]
        self.gone = []
        self.col = self.row = 0
        # set by a character in the last column: the next one goes to the start of the next row
        self.wrap = False

    def text(self, row):
        return "".join(row).rstrip()

    def line_feed(self):
        if self.row < self.rows - 1:
            self.row += 1
            return
        self.gone.append(self.text(self.screen.pop(0)))
        self.screen.append([" "] * self.cols)

    def control(self, final, args):
        numbers = [int(a) if a.isdigit() else 0 for a in args.split(";")]
        n = numbers[0] or 1
        self.wrap = False
        if final == "A":
            self.row = max(0, self.row - n)
        elif final == "B":
            self.row = min(self.rows - 1, self.row + n)
        elif final == "C":
            self.col = min(self.cols - 1, self.col + n)
        elif final == "D":
            self.col = max(0, self.col - n)
        elif final == "G":
            self.col = min(self.cols - 1, n - 1)
        elif final == "H":
            self.row = min(self.rows - 1, n - 1)
            self.col = min(self.cols - 1, (numbers[1] if len(numbers) > 1 and numbers[1] else 1) - 1)
        elif final == "J":
            if numbers[0] == 2:
                self.gone += [self.text(r) for r in self.screen]
                self.screen = [[" "] * self.cols for _ in range(self.rows)]
            else:
                self.control("K", "")
                for r in range(self.row + 1, self.rows):
                    self.screen[r] = [" "] * self.cols
        elif final == "K":
            for c in range(self.col, self.cols):
                self.screen[self.row][c] = " "
        elif final not in "mhl":
            sys.exit("the console sent a sequence this terminal does not know: ESC [ %s %s" % (args, final))

    def feed(self, data):
        i = 0
        while i < len(data):
            c = data[i]
            i += 1
            if c == 0x1b and i < len(data) and data[i] == ord("["):
                j = i + 1
                while j < len(data) and not 0x40 <= data[j] <= 0x7e:
                    j += 1
                if j >= len(data):
                    break
                self.control(chr(data[j]), data[i + 1:j].decode("ascii").lstrip("?"))
                i = j + 1
            elif c == 0x0d:
                self.col, self.wrap = 0, False
            elif c == 0x0a:
                self.wrap = False
                self.line_feed()
            elif c == 0x08:
                self.col, self.wrap = max(0, self.col - 1), False
            elif 0x20 <= c < 0x7f:
                if self.wrap:
                    self.col, self.wrap = 0, False
                    self.line_feed()
                self.screen[self.row][self.col] = chr(c)
                if self.col == self.cols - 1:
                    self.wrap = True
                else:
                    self.col += 1
            elif c not in (0x11, 0x13):
                sys.exit("the console sent byte 0x%02x, which is neither text nor a control this terminal knows" % c)

    def lines(self):
        return self.gone + [self.text(r) for r in self.screen]


def main():
    if len(sys.argv) >= 4 and sys.argv[1] == "capture":
        capture(int(sys.argv[2]), sys.argv[3])
    elif len(sys.argv) in (3, 5) and sys.argv[1] == "screen":
        cols, rows = (int(sys.argv[3]), int(sys.argv[4])) if len(sys.argv) == 5 else (80, 45)
        term = Terminal(cols, rows)
        with open(sys.argv[2], "rb") as f:
            term.feed(f.read())
        lines = term.lines()
        while lines and not lines[-1]:
            lines.pop()
        print("\n".join(lines))
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
