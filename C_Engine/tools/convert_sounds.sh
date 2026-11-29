#!/bin/sh
# The game plays PCM WAV files. This writes .wav copies of a content folder's
# MP3 (footsteps) and compressed WAV files into OUT (needs ffmpeg).
#   convert_sounds.sh CONTENT OUT      (OUT may be CONTENT's sounds folder)
set -e
in="$1/sounds"; out="$2"
mkdir -p "$out"
for f in "$in"/*.mp3 "$in"/*.wav; do
    [ -f "$f" ] || continue
    name=$(basename "$f"); wav="$out/${name%.*}.wav"
    case "$f" in
        *.wav)  # 1 = PCM: copy as it is
            if [ "$(od -An -tu2 -j20 -N2 "$f" | tr -d ' ')" = 1 ]; then
                [ "$f" -ef "$wav" ] || cp "$f" "$wav"; continue
            fi ;;
    esac
    tmp="$wav.tmp.wav"
    ffmpeg -v error -y -i "$f" -ac 1 -ar 22050 -acodec pcm_s16le "$tmp" && mv "$tmp" "$wav"
done
