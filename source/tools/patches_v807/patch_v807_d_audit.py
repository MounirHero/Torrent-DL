# v8.07 (d): audit - accessi a liste senza controllo dell'indice
# Quattro funzioni leggevano un elemento fidandosi dell'indice di selezione. L'indice puo' essere
# fuori intervallo quando la lista si svuota o si ricarica mentre si naviga (riscansioni, risposte
# di rete che arrivano dopo): accesso oltre la fine = memoria altrui, cioe' crash o dati sbagliati.
#  - stremio_open_addon / stremio_open_catalog / dlna_connect: controllo all'ingresso
#  - stremio_manifest_ready: la risposta di rete arriva dopo, l'elenco puo' essere cambiato
#  - applicazione di un salvataggio: indice verificato prima di scrivere il comando
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void stremio_open_addon(app::Feedback &feedback)
    {
        const auto &addon = stremio_addons_[static_cast<std::size_t>(files_sel_)];''',
        '''    void stremio_open_addon(app::Feedback &feedback)
    {
        if (files_sel_ < 0 || files_sel_ >= static_cast<int>(stremio_addons_.size()))
            return; // v8.07: elenco cambiato mentre si navigava
        const auto &addon = stremio_addons_[static_cast<std::size_t>(files_sel_)];''')
s = rep(s, '''    void stremio_open_catalog(app::Feedback &feedback)
    {
        const auto &cat = stremio_cats_[static_cast<std::size_t>(files_sel_)];''',
        '''    void stremio_open_catalog(app::Feedback &feedback)
    {
        if (files_sel_ < 0 || files_sel_ >= static_cast<int>(stremio_cats_.size()))
            return; // v8.07
        const auto &cat = stremio_cats_[static_cast<std::size_t>(files_sel_)];''')
s = rep(s, '''    void dlna_connect(app::Feedback &feedback)
    {
        dlna_items_.clear();
        dlna_note_.clear();
        const std::string &loc = dlna_[static_cast<std::size_t>(files_sel_)];''',
        '''    void dlna_connect(app::Feedback &feedback)
    {
        dlna_items_.clear();
        dlna_note_.clear();
        if (files_sel_ < 0 || files_sel_ >= static_cast<int>(dlna_.size()))
            return; // v8.07: lista riscansionata mentre si navigava
        const std::string &loc = dlna_[static_cast<std::size_t>(files_sel_)];''')
s = rep(s, '''        auto mn = json_values(body, "\\"name\\":\\"");
        if (!mn.empty())
            stremio_addons_[static_cast<std::size_t>(files_sel_)].first = mn.front();''',
        '''        auto mn = json_values(body, "\\"name\\":\\"");
        // v8.07: la risposta arriva dopo: l'indice puo' non essere piu' valido
        if (!mn.empty() && files_sel_ >= 0 && files_sel_ < static_cast<int>(stremio_addons_.size()))
            stremio_addons_[static_cast<std::size_t>(files_sel_)].first = mn.front();''')
s = rep(s, '''            if (input.is_pressed(Action::north) && !saves_.empty())''',
        '''            if (input.is_pressed(Action::north) && files_sel_ >= 0 &&
                files_sel_ < static_cast<int>(saves_.size())) // v8.07''')
save('src/concepts/psplay.cpp', s)
print('patch_v807_d_audit: ok')
