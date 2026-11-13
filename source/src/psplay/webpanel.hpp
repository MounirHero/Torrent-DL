// PS Play 3.0 - WebPanel: pannello di controllo via HTTP sulla porta 2124.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace psplay
{

// Mini server HTTP (0.0.0.0:2124) che serve il pannello di controllo per
// smartphone. Girano su un thread dedicato; start() e' idempotente.
class WebPanel
{
  public:
    static constexpr int kPort = 2124;

    WebPanel() = default;
    WebPanel(const WebPanel &) = delete;
    WebPanel &operator=(const WebPanel &) = delete;
    ~WebPanel();

    bool start(); // true se il server e' in ascolto (v7.15: WebUI completo dell'ELF)
    bool start_legacy(); // server v5-v7.14, non piu' avviato
    void stop();

    bool running() const { return running_; }
    int requests() const { return requests_; }

    // URL completo (es. "http://192.168.1.50:2124") o stringa vuota.
    std::string url() const;
    void ssdp_responder(); // v6.2: rende la PS5 rintracciabile via cast DLNA

    // Primo indirizzo IPv4 non-loopback, o "" se la rete non e' disponibile.
    static std::string local_ip();

    void serve(); // uso interno (thread)

  private:
    bool running_ = false;
    int listen_fd_ = -1;
    int requests_ = 0;
    void *thread_ = nullptr;
};

} // namespace psplay
