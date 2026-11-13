# v7.31: motore video - colori corretti e curva di trasferimento
#  - la conversione in RGBA usava sempre la matrice BT.601 (predefinita di swscale), anche per
#    video HD/4K (BT.709/BT.2020): tonalita' leggermente sbagliate su tutti i video HD.
#    Ora: matrice dal fotogramma (709, 2020, 601; se non indicata: 709 da 720p in su) e
#    gamma limitata/piena dal fotogramma
#  - hdr_transfer(): 0 SDR, 1 HDR10 (PQ), 2 HLG -> lo shader applica il tone mapping
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
v = load('src/psplay/video_engine_ps5.hpp')
v = rep(v, '''                    if (sws_init_context(sws, nullptr, nullptr) < 0)
                    {
                        PPL_E("video", "swscale non inizializzato %dx%d fmt %d", sw, sh, sfmt);
                        sws_freeContext(sws);
                        sws = nullptr;
                        continue;
                    }''', '''                    if (sws_init_context(sws, nullptr, nullptr) < 0)
                    {
                        PPL_E("video", "swscale non inizializzato %dx%d fmt %d", sw, sh, sfmt);
                        sws_freeContext(sws);
                        sws = nullptr;
                        continue;
                    }
                    {   // v7.31: matrice e gamma del fotogramma (prima sempre BT.601)
                        int cs = SWS_CS_ITU709;
                        switch (frm->colorspace)
                        {
                        case AVCOL_SPC_BT709: cs = SWS_CS_ITU709; break;
                        case AVCOL_SPC_BT2020_NCL:
                        case AVCOL_SPC_BT2020_CL: cs = SWS_CS_BT2020; break;
                        case AVCOL_SPC_SMPTE170M:
                        case AVCOL_SPC_BT470BG: cs = SWS_CS_ITU601; break;
                        default: cs = sh >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601; break;
                        }
                        const int src_full = frm->color_range == AVCOL_RANGE_JPEG ? 1 : 0;
                        sws_setColorspaceDetails(sws, sws_getCoefficients(cs), src_full,
                                                 sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
                        const int trc = frm->color_trc == AVCOL_TRC_SMPTE2084      ? 1
                                        : frm->color_trc == AVCOL_TRC_ARIB_STD_B67 ? 2
                                                                                    : 0;
                        hdr_trc_ = trc;
                        PPL_I("video", "colore: matrice %s, gamma %s, %s",
                              cs == SWS_CS_BT2020 ? "BT.2020" : cs == SWS_CS_ITU709 ? "BT.709" : "BT.601",
                              src_full ? "piena" : "limitata", trc == 1 ? "HDR10 (PQ)" : trc == 2 ? "HLG" : "SDR");
                    }''')
v = rep(v, '''    bool paused() const
    {
        return paused_;
    }''', '''    bool paused() const
    {
        return paused_;
    }
    // v7.31: 0 SDR, 1 HDR10 (PQ), 2 HLG
    int hdr_transfer() const
    {
        return hdr_trc_;
    }''')
v = rep(v, '''    std::atomic<int> gen_{0};''', '''    std::atomic<int> gen_{0};
    std::atomic<int> hdr_trc_{0}; // v7.31''')
save('src/psplay/video_engine_ps5.hpp', v)
print('patch_v731_a_engine: ok')
