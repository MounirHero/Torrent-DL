# PS Play Native GL v8.61

## Subtitles from the audio (Whisper)
Videos without subtitles can now get them, generated on the console from what is said.
1. Copy a Whisper model into /data/ps_play/whisper (ggml-base.bin is a good choice: about 140 MB).
2. Turn on Settings > Video & subs > Subtitles from audio (Whisper).
3. Play a video: after a few seconds the subtitles appear, in the usual style - the subtitle delay and
   the automatic translation work on them too.
PS Play works ahead of the picture and keeps about two minutes ready; if you jump elsewhere it starts
again from there. It works with your files and with network folders; not with live TV.
