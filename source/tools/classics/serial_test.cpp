#include <string>
#include <cctype>
#include <cstdio>
inline std::string serial_of(const std::string &gid)
{
    std::string s;
    for (char c : gid) if (std::isalnum(static_cast<unsigned char>(c))) s += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (s.size() >= 5 && std::isalpha(static_cast<unsigned char>(s[3]))) s.insert(4, "-");
    return s;
}

int main() { const char *t[][2] = {{"SLUS_215.89","SLUS-21589"},{"SCUS_944.26","SCUS-94426"},{"SLES_123.45","SLES-12345"},{"ULUS10041","ULUS-10041"},{"ULES-01213","ULES-01213"},{"SLPM_660.43","SLPM-66043"}};
  int bad = 0; for (auto &p : t) { std::string r = serial_of(p[0]); printf("%-12s -> %-11s %s\n", p[0], r.c_str(), r == p[1] ? "ok" : "WRONG"); bad += r != p[1]; } return bad; }