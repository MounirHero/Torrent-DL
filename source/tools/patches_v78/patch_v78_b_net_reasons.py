import io
p='/mnt/agents/work/bbr/ps5-homebrew-ui/src/psplay/net.hpp'
s=io.open(p,encoding='utf-8').read()
old='''{
    const Url u = split_url(url);
    if (!u.ok)
        return -1;
    if (u.https)
        return https_get_url(u, body, max_bytes);'''
assert s.count(old)==1
s=s.replace(old,'''{
    const Url u = split_url(url);
    if (!u.ok)
    {
        net_fail("url", "URL non valido o non supportato", 0);
        return -1;
    }
    if (u.https)
        return https_get_url(u, body, max_bytes);''')
old='''    if (hdr_end == std::string::npos)
        return -1;'''
n=s.count(old); assert n==3, n
s=s.replace(old,'''    if (hdr_end == std::string::npos)
    {
        net_fail("http", "risposta senza header (server chiuso o timeout)",
                 static_cast<int>(raw.size()));
        return -1;
    }''')
io.open(p,'w',encoding='utf-8').write(s); print('ok')
