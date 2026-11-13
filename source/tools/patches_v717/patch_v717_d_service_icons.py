# v7.17: i tile dei servizi (Jellyfin, Emby, Kodi, Stremio...) mostrano il logo
# (assets/icons/svc_<tipo>.jpg) al posto dell'iniziale, che resta se il logo manca.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(p, encoding='utf-8').read()
old = '''            char initial[2] = {s.name[0], 0};
            ui::text(list, fonts.display, initial, r.cx(), r.y + 128, 88,
                     kWhite.with_alpha(0.9f), gfx::Align::center);'''
new = '''            const std::uint32_t svc_ic =
                psplay::load_texture(std::string("/app0/assets/icons/svc_") + s.kind + ".jpg");
            if (svc_ic)
                list.image(svc_ic, {r.cx() - 64, r.y + 36, 128, 128}, gfx::kFullUv, kWhite, 18.0f);
            else
            {
                char initial[2] = {s.name[0], 0};
                ui::text(list, fonts.display, initial, r.cx(), r.y + 128, 88,
                         kWhite.with_alpha(0.9f), gfx::Align::center);
            }'''
assert s.count(old) == 1
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new))
print('patch_v717_d_service_icons: ok')
