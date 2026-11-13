# PS Play Native GL v9.33

## Gallery
- Video thumbnails: when no picture comes from 10% into a video, PS Play now tries again from the start, and it
  reads the last pictures still held by the decoder (short clips and PS5 webm captures had no thumbnail).
- When a thumbnail still fails, the log says which step failed (tag "gallery").

## Web panel
- Settings: the list is ready even if the Settings page was never opened on the PS5.
- Settings and Library ask the PS5 again after 0.3 s while it is still preparing the data (were 2 s and 1.2 s).
