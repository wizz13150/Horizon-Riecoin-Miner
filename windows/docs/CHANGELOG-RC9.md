# Horizon RC9 Windows · Candidat A21bk

Le moteur build-r256a21bk active ASTRA_C8_J=1 et conserve le double tampon A21b pour les huit bandes de 8 à 16 G. J remplace le préfixe du crible pour les fronts complets compatibles. Le lanceur redirige ASTRA_A15_DIR vers les bandes distribuées et retire ASTRA_R345_OVERLAP. La production n’active ni la mesure détaillée de J ni les noyaux expérimentaux C11 et C12.

La surcouche source/riecoin-gpu-a21bk s’applique à une copie de r256-occ. Un seul fichier de la surcouche A21bj change. Dans NativeEagerQ0Frontier.cuh, la capacité R101 passe de 32 768 à 262 144 fenêtres par étage. Le montage reprend le moteur local dont le SHA-256 est vérifié. Il actualise les références du lanceur, du source de l’interface et de l’interface PE non signée. Une interface signée impose une nouvelle construction. L’empreinte du binaire ne suffit pas à démontrer une compilation reproductible de la surcouche.

[M Claude, 13 décembre 2026] Le rejeu A21bk de 300 s a traité 4,995 milliards de positions/s sans débordement. [C] À raison de 140 paquets/s constants, 262 144 entrées représentent 1 872,46 s pour un seul étage. La borne existe toujours. L’endurance, le démarrage et l’arrêt via l’interface, le repli sur petite carte, les parts et les blocs par jour du paquet Windows restent à qualifier. Voir QUALIFICATION.json.


## Network range (2026-12-13, afternoon)

The GPU engine now starts at every size from the consensus minimum (600 bits on mainnet) up to 1276 bits. Before this change it refused sizes below 1024 bits.

- Dense floor lowered from 1024 to 288 bits (`ASTRA_CLAUDE_DENSE_MIN_BITS=288`).
- New exact-width test kernels claude20 to claude34. Each size now uses the smallest width that fits, instead of the 36/38/40-word kernels.
- Linux engine SHA-256: `240c001e409e28e88c4c4b15dae6720486c0c23be971a4bb7f2173ee89d59f03`.

Measured on the RTX 3090 (locked 1500/5001), offline replays of 2^35 positions. Every reported share was re-verified on the CPU.

| Size | Primorial | Positions/s | Shares | Re-verified |
|---|---|---|---|---|
| 600 bits | P49 | 6.88 G | 98 | 98/98 |
| 700 bits | P62 | 7.15 G | 78 | 78/78 |
| 800 bits | P73 | 7.23 G | 54 | 54/54 |
| 900 bits | P85 | 6.07 G | 40 | 40/40 |
| 1000 bits | P96 | 5.66 G | 23 | 23/23 |
| 1100 bits | P107 | 4.46 G | 20 | 20/20 |
| 1132 bits | P110 | 4.76 G | 15 | 15/15 (counters identical to the reference) |

A longer offline run at 600 bits (2^42 positions, 454 s) found 21 complete prime septuplets, all re-verified, against 19.8 predicted.

Not yet covered:
- Sizes above 1276 bits. The 40-word number storage is fixed, and a wide-storage variant is in progress.
- Per-size tuning. Below 900 bits the sieve, not the test, is the limit.
