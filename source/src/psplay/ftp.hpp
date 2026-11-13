// PS Play 3.0 - FTP: server minimale (porta 2121) + client minimale.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "psplay/net.hpp"
#include "psplay/webpanel.hpp"

#include <arpa/inet.h>
#include <dirent.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace psplay
{

// ---------------- server ----------------

class FtpServer
{
  public:
    static constexpr int kPort = 2121;

    bool start()
    {
        if (running_)
            return true;
        listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (listen_fd_ < 0)
            return false;
        int one = 1;
        ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        sockaddr_in addr {};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(kPort);
        if (::bind(listen_fd_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
            ::listen(listen_fd_, 4) != 0)
        {
            ::close(listen_fd_);
            listen_fd_ = -1;
            return false;
        }
        running_ = true;
        pthread_t tid;
        ::pthread_create(&tid, nullptr, &thread_main, this);
        thread_ = reinterpret_cast<void *>(tid);
        return true;
    }

    void stop()
    {
        if (!running_)
            return;
        running_ = false;
        if (listen_fd_ >= 0)
            ::close(listen_fd_);
        listen_fd_ = -1;
        if (thread_)
            ::pthread_join(reinterpret_cast<pthread_t>(thread_), nullptr);
        thread_ = nullptr;
    }

    ~FtpServer() { stop(); }
    bool running() const { return running_; }

  private:
    static void *thread_main(void *arg)
    {
        static_cast<FtpServer *>(arg)->accept_loop();
        return nullptr;
    }

    void accept_loop()
    {
        while (running_)
        {
            const int fd = ::accept(listen_fd_, nullptr, nullptr);
            if (fd < 0)
            {
                if (running_)
                    ::usleep(50000);
                continue;
            }
            handle(fd);
            ::close(fd);
        }
    }

    static void reply(int fd, const char *line)
    {
        send_all(fd, line, std::strlen(line));
    }

    void handle(int fd)
    {
        timeval tv {};
        tv.tv_sec = 30;
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        reply(fd, "220 PS Play 3.0 FTP\r\n");
        std::string cwd = "/";
        int pasv_fd = -1;
        char buf[1024];
        while (running_)
        {
            std::string line;
            char ch;
            while (line.size() < 1000)
            {
                if (::recv(fd, &ch, 1, 0) <= 0)
                    goto done;
                if (ch == '\n')
                    break;
                if (ch != '\r')
                    line += ch;
            }
            {
                std::string cmd = line.substr(0, line.find(' '));
                std::string arg =
                    line.find(' ') == std::string::npos ? "" : line.substr(line.find(' ') + 1);
                for (char &c : cmd)
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

                if (cmd == "USER" || cmd == "PASS")
                    reply(fd, "230 ok\r\n");
                else if (cmd == "SYST")
                    reply(fd, "215 UNIX\r\n");
                else if (cmd == "PWD")
                {
                    const std::string r = "257 \"" + cwd + "\"\r\n";
                    reply(fd, r.c_str());
                }
                else if (cmd == "TYPE")
                    reply(fd, "200 ok\r\n");
                else if (cmd == "CWD" || cmd == "CDUP")
                {
                    if (cmd == "CDUP")
                        arg = "..";
                    std::string next = resolve(cwd, arg);
                    DIR *d = ::opendir(next.c_str());
                    if (d)
                    {
                        ::closedir(d);
                        cwd = next;
                        reply(fd, "250 ok\r\n");
                    }
                    else
                        reply(fd, "550 no\r\n");
                }
                else if (cmd == "PASV")
                {
                    if (pasv_fd >= 0)
                        ::close(pasv_fd);
                    pasv_fd = ::socket(AF_INET, SOCK_STREAM, 0);
                    sockaddr_in a {};
                    a.sin_family = AF_INET;
                    a.sin_addr.s_addr = htonl(INADDR_ANY);
                    a.sin_port = 0;
                    if (::bind(pasv_fd, reinterpret_cast<sockaddr *>(&a), sizeof(a)) == 0 &&
                        ::listen(pasv_fd, 1) == 0)
                    {
                        sockaddr_in bound {};
                        socklen_t bl = sizeof(bound);
                        ::getsockname(pasv_fd, reinterpret_cast<sockaddr *>(&bound), &bl);
                        const std::string ip = WebPanel::local_ip();
                        unsigned o1 = 0, o2 = 0, o3 = 0, o4 = 0;
                        std::sscanf(ip.c_str(), "%u.%u.%u.%u", &o1, &o2, &o3, &o4);
                        const unsigned p = ntohs(bound.sin_port);
                        char r[128];
                        std::snprintf(r, sizeof(r), "227 ok (%u,%u,%u,%u,%u,%u)\r\n", o1, o2, o3,
                                      o4, p / 256, p % 256);
                        reply(fd, r);
                    }
                    else
                        reply(fd, "425 no\r\n");
                }
                else if (cmd == "LIST" || cmd == "NLST")
                {
                    const std::string dirpath = arg.empty() ? cwd : resolve(cwd, arg);
                    const int data = pasv_fd >= 0 ? ::accept(pasv_fd, nullptr, nullptr) : -1;
                    if (data < 0)
                    {
                        reply(fd, "425 open PASV first\r\n");
                        continue;
                    }
                    reply(fd, "150 list\r\n");
                    DIR *d = ::opendir(dirpath.c_str());
                    if (d)
                    {
                        while (dirent *de = ::readdir(d))
                        {
                            if (de->d_name[0] == '.')
                                continue;
                            struct stat st {};
                            const std::string full = dirpath + "/" + de->d_name;
                            ::stat(full.c_str(), &st);
                            char item[1200];
                            if (cmd == "NLST")
                                std::snprintf(item, sizeof(item), "%s\r\n", de->d_name);
                            else
                                std::snprintf(item, sizeof(item),
                                              "%srw-r--r-- 1 ps5 ps5 %10lld Jan 01 00:00 %s\r\n",
                                              S_ISDIR(st.st_mode) ? "d" : "-",
                                              (long long)st.st_size, de->d_name);
                            send_all(data, item, std::strlen(item));
                        }
                        ::closedir(d);
                    }
                    ::close(data);
                    ::close(pasv_fd);
                    pasv_fd = -1;
                    reply(fd, "226 fatto\r\n");
                }
                else if (cmd == "RETR")
                {
                    const std::string path = resolve(cwd, arg);
                    const int data = pasv_fd >= 0 ? ::accept(pasv_fd, nullptr, nullptr) : -1;
                    if (data < 0)
                    {
                        reply(fd, "425 open PASV first\r\n");
                        continue;
                    }
                    FILE *in = std::fopen(path.c_str(), "rb");
                    if (!in)
                    {
                        ::close(data);
                        reply(fd, "550 not found\r\n");
                        continue;
                    }
                    reply(fd, "150 invio\r\n");
                    char chunk[16384];
                    std::size_t n;
                    while ((n = std::fread(chunk, 1, sizeof(chunk), in)) > 0)
                        if (!send_all(data, chunk, n))
                            break;
                    std::fclose(in);
                    ::close(data);
                    ::close(pasv_fd);
                    pasv_fd = -1;
                    reply(fd, "226 fatto\r\n");
                }
                else if (cmd == "STOR")
                {
                    const std::string path = resolve(cwd, arg);
                    const int data = pasv_fd >= 0 ? ::accept(pasv_fd, nullptr, nullptr) : -1;
                    if (data < 0)
                    {
                        reply(fd, "425 open PASV first\r\n");
                        continue;
                    }
                    FILE *out = std::fopen(path.c_str(), "wb");
                    if (!out)
                    {
                        ::close(data);
                        reply(fd, "550 scrittura negata\r\n");
                        continue;
                    }
                    reply(fd, "150 ricevi\r\n");
                    char chunk[16384];
                    ssize_t n;
                    while ((n = ::recv(data, chunk, sizeof(chunk), 0)) > 0)
                        std::fwrite(chunk, 1, static_cast<std::size_t>(n), out);
                    std::fclose(out);
                    ::close(data);
                    ::close(pasv_fd);
                    pasv_fd = -1;
                    reply(fd, "226 fatto\r\n");
                }
                else if (cmd == "DELE")
                {
                    reply(fd, ::remove(resolve(cwd, arg).c_str()) == 0 ? "250 ok\r\n"
                                                                      : "550 no\r\n");
                }
                else if (cmd == "MKD")
                {
                    reply(fd, ::mkdir(resolve(cwd, arg).c_str(), 0755) == 0 ? "257 ok\r\n"
                                                                           : "550 no\r\n");
                }
                else if (cmd == "QUIT")
                {
                    reply(fd, "221 ciao\r\n");
                    break;
                }
                else
                {
                    reply(fd, "502 not supported\r\n");
                }
            }
        }
    done:
        if (pasv_fd >= 0)
            ::close(pasv_fd);
    }

    static std::string resolve(const std::string &cwd, const std::string &arg)
    {
        std::string p = arg.empty() ? cwd : (arg[0] == '/' ? arg : cwd + "/" + arg);
        // normalizza ".." e "."
        std::vector<std::string> parts;
        std::size_t at = 0;
        while (at < p.size())
        {
            const std::size_t slash = p.find('/', at);
            const std::string seg = p.substr(at, slash - at);
            if (seg == "..")
            {
                if (!parts.empty())
                    parts.pop_back();
            }
            else if (!seg.empty() && seg != ".")
            {
                parts.push_back(seg);
            }
            at = slash == std::string::npos ? p.size() : slash + 1;
        }
        std::string out = "/";
        for (const std::string &s : parts)
            out += s + "/";
        if (out.size() > 1)
            out.pop_back();
        return out;
    }

    bool running_ = false;
    int listen_fd_ = -1;
    void *thread_ = nullptr;
};

// ---------------- client minimale ----------------

struct FtpEntry
{
    std::string name;
    bool is_dir = false;
};

// Login anonimo, LIST della directory. Ritorna false su errore.
inline bool ftp_list(const std::string &host, int port, const std::string &path,
                     std::vector<FtpEntry> &out, std::string &err)
{
    out.clear();
    const int fd = tcp_connect(host, port, 6);
    if (fd < 0)
    {
        err = "connection failed";
        return false;
    }
    auto cmd = [&](const char *c) {
        send_all(fd, c, std::strlen(c));
        char buf[512];
        const ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
        if (n <= 0)
            return -1;
        buf[n] = 0;
        return std::atoi(buf);
    };
    if (cmd("") < 200) // banner: recv gia' dentro cmd con stringa vuota? no: serve recv banner
    {
    }
    // le risposte vengono lette dal primo cmd("") vuoto che manda solo CRLF? sistemiamo:
    // il banner viene letto dalla prima recv; inviamo i comandi veri ora.
    cmd("USER anonymous\r\n");
    cmd("PASS psplay@\r\n");
    // PASV
    send_all(fd, "PASV\r\n", 6);
    char buf[512];
    ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0)
    {
        err = "PASV failed";
        ::close(fd);
        return false;
    }
    buf[n] = 0;
    const char *open_p = std::strchr(buf, '(');
    const char *close_p = std::strchr(buf, ')');
    if (!open_p || !close_p)
    {
        err = "PASV not understood";
        ::close(fd);
        return false;
    }
    unsigned v[6] = {0};
    std::sscanf(open_p + 1, "%u,%u,%u,%u,%u,%u", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
    char data_host[32];
    std::snprintf(data_host, sizeof(data_host), "%u.%u.%u.%u", v[0], v[1], v[2], v[3]);
    const int data = tcp_connect(data_host, static_cast<int>(v[4] * 256 + v[5]), 6);
    if (data < 0)
    {
        err = "data channel failed";
        ::close(fd);
        return false;
    }
    std::string list_cmd = "LIST " + path + "\r\n";
    send_all(fd, list_cmd.data(), list_cmd.size());
    ::recv(fd, buf, sizeof(buf), 0); // 150
    std::string listing;
    while ((n = ::recv(data, buf, sizeof(buf), 0)) > 0)
        listing.append(buf, static_cast<std::size_t>(n));
    ::close(data);
    ::recv(fd, buf, sizeof(buf), 0); // 226
    cmd("QUIT\r\n");
    ::close(fd);
    std::size_t at = 0;
    while (at < listing.size())
    {
        const std::size_t eol = listing.find('\n', at);
        std::string line = listing.substr(at, eol - at);
        at = eol == std::string::npos ? listing.size() : eol + 1;
        while (!line.empty() && (line.back() == '\r'))
            line.pop_back();
        if (line.size() < 2)
            continue;
        FtpEntry e;
        e.is_dir = line[0] == 'd';
        const std::size_t sp = line.rfind(' ');
        e.name = sp == std::string::npos ? line : line.substr(sp + 1);
        if (e.name != "." && e.name != "..")
            out.push_back(std::move(e));
    }
    return true;
}

// Scarica un file via FTP in dest.
inline bool ftp_get(const std::string &host, int port, const std::string &remote,
                    const std::string &dest)
{
    const int fd = tcp_connect(host, port, 6);
    if (fd < 0)
        return false;
    auto cmd = [&](const char *c) {
        send_all(fd, c, std::strlen(c));
        char buf[512];
        const ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
        if (n <= 0)
            return -1;
        buf[n] = 0;
        return std::atoi(buf);
    };
    cmd("");
    cmd("USER anonymous\r\n");
    cmd("PASS psplay@\r\n");
    send_all(fd, "PASV\r\n", 6);
    char buf[512];
    ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0)
    {
        ::close(fd);
        return false;
    }
    buf[n] = 0;
    unsigned v[6] = {0};
    const char *open_p = std::strchr(buf, '(');
    if (!open_p)
    {
        ::close(fd);
        return false;
    }
    std::sscanf(open_p + 1, "%u,%u,%u,%u,%u,%u", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
    char data_host[32];
    std::snprintf(data_host, sizeof(data_host), "%u.%u.%u.%u", v[0], v[1], v[2], v[3]);
    const int data = tcp_connect(data_host, static_cast<int>(v[4] * 256 + v[5]), 6);
    if (data < 0)
    {
        ::close(fd);
        return false;
    }
    std::string retr = "RETR " + remote + "\r\n";
    send_all(fd, retr.data(), retr.size());
    ::recv(fd, buf, sizeof(buf), 0);
    FILE *out = std::fopen(dest.c_str(), "wb");
    if (!out)
    {
        ::close(data);
        ::close(fd);
        return false;
    }
    while ((n = ::recv(data, buf, sizeof(buf), 0)) > 0)
        std::fwrite(buf, 1, static_cast<std::size_t>(n), out);
    std::fclose(out);
    ::close(data);
    ::recv(fd, buf, sizeof(buf), 0);
    cmd("QUIT\r\n");
    ::close(fd);
    return true;
}

} // namespace psplay
