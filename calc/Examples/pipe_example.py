#!/usr/bin/env python3
# ------------------------------------------------------------
# File:         pipe_example.py
# Author:       Bryan Wilcutt
# Date Started: 2026-12-24
# Description:  Talks to parse through a pipe from Python, using
#               nothing outside the standard library.
# ------------------------------------------------------------
import subprocess
import sys

PROMPT = b"\x01< "    # parse sends this when it has finished talking


class Parse:
    """One running copy of parse, and the pipe to it."""

    # --------------------------------------------------------
    # Function:    __init__
    # Input:       path (str) - where parse lives
    # Output:      none
    # Description: Starts parse and swallows its greeting.
    # --------------------------------------------------------
    def __init__(self, path="./parse"):
        self.proc = subprocess.Popen(
            [path], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self._read_reply()

    # --------------------------------------------------------
    # Function:    _read_reply
    # Input:       none
    # Output:      str - everything parse said before its prompt
    # Description: Reads until the three prompt bytes turn up.
    # --------------------------------------------------------
    def _read_reply(self):
        reply = bytearray()
        while not reply.endswith(PROMPT):
            byte = self.proc.stdout.read(1)
            if not byte:
                raise RuntimeError("parse has left the building")
            reply += byte
        return reply[:-len(PROMPT)].decode("utf-8").strip()

    # --------------------------------------------------------
    # Function:    ask
    # Input:       command (str) - one command, no newline
    # Output:      str - the reply
    # Description: Sends one line and waits for its answer. A stray
    #              newline or an over-long line would be taken as
    #              two commands, and every later answer would then
    #              belong to the wrong question.
    # --------------------------------------------------------
    def ask(self, command):
        line = command.encode("utf-8") + b"\n"
        if b"\n" in line[:-1] or len(line) > 511:
            raise ValueError("send one line of at most 510 bytes")
        self.proc.stdin.write(line)
        self.proc.stdin.flush()    # or Python sits on it, smiling
        return self._read_reply()

    # --------------------------------------------------------
    # Function:    get_list
    # Input:       name (str) - matrix variable, without the $
    # Output:      list of float - every value, at full precision
    # Description: Uses dump and drops the two marker lines.
    # --------------------------------------------------------
    def get_list(self, name):
        lines = self.ask(f"dump ${name}").splitlines()
        if not lines or not lines[0].startswith("dump:begin"):
            raise ValueError("\n".join(lines))
        return [float(value) for value in lines[1:-1]]

    # --------------------------------------------------------
    # Function:    close
    # Input:       none
    # Output:      none
    # Description: Says goodbye and waits for parse to exit.
    # --------------------------------------------------------
    def close(self):
        self.proc.communicate(b"exit\n")


parse = Parse(sys.argv[1] if len(sys.argv) > 1 else "./parse")

# Try five flow speeds and let parse do the physics.
for speed in (0.5, 1.0, 1.5, 2.0, 2.5):
    parse.ask(f"darcy f=0.018 L=150 D=0.08 V={speed}")
    print(f"{speed} m/s loses {float(parse.ask('$darcy_hf')):.2f} m")

# A list comes back as ordinary Python numbers.
parse.ask("$v = linspace(0, 1, 4)")
print(parse.get_list("v"))

parse.close()
