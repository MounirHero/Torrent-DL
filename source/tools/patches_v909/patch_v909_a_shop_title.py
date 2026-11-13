# v9.09 (a): Shop - every installed catalog showed its title twice ("PS5 PS5", "Homebrew Homebrew").
#  A tab label is section + " " + name, and a user catalog gets name = section (load_shop_catalogs). Now: name equal to
#  the section -> the section only; name already starting with the section ("PS5 exFAT" in PS5) -> the name only;
#  otherwise section + name as before.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            std::string nm = c.name;
            for (char &ch : nm)
                if (ch == '-' || ch == '_')
                    ch = ' ';
            label += " " + nm;
            shop_labels_.push_back(label);''', '''            std::string nm = c.name;
            for (char &ch : nm)
                if (ch == '-' || ch == '_')
                    ch = ' ';
            const std::string ll = kbd_lower(label), nl = kbd_lower(nm); // v9.09: no "PS5 PS5"
            if (nl.empty() || nl == ll || nl == kbd_lower(c.section))
                ; // the section says it all
            else if (nl.rfind(ll + " ", 0) == 0)
                label = nm; // the name already starts with the section
            else
                label += " " + nm;
            shop_labels_.push_back(label);''')
save('src/concepts/psplay.cpp', s)
print('patch_v909_a_shop_title: ok')
