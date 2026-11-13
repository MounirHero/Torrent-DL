# PS Play Native GL v8.52

## NAS folders over NFS
The network-folder form has a third type: NFS, the sharing used by most NAS (Synology, QNAP,
TrueNAS) and Linux machines. Choose NFS with Left/Right, then fill in:
- Address: the NAS IP or name
- Port: leave empty for the standard one (2049)
- Export: the folder the NAS shares over NFS, for example /volume1/media
NFS folders appear among the sources like SMB and FTP ones; videos and music play with seeking.
