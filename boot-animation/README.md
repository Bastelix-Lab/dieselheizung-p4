# Boot-Animation

Optionale Startanimation für das Bedienteil. `boot.avi` ist ein fertiges MJPEG-AVI (480x800 hochkant, Inhalt um 90° vorgedreht, 24 fps), erzeugt aus dem Ausgangsvideo `quelle.mp4` und einem darübergelegten Ladebalken. Die Firmware spielt es beim Start aus der Partition `video` direkt auf das Panel, bevor die Oberfläche erscheint. Ohne gültiges Video startet das Gerät ohne Animation.

## Einspielen

Einmalig per USB. Die Partition `video` bleibt beim normalen Flashen der Firmware erhalten.

    parttool.py -p /dev/ttyACM0 write_partition --partition-name=video --input boot.avi

Die ESP-IDF-Umgebung muss dafür aktiv sein, siehe [Bauen, Flashen und Einrichten](../docs/BUILD.md).

## Neu erzeugen

Benötigt Python 3 und ffmpeg. Aufruf in diesem Ordner:

    python3 ladebalken.py bar_frames
    ffmpeg -y -i quelle.mp4 \
      -framerate 24 -i bar_frames/bar_%04d.png \
      -filter_complex "[0:v]fps=24,scale=854:480:flags=lanczos,crop=800:480[v];[v][1:v]overlay=shortest=1[o];[o]tpad=stop_mode=clone:stop_duration=1.8,fade=t=out:st=6.6:d=1.6,transpose=2,format=yuvj420p[out]" \
      -map "[out]" -c:v mjpeg -q:v 7 -an boot.avi

Ablauf und technische Hinweise:

- Das Video läuft komplett. Der Balken wird genau zum Videoende voll (`VOLL_BEI=150` in `ladebalken.py`).
- Das Schlussbild friert 1,8 s ein und blendet dabei ab 6,6 s über 1,6 s nach Schwarz aus.
- Die Firmware rendert die Oberfläche danach erst 300 ms im Dunkeln, damit der erste Bildaufbau nicht aufblitzt, und fährt dann die Hintergrundbeleuchtung in etwa 800 ms hoch.
- `transpose=2` dreht um 90° gegen den Uhrzeigersinn. Das ist am Gerät geprüft, mit `transpose=1` steht das Bild auf dem Kopf.
- Farben: Der JPEG-Decoder muss BGR liefern (`../firmware/main/boot_video.c`), sonst sind Rot und Blau vertauscht.

## Lizenz

Logo und Animation sind Projektmedien von Bastelix-Lab und stehen unter derselben nicht-kommerziellen Lizenz wie das Projekt, siehe [LICENSE-STATUS.md](../LICENSE-STATUS.md).
