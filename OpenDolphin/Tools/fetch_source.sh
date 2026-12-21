#!/bin/zsh
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
H=${0:A:h:h}
REV=32a2b828e20612807531592002da4e7296fd2207
URL=https://github.com/dolphin-emu/dolphin.git
SRC=$H/Vendor/dolphin; FROM=""; DEST=""; REAPPLY=0
while (( $# )); do
  case $1 in
    --from) FROM=${2:A}; shift;; --dest) DEST=${2:A}; shift;; --reapply) REAPPLY=1;;
    *) echo "unknown option $1"; exit 2;;
  esac; shift
done

series() { for p in $H/Patches/[0-9][0-9]-*.diff; do print -r -- "${p:t} $(shasum -a 256 $p | cut -d' ' -f1)"; done }
apply_series() {
  for p in $H/Patches/[0-9][0-9]-*.diff; do git -C $1 apply --whitespace=nowarn $p; done
  series > $1/.nw-patch-series
}

if [[ -d $SRC/Source/Core ]]; then
  if (( REAPPLY )); then
    [[ $(git -C $SRC rev-parse HEAD) == $REV ]] || { echo "$SRC is not at $REV"; exit 1; }
    git -C $SRC reset -q --hard $REV
    git -C $SRC clean -q -fd
    rm -f $SRC/.nw-patch-series
    apply_series $SRC
    echo "Dolphin $REV + $(series | wc -l | tr -d ' ') patches re-applied in $SRC"
    exit 0
  fi
  echo "already present: $SRC"; exit 0
fi

TARGET=$SRC
if [[ -n $DEST ]]; then
  [[ -e $DEST ]] && { echo "$DEST already exists"; exit 1; }
  TARGET=$DEST
fi
mkdir -p $H/Vendor ${TARGET:h}
if [[ -n $FROM ]]; then
  git -C $FROM cat-file -e $REV^{commit} || { echo "$FROM does not contain $REV"; exit 1; }
  git clone -q --no-checkout $FROM $TARGET
  git -C $TARGET remote set-url origin $URL
else
  git clone --filter=blob:none $URL $TARGET
fi
git -C $TARGET checkout -q $REV
while read -r sub sha; do
  if [[ -n $FROM ]]; then
    [[ -e $FROM/$sub/.git ]] || { echo "skipped $sub (not checked out in $FROM)"; continue; }
    git -C $TARGET submodule init -- $sub >/dev/null
    name=$(git -C $TARGET config -f .gitmodules --get-regexp '^submodule\..*\.path$' |
           awk -v p=$sub '$2 == p { sub(/^submodule\./, "", $1); sub(/\.path$/, "", $1); print $1 }')
    git -C $TARGET config submodule.$name.url $FROM/$sub
  fi
  git -C $TARGET ${FROM:+-c} ${FROM:+protocol.file.allow=always} submodule update --init -- $sub
  git -C $TARGET/$sub checkout -q $sha
done < $H/Patches/submodules-32a2b828.txt
apply_series $TARGET
[[ $TARGET == $SRC ]] || ln -s $TARGET $SRC
echo "Dolphin $REV + $(series | wc -l | tr -d ' ') patches in $TARGET"
