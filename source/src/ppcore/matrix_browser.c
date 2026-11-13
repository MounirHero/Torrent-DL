// Matrix Browser core - b83: superseded. The WebKit browser of the relaunch mode now runs the SAME engine as the in-app
// mode (src/ppcore/wk_probe.c: wk_engine_start_standalone + wk_engine_input), driven by matrix_browser_loop() in
// src/main.cpp (GL frames, pad input, crash reporter). This file only keeps the old entry point as an empty stub so a
// build list that still names it links. Safe to delete together with its line in the build list.
int matrix_browser_main(void);
int matrix_browser_main(void) { return 0; }
