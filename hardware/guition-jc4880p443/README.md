# Guition JC4880P443: Herstellerquellen

Dieses Projekt verwendet das **Guition JC4880P443**, nicht ein ähnlich benanntes Waveshare-Board.

Die Herstellerunterlagen stammen vom Fileserver, den das User Manual nennt (Stand Juli 2026):

- Herstellerindex: <https://pan.jczn1688.com/api/browse?dir_id=5>, Ordner „HMI display“.
- Paketname: `JC4880P443C_I_W.zip`, darin `5-Schematic/`.
- Schaltplan: `JC4880P443_V1.0.pdf`, sieben Blätter.
- Steckerspezifikation: `spec.pdf`.

Die PDFs und Ausschnittbilder liegen nicht in diesem Repository. Für den Anschluss die [ausgewertete Pinbelegung](../../docs/NACHBAU.md) verwenden und die Ansicht der Stecker am eigenen Board prüfen.

Wichtige Verwechslung: **CN3** ist der I²C-Stecker, **JP1** die 2×13-Stiftleiste. Die Pinnummern am Stecker sind keine GPIO-Nummern.

## English

Target: Guition JC4880P443. Vendor source files are named above; document copies are not part of this repository. Refer to the [build guide](../../docs/NACHBAU.md) for the evaluated pin assignment, and verify orientation against your board and vendor documents.
