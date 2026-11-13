# PS Play Native GL v8.95

## Fixed: crashes on the home
- PS Play could close by itself on the home (or right after opening it) while showing the big pictures of your PS5
  games. Those pictures are 4K: decoding one took about 100 MB of memory. They now take about a third of that.

## Secure web panel (HTTPS)
- Settings > Network > Sharing & remote > Secure web panel (HTTPS): the panel also answers on https://<console>:2125.
- On your phone, open http://<console>:2124/ca.crt once and install the PS Play certificate: from then on the phone
  trusts the panel, also when the console gets a new address. The PIN also applies over HTTPS.
