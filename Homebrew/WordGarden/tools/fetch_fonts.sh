#!/bin/sh
set -e
cd "$(dirname "$0")/../third_party/fonts"
base=https://github.com/google/fonts/raw/main/ofl
curl -sfL -o NotoSansArabic.ttf "$base/notosansarabic/NotoSansArabic%5Bwdth,wght%5D.ttf"
curl -sfL -o NotoSansKR.ttf "$base/notosanskr/NotoSansKR%5Bwght%5D.ttf"
curl -sfL -o NotoSansSC.ttf "$base/notosanssc/NotoSansSC%5Bwght%5D.ttf"
curl -sfL -o OFL-google-fonts.txt "$base/notosansarabic/OFL.txt"
echo "fonts ok"
