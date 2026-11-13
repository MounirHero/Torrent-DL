/* Copyright (C) 2026 MatrixHEN contributors */

#ifndef MATRIXHEN_HYPE_VOICE_PCM
#error "MATRIXHEN_HYPE_VOICE_PCM must name the embedded startup PCM asset"
#endif

__asm__(
    ".pushsection .rodata.matrixhen_hype_voice,\"a\",@progbits\n"
    ".global matrixhen_hype_voice_pcm_start\n"
    ".type matrixhen_hype_voice_pcm_start, @object\n"
    ".balign 256\n"
    "matrixhen_hype_voice_pcm_start:\n"
    ".incbin \"" MATRIXHEN_HYPE_VOICE_PCM "\"\n"
    ".global matrixhen_hype_voice_pcm_end\n"
    ".type matrixhen_hype_voice_pcm_end, @object\n"
    "matrixhen_hype_voice_pcm_end:\n"
    ".size matrixhen_hype_voice_pcm_start, "
    "matrixhen_hype_voice_pcm_end-matrixhen_hype_voice_pcm_start\n"
    ".popsection\n");
