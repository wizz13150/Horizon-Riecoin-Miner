# Debian Riecoin component notices

This Debian package contains no Qt GUI, Python distribution, Windows DLLs or other coins. Some inherited license texts are retained conservatively; their presence does not mean those libraries are shipped here.

- GapMiner-derived code and CGBN: see `GapMiner-LICENSE`, `CGBN-LICENSE` and the source notices.
- NVIDIA CUDA static runtime: see `NVIDIA-CUDA-EULA.txt`. The NVIDIA driver and toolkit are not redistributed in this archive.
- rich, the terminal dashboard library carried in `cli/riecoin-gpu/vendor`: see `rich-LICENSE.txt` (MIT).
- Boost.JSON is statically linked: see `BOOST-LICENSE-1.0.txt`; corresponding Boost source is available from Debian's boost1.81 source package and the Boost project.
- GMP and OpenSSL are dynamically linked system dependencies; their notices are retained under `gmp/` and `msys2/openssl/`.
- Python and Rich are installed as Debian system packages, not embedded. Debian provides their copyright/license notices under `/usr/share/doc/`.
- The official rieMiner help/option reference is accompanied by its MIT notice in `../docs/RIEMINER-REFERENCE-LICENSE.txt`.

Included source and build instructions cover this miner, not a complete source distribution of every external library. Preserve applicable notices when redistributing. Public publication remains subject to the project's separate redistribution review; a successful technical test is not a legal certification.
