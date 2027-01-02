# What is in ccx.exe

`ccx.exe` is CalculiX CrunchiX 2.24, a solver for stress, heat, vibration and buckling, built for
Windows by the Spark Designer project. It is under the GNU General Public License, version 2, without any
warranty. Spark Designer starts it as a program of its own.

It is one file. These parts are inside:

| Part | Copyright | License | Text in `licenses` |
| --- | --- | --- | --- |
| CalculiX CrunchiX 2.24, unchanged | 1998-2026 Guido Dhondt | GPL-2.0-only | `GPL-2.0.txt` |
| arpack-ng 3.9.1, unchanged | 1996-2008 Rice University, 2001-2011 Scilab Enterprises and others | BSD-3-Clause | `ARPACK-NG.txt` |
| Reference LAPACK and BLAS 3.12.1, unchanged | 1992-2023 The University of Tennessee and others | BSD-3-Clause | `LAPACK-3.12.1.txt` |
| SPOOLES 2.2, with `i2ohash.c` in place of its file `I2Ohash/src/util.c` | None | Public domain | `SPOOLES.html` |
| `i2ohash.c` | The Spark Designer contributors | GPL-2.0-or-later | `GPL-2.0.txt` |
| Runtime libraries of GCC 13.2 (libgcc, libgfortran, libgomp) | Free Software Foundation, Inc. | GPL-3.0-or-later with the GCC Runtime Library Exception | `GCC-RUNTIME.txt`, `GPL-3.0.txt` |
| libquadmath of GCC 13.2 | Free Software Foundation, Inc. and others | LGPL-2.1-or-later and permissive licenses | `GCC-RUNTIME.txt`, `LGPL-2.1.txt` |
| Runtime and winpthreads of MinGW-w64 11.0.1 | The MinGW-w64 project and others | Permissive licenses and public domain | `MINGW-W64-RUNTIME.txt` |

The MinGW-w64 project lists the Cephes math functions of Stephen L. Moshier, whose license is not
clear. `ccx.exe` does not contain them. The build stops if one gets in.

## Source code

Every release of Spark Designer that has this program also has its source code, in the file
`Spark-Designer-<version>-calculix-source.tar`. `scripts/build_calculix.py` in the source code of Spark Designer
builds the program from it.
