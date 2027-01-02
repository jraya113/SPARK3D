KiCad in Spark Designer
================

Spark Designer comes with the finished programs of KiCad 10.0.9 and its libraries, as the KiCad project publishes them. They
are in the folder toolchains/kicad and run as programs of their own. The files are unchanged. The version for Windows
leaves out Microsoft's runtime libraries, because the setup of Spark Designer gets them from Microsoft. Without its own copy,
the Python package numpy does not work there, so add-ons of KiCad that need numpy do not run.

KiCad is made by the KiCad Developers and its contributors: https://www.kicad.org. Spark Designer is not part of the KiCad
project. Report faults of Spark Designer to Spark Designer, also when they show up while you work with KiCad.

Licenses
--------

- KiCad: GNU General Public License, version 3 or later. Its text is in the file LICENSE of Spark Designer. The parts of
  KiCad with other licenses are listed in parts-of-kicad.txt.
- The libraries of symbols, footprints, 3D models and templates, by the KiCad Libraries contributors
  (https://www.kicad.org/libraries/license): Creative Commons Attribution-ShareAlike 4.0, whose text is in
  CC-BY-SA-4.0.txt, with this exception:

      To the extent that the creation of electronic designs that use 'Licensed Material' can be considered to be
      'Adapted Material', then the copyright holder waives article 3 of the license with respect to these designs and
      any generated files which use data provided as part of the 'Licensed Material'.

  So you may use them in your own designs without any conditions. Whoever passes on the libraries themselves has to do
  it under the same license.
- The demo projects: Creative Commons Attribution-ShareAlike 4.0.

Libraries of other makers
-------------------------

SPARK3D adds two more libraries to KiCad. They are in the folder toolchains/kicad-libraries, with their symbols,
footprints and 3D models:

- SparkFun KiCad Libraries 10.0.0, by SparkFun Electronics
  (https://github.com/sparkfun/SparkFun-KiCad-Libraries): Creative Commons Attribution 4.0, whose text is in
  CC-BY-4.0.txt. The files are unchanged.
- Espressif KiCad Libraries 4.0.0, by Espressif Systems (https://github.com/espressif/kicad-libraries): Creative Commons
  Attribution-ShareAlike 4.0, with the same exception for designs as above. Changed by the SPARK3D project: the footprints
  look for their 3D models in the folder of SPARK3D.

Neither SparkFun nor Espressif is part of the SPARK3D project or recommends it.

Source code
-----------

The source code of KiCad 10.0.9, and the scripts that its finished programs are built with, are in the file
Spark Designer-<version>-kicad-source.tar beside every download of Spark Designer. The KiCad project offers them too:

- KiCad: https://github.com/KiCad/kicad-source-mirror/tree/10.0.9
- Libraries: https://gitlab.com/kicad/libraries, tag 10.0.9
- Build for Windows: https://gitlab.com/kicad/packaging/kicad-win-builder
- Build for Linux: https://gitlab.com/kicad/packaging/kicad-appimage
