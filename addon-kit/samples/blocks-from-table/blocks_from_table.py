# SPDX-FileCopyrightText: 2026 The SPARK3D contributors
# SPDX-License-Identifier: MIT

# A sample add-on for SPARK3D. Put a copy of addon-kit/python/spark3d_addon.py beside it, and then choose the folder in
# SPARK3D, Addons > Add-On Manager > Add > From a Folder.
import csv

from spark3d_addon import Addon, Error


class BlocksFromTable(Addon):
    def run(self, command, values):
        file = self.call("ui.choose_file", kind="open", title="Blocks from Table", filter="Tables (*.csv)")["file"]
        if not file:
            return
        with open(file, newline="", encoding="utf-8-sig") as table:
            blocks = [line for line in csv.reader(table, delimiter=";") if line]
        x = 0.0
        for number, block in enumerate(blocks, start=1):
            try:
                name, length, width, height = block[0], *(float(size) for size in block[1:4])
            except ValueError:
                raise Error(f"Line {number} of the table has no name and three sizes.") from None
            self.call("model.add_feature", type="Box", name=name, dx=length, dy=width, dz=height, origin=[x, 0, 0])
            x += length + values["gap"]


BlocksFromTable().main()
