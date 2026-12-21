7-Zip Extra 9.20 SFX module
============================

7zS.sfx is the installer SFX module from 7-Zip Extra 9.20. It is used by
scripts/package-windows.sh to build the Windows single-file self-extracting
executable: it extracts the bundled Windows package to a temporary directory,
runs ft-gui.exe, and removes the temporary files when the GUI exits.

Source: https://www.7-zip.org/a/7z920_extra.7z
7z920_extra.7z SHA-256: d65a1d1a050e4fd7912c18468954f64db824a1e1b621235a153d010beae14757
7zS.sfx SHA-256: 998f55c1b61be2c7e0c5f11673b03c36bd7bb941273fcf956caa1b746c08178f
License: GNU LGPL 2.1 or later; see LICENSE.txt
