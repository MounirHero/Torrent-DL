// PS Play - the HEN Toolbox, modelled on OnionHEN's shell-UI Toolbox (GPL-3.0-or-later).
//
// The groups, items, labels and sub-labels mirror OnionHEN's source/shellui + source/i18n/en-US.json. Each item names
// what PS Play does when chosen: a page it already has, a payload it sends to the elf loader, a toggle it stores, or -
// for the parts that need PS Play's code running inside the system shell (SceShellUI) - "needs the shell bridge", shown
// but disabled until the shell foundations (Part B) are in place. This keeps the Toolbox complete and faithful now.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>

namespace psplay::toolbox
{

// What choosing an item does.
enum class Act
{
    page,        // open a PS Play page (arg = page name)
    payload,     // send a payload to the elf loader (arg = file name in the payload library)
    toggle,      // a stored on/off setting (arg = key)
    choice,      // a stored multi-choice setting (arg = key)
    value,       // a stored number (arg = key)
    action,      // a one-off command handled in psplay.cpp (arg = id)
    shell,       // needs PS Play's code inside the system shell - disabled until Part B (arg = id)
    info,        // a line of text, not selectable
};

struct Item
{
    const char *label;     // English
    const char *label_it;  // Italian
    const char *sub;       // sub-label (English); "" for none
    const char *sub_it;
    Act act;
    const char *arg;
    bool danger = false;   // a confirm is asked (remove, activate...)
};

struct Group
{
    const char *name;
    const char *name_it;
    const char *sub;
    const char *sub_it;
    std::vector<Item> items;
};

// The whole Toolbox, in OnionHEN's order. "shell" items are the ones that will light up once PS Play can inject into the
// system shell; everything else works from the app today.
inline const std::vector<Group> &groups()
{
    static const std::vector<Group> g = {
        {"Content Install & Management", "Installa e gestisci contenuti",
         "Install PKGs and manage add-on content", "Installa PKG e gestisci i contenuti aggiuntivi",
         {
             {"Package Installer", "Installa pacchetti", "Install PKG games or apps", "Installa giochi o app PKG", Act::page, "pkg"},
             {"Add-on Content Manager", "Gestione contenuti aggiuntivi", "Add-ons, patches and DLC for installed games",
              "Contenuti aggiuntivi, patch e DLC dei giochi installati", Act::shell, "add_content"},
         }},
        {"Payloads & Kernel", "Payload e kernel",
         "User and auto-start payloads; Kstuff and installed plugins", "Payload utente e all'avvio; Kstuff e plugin installati",
         {
             {"User Payloads", "Payload utente", "Browse and launch your ELF files", "Sfoglia e avvia i tuoi file ELF", Act::page, "payload"},
             {"Enable Debug Settings", "Attiva Debug Settings", "Send the debug-settings payload to the loader",
              "Invia il payload di debug settings al loader", Act::payload, "debug_settings.elf"},
             {"Plugins (SPRX)", "Plugin (SPRX)", "Plugins loaded into games", "Plugin caricati nei giochi", Act::shell, "plugins"},
             {"Auto-load Kstuff at start", "Carica Kstuff all'avvio", "Load the kernel patch automatically",
              "Carica automaticamente la patch del kernel", Act::toggle, "kstuff_auto"},
             {"Remove external Kstuff", "Rimuovi Kstuff esterno", "Fall back to the built-in Kstuff",
              "Torna al Kstuff integrato", Act::action, "kstuff_delete", true},
         }},
        {"Game Tools", "Strumenti di gioco",
         "Manage cheats and download the cheat collection", "Gestisci i trucchi e scarica la raccolta",
         {
             {"Cheats", "Trucchi", "Turn cheats on or off for the running game", "Attiva o disattiva i trucchi del gioco in corso", Act::page, "cheats"},
             {"Download cheat collection", "Scarica la raccolta di trucchi", "Fetch the HEN cheat collection",
              "Scarica la raccolta di trucchi HEN", Act::action, "cheats_download"},
             {"Cheat download source", "Sorgente dei trucchi", "Auto, GitHub or cnb.cool", "Auto, GitHub o cnb.cool", Act::choice, "cheat_mirror"},
             {"Start the cheat engine", "Avvia il cheat engine", "PS Play's own, no etaHEN", "Di PS Play, senza etaHEN", Act::action, "cheat_engine"},
         }},
        {"Monitoring & Display", "Monitoraggio e schermo",
         "In-game overlay and game options entry", "Overlay in gioco e opzioni di gioco",
         {
             {"Game monitor bar", "Barra di monitoraggio", "Full-width CPU/GPU/RAM/IP bar in game",
              "Barra a tutta larghezza CPU/GPU/RAM/IP in gioco", Act::toggle, "overlay_on"},
             {"Monitor bar background", "Sfondo della barra", "Translucent background behind the bar",
              "Sfondo semitrasparente dietro la barra", Act::toggle, "overlay_bg"},
             {"Monitor bar position", "Posizione della barra", "Top or bottom edge", "Bordo alto o basso", Act::choice, "overlay_pos"},
             {"Monitor bar alignment", "Allineamento della barra", "Left, center or right", "Sinistra, centro o destra", Act::choice, "overlay_align"},
             {"Text size", "Dimensione del testo", "Small, medium or large", "Piccolo, medio o grande", Act::choice, "overlay_font"},
             {"GPU", "GPU", "GPU temperature and VRAM", "Temperatura GPU e VRAM", Act::toggle, "overlay_gpu"},
             {"CPU", "CPU", "CPU temperature and usage", "Temperatura e uso CPU", Act::toggle, "overlay_cpu"},
             {"Memory", "Memoria", "System memory usage", "Uso della memoria", Act::toggle, "overlay_ram"},
             {"FPS", "FPS", "In-game frame rate", "Frame al secondo in gioco", Act::toggle, "overlay_fps"},
             {"Fan", "Ventola", "Current fan duty", "Velocita' attuale della ventola", Act::toggle, "overlay_fan"},
             {"IP address", "Indirizzo IP", "Console LAN IP", "IP della console in LAN", Act::toggle, "overlay_ip"},
         }},
        {"Account & Remote Play", "Account e Remote Play",
         "Account activation and Remote Play pairing", "Attivazione account e abbinamento Remote Play",
         {
             {"Remote Play", "Remote Play", "Pair a device and show the PIN", "Abbina un dispositivo e mostra il PIN", Act::shell, "remote_play"},
             {"Account activation", "Attivazione account", "Activate the current offline account",
              "Attiva l'account offline corrente", Act::shell, "account", true},
         }},
        {"System & Hardware", "Sistema e hardware",
         "Fan, external storage and disc license", "Ventola, memoria esterna e licenze disco",
         {
             {"Manual fan threshold", "Soglia manuale della ventola", "Ramp the fan at a chosen temperature",
              "Aumenta la ventola a una temperatura scelta", Act::toggle, "fan_manual"},
             {"Fan threshold (\xC2\xB0""C)", "Soglia ventola (\xC2\xB0""C)", "Degrees Celsius", "Gradi Celsius", Act::value, "fan_temp"},
             {"External storage", "Memoria esterna", "Mount and manage a USB/HDD", "Monta e gestisci USB/HDD", Act::page, "files"},
             {"Disc license activation", "Attivazione licenze disco", "Activate licenses for disc games",
              "Attiva le licenze dei giochi su disco", Act::shell, "disc_license"},
         }},
        {"Advanced Debug", "Debug avanzato",
         "Logging, app jailbreak controls and NP environment", "Log, controlli di jailbreak delle app e ambiente NP",
         {
             {"Kernel log (klog)", "Log del kernel (klog)", "Watch the kernel log", "Guarda il log del kernel", Act::action, "klog"},
             {"Self test", "Autodiagnosi", "Check every part of the app", "Controlla ogni parte dell'app", Act::page, "selftest"},
             {"App jailbreak control", "Controllo jailbreak app", "Which apps get root", "Quali app ottengono root", Act::shell, "app_jb"},
             {"NP environment", "Ambiente NP", "prod / sp-int / np", "prod / sp-int / np", Act::shell, "np_env"},
             {"Jailbreak status", "Stato del jailbreak", "", "", Act::info, "jb_status"},
             {"Load PS Play into the system shell", "Carica PS Play nella shell di sistema",
              "Lets PS Play's functions reach the system menu (experimental)",
              "Permette alle funzioni di PS Play di arrivare al menu di sistema (sperimentale)", Act::action, "shell_load", true},
             {"Shell bridge status", "Stato del ponte con la shell", "", "", Act::info, "shell_status"},
         }},
    };
    return g;
}

} // namespace psplay::toolbox
