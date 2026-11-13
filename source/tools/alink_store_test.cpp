// Host test of the Play Store page parser of ab_store_fetch (psplay.cpp), extracted into this file in b46.
#include <cstring>
#include <cstdio>
#include <string>
struct AbStore { std::string name, dev, icon, cat; long long ts = 0; };
static bool parse(const std::string &body, AbStore &s) {
        auto unent = [](std::string v) {
            static const char *const k[][2] = {{"&amp;", "&"}, {"&#39;", "'"}, {"&quot;", "\""}, {"&lt;", "<"}, {"&gt;", ">"}, {"&#x27;", "'"}};
            for (const auto &e : k) for (std::size_t i; (i = v.find(e[0])) != std::string::npos;) v.replace(i, std::strlen(e[0]), e[1]);
            for (char &c : v) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
            return v;
        };
        auto meta = [&](const char *prop) -> std::string {   // <meta property="og:x" content="..."> (either order)
            const std::size_t at = body.find(std::string("\"") + prop + "\"");
            if (at == std::string::npos) return std::string();
            const std::size_t lt = body.rfind('<', at), gt = body.find('>', at);
            if (lt == std::string::npos || gt == std::string::npos) return std::string();
            const std::string tag = body.substr(lt, gt - lt);
            const std::size_t c = tag.find("content=\"");
            if (c == std::string::npos) return std::string();
            const std::size_t e = tag.find('"', c + 9);
            return e == std::string::npos ? std::string() : unent(tag.substr(c + 9, e - c - 9));
        };
        auto json = [&](const char *key, std::size_t from = 0) -> std::string {   // "key":"value"
            const std::size_t at = body.find(std::string("\"") + key + "\":\"", from);
            if (at == std::string::npos) return std::string();
            const std::size_t b0 = at + std::strlen(key) + 4, e = body.find('"', b0);
            return e == std::string::npos || e - b0 > 200 ? std::string() : unent(body.substr(b0, e - b0));
        };
        s.icon = meta("og:image");
        if (s.icon.rfind("https://", 0) != 0) s.icon.clear();
        if (!s.icon.empty()) { const std::size_t eq = s.icon.rfind('='); if (eq != std::string::npos && eq > s.icon.rfind('/')) s.icon.resize(eq); s.icon += "=s256"; }
        s.name = meta("og:title");
        for (const char *suf : {" - App su Google Play", " - App di Google Play", " - Apps on Google Play"})
            if (const std::size_t i = s.name.find(suf); i != std::string::npos) s.name.resize(i);
        s.cat = json("applicationCategory");
        const std::size_t au = body.find("\"author\"");
        if (au != std::string::npos) s.dev = json("name", au);
        if (s.name.empty() && s.icon.empty()) return false;   // not the app's page (a consent or error page): asked again later
        if (s.cat.empty()) s.cat = "-";   // a page without a category: an app
        return true;
}
int main() {
  const char *page = R"(<html><head><meta name="description" content="x"><meta property="og:title" content="Genshin Impact - App su Google Play"><meta property="og:image" content="https://play-lh.googleusercontent.com/AbCdEf_123=w526-h296-rw"></head>
<script type="application/ld+json">{"@context":"https://schema.org","@type":"SoftwareApplication","name":"Genshin Impact","url":"https://play.google.com/store/apps/details?id=com.miHoYo.GenshinImpact","applicationCategory":"GAME_ROLE_PLAYING","author":{"@type":"Person","name":"COGNOSPHERE PTE. LTD.","url":"x"}}</script>)";
  AbStore s; bool ok = parse(page, s);
  printf("ok=%d name='%s' dev='%s' cat='%s' icon='%s'\n", ok, s.name.c_str(), s.dev.c_str(), s.cat.c_str(), s.icon.c_str());
  const char *app = R"(<meta content="Telegram - Apps on Google Play" property="og:title"><meta property="og:image" content="https://play-lh.googleusercontent.com/ZZZ"><script>{"applicationCategory":"COMMUNICATION","author":{"@type":"Organization","name":"Telegram FZ-LLC"}}</script>)";
  AbStore t; ok = parse(app, t);
  printf("ok=%d name='%s' dev='%s' cat='%s' icon='%s'\n", ok, t.name.c_str(), t.dev.c_str(), t.cat.c_str(), t.icon.c_str());
  AbStore c; ok = parse("<html><title>Prima di continuare su Google</title><form action=\"https://consent.google.com/save\"></form></html>", c);
  printf("consent page: ok=%d (expect 0)\n", ok);
  AbStore q; ok = parse(R"(<meta property="og:title" content="Tom &amp; Jerry&#39;s - App su Google Play"><meta property="og:image" content="https://play-lh.googleusercontent.com/Q">)", q);
  printf("entities: '%s' cat='%s'\n", q.name.c_str(), q.cat.c_str());
}
