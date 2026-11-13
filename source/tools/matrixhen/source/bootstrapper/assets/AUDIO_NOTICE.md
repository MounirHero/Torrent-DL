# MATRIX HEN startup voice

`matrixhen_start.pcm` is an original synthetic voice sting created for
MATRIX HEN. It contains no sampled game or console audio.

The dry speech was synthesized from the text “MATRIX HEN START!”, then
filtered, compressed and normalized with FFmpeg into headerless signed 16-bit
little-endian stereo PCM at 48 kHz. It is embedded into the bootstrapper at
build time and is never loaded from an external path on the console.
