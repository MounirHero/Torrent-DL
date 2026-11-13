import io
p='/mnt/agents/work/bbr/ps5-homebrew-ui/src/psplay/webpanel.cpp'
s=io.open(p,encoding='utf-8').read()
old='''        else if (c >= 32)
            out += c;
    }
    return out;
}'''
assert s.count(old)==1
s=s.replace(old,'''        else if (c == '\\n')
            out += "\\\\n"; // v7.8: prima gli a-capo venivano scartati
        else if (c == '\\t')
            out += "\\\\t";
        else if (c >= 32 || c < 0) // c < 0: byte UTF-8 (char signed)
            out += c;
    }
    return out;
}''')
old='''void WebPanel::serve()
{
    while (running_)'''
assert s.count(old)==1
s=s.replace(old,'''void WebPanel::serve()
{
    psplay::log::thread_enter("webpanel"); // v7.8: nome thread nei log/crash
    PPL_I("webpanel", "in ascolto su :%d", kPort);
    while (running_)''')
io.open(p,'w',encoding='utf-8').write(s); print('ok')
