#!/bin/bash
# IBM Plex Sans faces for Character Reader's screens, at the pixel sizes of its
# approved mockups (size = px * 72 / 150). Each source is subset to Latin
# first, so fontconvert.py does not pull in Plex's Cyrillic and Greek glyphs.

set -e

cd "$(dirname "$0")"

SOURCE=../builtinFonts/source/IBMPlexSans
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

LATIN="U+0020-007E,U+00A0-017F,U+2010-2027,U+2212"
# fontconvert.py takes line metrics from "|", so the numeric subset keeps it.
NUMERIC="U+0020,U+002B,U+002D,U+002F,U+0030-0039,U+007C,U+2212"

subset() {
  python -m fontTools.subset "$SOURCE/$1" --unicodes="$2" --layout-features='kern,liga,pnum' \
    --output-file="$WORK/$3"
}

subset IBMPlexSans-Regular.ttf "$LATIN" regular.ttf
subset IBMPlexSans-Bold.ttf "$LATIN" bold.ttf
subset IBMPlexSansCondensed-Bold.ttf "$LATIN" condensed-bold.ttf
subset IBMPlexSans-Bold.ttf "$NUMERIC" numeric-bold.ttf

convert() {
  python fontconvert.py "$1" "$2" "$WORK/$3" --2bit --compress --zopfli > "../builtinFonts/$1.h"
  echo "Generated ../builtinFonts/$1.h"
}

# Small-caps labels: 14 px.
convert plexcond_7_bold 7 condensed-bold.ttf
# Rows and body text: 18 and 20 px.
convert plexsans_9_regular 9 regular.ttf
convert plexsans_9_bold 9 bold.ttf
convert plexsans_10_regular 10 regular.ttf
convert plexsans_10_bold 10 bold.ttf
# Values: 24 and 30 px.
convert plexsans_12_bold 12 bold.ttf
convert plexsans_14_bold 14 bold.ttf
# Large numbers: 46 px.
convert plexnum_22_bold 22 numeric-bold.ttf
