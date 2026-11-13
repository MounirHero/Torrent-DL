# PS Play Native GL v8.43

## Fix: crash when the browser opens for a download check
Found the real cause: to read the host's answer, PS Play used a system function that exists only
inside the console's browser, not in apps - calling it crashed. PS Play now has its own version.
A second function with the same problem (used for FTP wildcards) is fixed too.

The build of PS Play now checks this automatically: if the app ever uses a function that would
crash this way, the build stops before an install file is made.
