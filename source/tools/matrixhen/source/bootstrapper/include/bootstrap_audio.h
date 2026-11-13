/* Copyright (C) 2026 MatrixHEN contributors */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Play the embedded MatrixHEN startup voice. Failure never aborts startup. */
bool bootstrap_audio_play_hype_voice(void);

#ifdef __cplusplus
}
#endif
