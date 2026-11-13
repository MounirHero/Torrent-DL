/*
 * pp_paths.h — layout filesystem canonico PSPlay (v101.102, "layout v2").
 *
 * USB (/mnt/usb0):
 *   PSPlay/                     radice app sulla USB
 *     Downloads/<Console>/      download shop organizzati per console
 *     catalogs/ payloads/ logs/ dati applicativi
 *
 * DATA (/data/ps_play):
 *   downloads/                  download interni (canonico, plurale)
 *   config/                     svcsettings.cfg, torbox.key, catalogs.off, ...
 *   assets/                     wallpaper.jpg, font.ttf
 *   logs/ cache/ shopcache/ db/ saves/ bios/ roms/ iptv/ payloads/ games/
 *
 * La migrazione dal layout v1 e' una tantum e gestita da pp_paths_migrate().
 */
#ifndef PP_PATHS_H
#define PP_PATHS_H

#define PP_DIR_USB_APP        "/mnt/usb0/PSPlay"
#define PP_DIR_USB_DOWNLOADS  "/mnt/usb0/PSPlay/Downloads"
#define PP_DIR_USB_LOGS       "/mnt/usb0/PSPlay/logs"
#define PP_DIR_USB_PAYLOADS   "/mnt/usb0/PSPlay/payloads"
#define PP_DIR_USB_CATALOGS   "/mnt/usb0/PSPlay/catalogs"

#define PP_DIR_DATA           "/data/ps_play"
#define PP_DIR_DOWNLOADS      "/data/ps_play/downloads"
#define PP_DIR_CONFIG         "/data/ps_play/config"
#define PP_DIR_ASSETS         "/data/ps_play/assets"
#define PP_DIR_LOGS           "/data/ps_play/logs"

#ifdef __cplusplus
extern "C" {
#endif

/* crea l'albero canonico (data sempre; usb solo se montata) */
void pp_paths_ensure(void);

/* migrazione una tantum dal layout v1; marker separati per data e usb */
void pp_paths_migrate(void);

/* mkdir -p: ritorna 0 se il path esiste come directory alla fine */
int pp_mkdir_p(const char *path);

/* sottocartella console per i download shop ("PS5","PS4",...; "" = generico).
 * Accetta i codici SHOP_SIDE_* (psplay_shop_catload.inc). */
const char *pp_paths_console_dir(int shop_side);

#ifdef __cplusplus
}
#endif
#endif /* PP_PATHS_H */
