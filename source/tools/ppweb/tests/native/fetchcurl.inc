#include <string>
static int curl_fetch(const char *url, char **body, int *len) {
    std::string cmd = std::string("curl -sSL --max-time 20 -A 'Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 Chrome/124 Safari/537.36' '") + url + "' 2>/dev/null";
    FILE *p = popen(cmd.c_str(), "r"); if (!p) return 0;
    std::string s; char b[65536]; size_t n; while ((n = fread(b, 1, sizeof b, p)) > 0) s.append(b, n); pclose(p);
    if (s.empty()) return 0;
    *body = (char*)malloc(s.size() + 1); memcpy(*body, s.data(), s.size()); (*body)[s.size()] = 0; *len = (int)s.size(); return 1;
}
