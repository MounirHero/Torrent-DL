# PS Play Native GL v8.49

## PC and NAS shared folders (SMB) - first step
PS Play can now reach the shared folders of your PC or NAS (Windows shares, Samba, most NAS).
This first step adds the connection engine. You can already try it from a phone or computer on
the same network, through the Web Panel:
  http://<console-address>:2124/api/smb/list?url=smb://user:password@PC-ADDRESS/SHARE
lists a shared folder, and
  http://<console-address>:2124/smb?url=smb://user:password@PC-ADDRESS/SHARE/film.mkv
plays a file (with seeking). Browsing and playing the shares from the PS Play screen comes next.
