# PS Play Native GL v9.78

- Windows (Wine tile): the Windows runtime now travels inside PS Play like its other assets, as wine-1.pak,
  wine-2.pak and wine-3.pak next to assets.pak (225 MB instead of 1 GB), and unpacks by itself after the start.
  The Windows desktop shows the progress the first time; later starts only check it.
