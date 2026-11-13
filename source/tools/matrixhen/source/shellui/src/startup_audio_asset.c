/* Copyright (C) 2026 MatrixHEN contributors */

#ifndef MATRIXHEN_SHELLUI_HYPE_VOICE_PCM
#error "MATRIXHEN_SHELLUI_HYPE_VOICE_PCM must name the embedded startup PCM"
#endif

__asm__(
    ".pushsection .rodata.matrixhen_shellui_hype_voice,\"a\",@progbits\n"
    ".global matrixhen_shellui_hype_voice_pcm_start\n"
    ".type matrixhen_shellui_hype_voice_pcm_start, @object\n"
    ".balign 256\n"
    "matrixhen_shellui_hype_voice_pcm_start:\n"
    ".incbin \"" MATRIXHEN_SHELLUI_HYPE_VOICE_PCM "\"\n"
    ".global matrixhen_shellui_hype_voice_pcm_end\n"
    ".type matrixhen_shellui_hype_voice_pcm_end, @object\n"
    "matrixhen_shellui_hype_voice_pcm_end:\n"
    ".size matrixhen_shellui_hype_voice_pcm_start, "
    "matrixhen_shellui_hype_voice_pcm_end-"
    "matrixhen_shellui_hype_voice_pcm_start\n"
    ".popsection\n");
