// Boot-Animation: spielt beim Start ein MJPEG-AVI (480x800, Inhalt quer
// vorgedreht) aus der "video"-Partition direkt aufs Panel — VOR dem Start
// von LVGL, danach gehoert der Bildschirm der Oberflaeche.
//
// Video einspielen (einmalig, unabhaengig vom App-Flashen):
//   parttool.py -p /dev/ttyACM0 write_partition --partition-name=video --input boot.avi
// Ohne (gueltiges) Video kehrt die Funktion sofort zurueck.
#pragma once

void boot_video_abspielen(void);
