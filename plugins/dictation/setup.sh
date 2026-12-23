#!/usr/bin/env bash
# Puts whisper.cpp (Arch/CachyOS packages, unpacked, not installed: no sudo) and its model into a folder of their own.
set -euo pipefail
dir="${PI_DICTATION_DIR:-$HOME/.local/share/pi-dictation}"
model=ggml-large-v3-turbo-q5_0.bin
sum=394221709cd5ad1f40c46e6031ca61bce88931e6e088c188294c6d5a55ffa7e2
command -v ffmpeg >/dev/null || { echo "ffmpeg is missing" >&2; exit 1; }
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$dir"/{bin,lib,models}
cd "$work"
for url in $(pacman -Sddp whisper-cpp ggml ggml-vulkan); do
	file="$(basename "$url")"
	if [[ "$url" == file://* ]]; then cp "${url#file://}" . && cp "${url#file://}.sig" .; else curl -fLO "$url" && curl -fLO "$url.sig"; fi
	pacman-key --verify "$file.sig" "$file"
	tar --zstd -xf "$file" usr
done
cp usr/bin/whisper-cli usr/lib/ggml/*.so "$dir/bin/" # the engine looks for its backends beside itself
cp -a usr/lib/libggml*.so* usr/lib/libwhisper.so* "$dir/lib/"
if ! echo "$sum  $dir/models/$model" | sha256sum -c --status 2>/dev/null; then
	curl -fL -o "$dir/models/$model.part" "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/$model"
	echo "$sum  $dir/models/$model.part" | sha256sum -c
	mv "$dir/models/$model.part" "$dir/models/$model"
fi
echo "ready in $dir"
