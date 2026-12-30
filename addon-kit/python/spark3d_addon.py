# SPDX-FileCopyrightText: 2026 The SPARK3D contributors
# SPDX-License-Identifier: MIT

"""What an add-on for SPARK3D needs in Python. Put a copy beside your own file. It needs nothing but Python 3.8.

    from spark3d_addon import Addon

    class Plates(Addon):
        def run(self, command, values):
            self.call("model.add_feature", type="Box", dx=60, dy=40, dz=values["thick"])

    Plates().main()

The add-on is a program of its own. SPARK3D starts it, and talks to it through its standard input and output. What you
print goes elsewhere, so it does no harm. SPARK3D shows the last line of it when the program crashes.
"""

import collections
import json
import sys


class Error(Exception):
    """Why something did not work, in words for the person who uses the add-on"""


class _Over(BaseException):
    """SPARK3D wants the program to end."""


class Addon:
    def __init__(self):
        self._input = sys.stdin.buffer
        self._output = sys.stdout.buffer
        sys.stdout = sys.stderr  # So that print() does not get between the messages
        self._waiting = collections.deque()
        self._last_id = 0

    # All that run and pressed change is one undo step. An exception shows its text, and the model stays as it was.

    def run(self, command, values):
        """Runs a command of addon.json. `values` has the answers to its fields."""

    def pressed(self, panel, button, values):
        """A button in a panel of the add-on. `values` has what the person entered in the panel."""

    def changed(self, what):
        """The document or the selection is another one now: `what` is "document" or "selection"."""

    def call(self, function, **arguments):
        """Calls a function of SPARK3D and returns the answer. Raises Error when it does not work."""
        self._last_id += 1
        self._send({"jsonrpc": "2.0", "id": self._last_id, "method": function, "params": arguments})
        while True:
            message = self._read()
            if "method" in message:
                self._waiting.append(message)  # Such as a change, which main takes later
            elif message.get("id") == self._last_id:
                if "error" in message:
                    raise Error(message["error"]["message"])
                return message.get("result")

    def main(self):
        """Does what SPARK3D wants until it wants no more."""
        try:
            while True:
                message = self._waiting.popleft() if self._waiting else self._read()
                answer = {"jsonrpc": "2.0", "id": message.get("id")}
                try:
                    self._do(message["method"], message.get("params", {}))
                    answer["result"] = {}
                except Exception as problem:  # Everything else ends the program.
                    print(repr(problem), file=sys.stderr, flush=True)
                    answer["error"] = {"code": -32000, "message": str(problem) or repr(problem)}
                if "id" in message:
                    self._send(answer)
        except _Over:
            pass

    def _do(self, method, params):
        if method == "run":
            self.run(params["command"], params["values"])
        elif method == "press":
            self.pressed(params["panel"], params["button"], params["values"])
        elif method == "changed":
            self.changed(params["what"])

    def _send(self, message):
        self._output.write(json.dumps(message).encode() + b"\n")
        self._output.flush()

    def _read(self):
        line = self._input.readline()
        if not line:
            raise _Over
        return json.loads(line)
