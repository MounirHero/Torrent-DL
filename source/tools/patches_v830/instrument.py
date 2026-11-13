import re,sys
s=open(sys.argv[1],encoding='utf-8').read().split('\n')
DEF=re.compile(r'^    (?:static |inline |virtual )*[A-Za-z_][\w:<>,\s\*&]*?[\s\*&]([a-z_][a-z0-9_]*)\(([^;{}]*)\)\s*(?:const)?\s*(?:override)?\s*$')
KEEP=re.compile(r'^(draw_|update_|shop_|gd_|load_|open_page|fm_open|kbd_open|kbd_commit|start_download|probe_|mlib_|comic_|feeds_|radio_|tool_|stats_|news_|wallpick_|svcqr_|dlcap_|tor_|bgm_play|nextep_|relaunch_arm|clip_save|rec_toggle|settings_backup|scan_gallery|music_rebuild|apply_palette|rebuild_home_tiles|stremio_|sx_|dlna_|iptv_|emu_|lb_|web_|pkg_|ph_|hh_|ec_|dl_tick|poll_|phone_tick|standby_tick|saver_tick|lyrics_tick|day_limit_tick|video_time_tick|comic_tick|feeds_tick|photo_|recenti|enter$|update$|draw$)')
SKIP=re.compile(r'(^draw_file_icon$|^ec_get$|^ec_choice_name$|^ec_choice_bits$|^emu_cover_path$|^emu_sys_for$|^emu_menu_ids$|^draw_tiles$|_if_ready|_lower|_of$|^draw_heart$|^draw_hint_line$|^draw_card_list_row|^shop_is_fav$|^shop_is_|^photo_failed$|^iptv_is_fav$|_cb$|^tor_range_ready$)')
out=[];n=0;names=[]
i=0
while i<len(s):
    line=s[i]; out.append(line)
    m=DEF.match(line)
    if m and i+1<len(s) and s[i+1]=='    {':
        nm=m.group(1)
        if KEEP.match(nm) and not SKIP.search(nm) and 'constexpr' not in line:
            out.append(s[i+1]); out.append('        PP_TRACE("PsPlay::%s"); // v8.30: flight recorder' % nm); n+=1; names.append(nm); i+=2; continue
    i+=1
if len(sys.argv)>2: open(sys.argv[1],'w',encoding='utf-8').write('\n'.join(out))
print(n); print(' '.join(sorted(names))[:1500])
