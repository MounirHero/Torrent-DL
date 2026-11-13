# v7.98 (a): crash all'avvio (use-after-free nel catalogo shop, rbp=0xafafafaf)
# Dai log: SIGBUS su main thread subito dopo "shop:parse", con memoria avvelenata (0xafaf...).
# Causa: un worker scrive in shop_pending_ (shop_parse) mentre il thread UI lo legge/copia in
# shop_items_. shop_busy_ e' atomico ma shop_pending_ no: race sul vector -> corruzione.
# Correzione: lock (shop_mx_) attorno alla scrittura del worker e alla lettura/svuotamento
# del main. shop_busy_ resta come segnale, ma l'accesso al vector e' ora protetto.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# worker: scrivi shop_pending_ sotto lock
s = rep(s, '''        if (ok)
        {
            shop_parse(body, shop_pending_);
        }
        delete u;
        shop_busy_.store(2);
        return nullptr;''',
        '''        if (ok)
        {
            std::vector<StoreItem> parsed; // v7.98: parse fuori dal lock
            shop_parse(body, parsed);
            ::pthread_mutex_lock(&shop_mx_);
            shop_pending_.swap(parsed);
            ::pthread_mutex_unlock(&shop_mx_);
        }
        delete u;
        shop_busy_.store(2);
        return nullptr;''')
# main: leggi/svuota shop_pending_ sotto lock
s = rep(s, '''            shop_busy_.store(0);
            if (shop_items_.empty())
            {
                shop_items_ = shop_pending_;
                store_sel_ = 0;
            }
            psplay::plog("shop", "articoli caricati: " +
                                     std::to_string(shop_pending_.size()));
            shop_pending_.clear();''',
        '''            shop_busy_.store(0);
            ::pthread_mutex_lock(&shop_mx_); // v7.98: accesso protetto a shop_pending_
            const std::size_t np = shop_pending_.size();
            if (shop_items_.empty())
            {
                shop_items_.swap(shop_pending_);
                store_sel_ = 0;
            }
            shop_pending_.clear();
            ::pthread_mutex_unlock(&shop_mx_);
            psplay::plog("shop", "articoli caricati: " + std::to_string(np));''')
save('src/concepts/psplay.cpp', s)
print('patch_v798_a_shop_race: ok')
