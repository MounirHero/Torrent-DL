# PS Play Native GL v9.19

## Browser
- Fixed "Unable to initialise the font system": a settings file gave the fonts without their folder, so they
  were never found. Also fixed "unable to process command line" from the previous test version.

## Smoother streaming
- Videos up to 720p are decoded with 4 threads instead of 2: about 4 frames in 10 were thrown away on the
  test stream.
