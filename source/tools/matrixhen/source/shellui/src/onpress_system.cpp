/* Copyright (C) 2025 OnionHEN / LightningMods — OnPress system settings domain */
#include "onpress.hpp"
#include "toolbox_i18n.hpp"
#include <onion/matrixlinux_profiles.h>
#include <onion/notify_i18n.h>
#include <cstdlib>
extern bool SaveSettings();

namespace {
constexpr const char *kMatrixLinuxBootMarker =
    "/user/data/MatrixHEN/boot_linux_next";
}

static OnPressResult id_linux_loader(OnPressContext &ctx) {
  ctx.dirty = false;

  OrbisKernelSwVersion sw{};
  if (!sceKernelGetProsperoSystemSwVersion ||
      sceKernelGetProsperoSystemSwVersion(&sw) != 0 ||
      !onion_matrixlinux_firmware_supported(sw.version)) {
    notify("notify.linux.unsupported");
    return OnPressResult::Consumed;
  }

  if (!touch_file(kMatrixLinuxBootMarker)) {
    notify("notify.linux.arm_failed");
    return OnPressResult::Consumed;
  }

  LOG_INFO("MatrixLinux clean-boot mode armed for firmware 0x%08x",
           sw.version);
  notify("notify.linux.armed");
  return OnPressResult::Consumed;
}

static OnPressResult id_start_opt(OnPressContext &ctx) {
  char *end = nullptr;
  const long selected = std::strtol(ctx.value.c_str(), &end, 10);
  if (end == ctx.value.c_str() || *end != '\0' ||
      (selected != onion::kStartupOpenNone &&
       selected != onion::kStartupOpenHomeMenu &&
       selected != onion::kStartupOpenItemzflow)) {
    LOG_WARN("Rejected unsupported startup destination: %s",
             ctx.value.c_str());
    return OnPressResult::EarlyReturn;
  }

  const int destination = static_cast<int>(selected);
  if (destination == g_settings.startup_open_after_load) {
    return OnPressResult::EarlyReturn;
  }

  g_settings.startup_open_after_load = destination;
  const char *destination_name = "none";
  if (destination == onion::kStartupOpenHomeMenu)
    destination_name = "home_menu";
  else if (destination == onion::kStartupOpenItemzflow)
    destination_name = "itemzflow";
  LOG_INFO("Startup destination: %s", destination_name);
  return OnPressResult::Handled;
}

static OnPressResult id_log_level(OnPressContext &ctx) {
  char *end = nullptr;
  const long selected = std::strtol(ctx.value.c_str(), &end, 10);
  if (end == ctx.value.c_str() || *end != '\0' ||
      selected < onion::kLogLevelOff ||
      selected > static_cast<long>(ONION_LOG_COMPILE_LEVEL)) {
    LOG_WARN("Rejected unsupported log level: %s", ctx.value.c_str());
    return OnPressResult::EarlyReturn;
  }

  const int level = static_cast<int>(selected);
  if (level == g_settings.log_level) {
    return OnPressResult::EarlyReturn;
  }

  LOG_INFO("Changing log level from %s to %s",
           onion_log_level_name(
               static_cast<onion_log_level>(g_settings.log_level)),
           onion_log_level_name(static_cast<onion_log_level>(level)));
  g_settings.log_level = level;
  ctx.reload_main = true;
  ctx.reload_util = true;
  return OnPressResult::Handled;
}

static OnPressResult id_log_max_bytes(OnPressContext &ctx) {
  char *end = nullptr;
  const long long selected = std::strtoll(ctx.value.c_str(), &end, 10);
  if (end == ctx.value.c_str() || *end != '\0') {
    LOG_WARN("Rejected log file cap: %s", ctx.value.c_str());
    return OnPressResult::EarlyReturn;
  }

  /* The list only offers sane presets, but the cap is clamped anyway so a
     hand-edited config cannot arrive here out of range. */
  const int bytes = onion::clamp_log_max_bytes(selected);
  if (bytes == g_settings.log_max_bytes) {
    return OnPressResult::EarlyReturn;
  }

  /* Three backups are kept, so the retained history is four times the cap. */
  LOG_INFO("Log file cap: %d bytes (%d KiB per file, %d KiB retained)", bytes,
           bytes / 1024, bytes / 1024 * 4);
  g_settings.log_max_bytes = bytes;
  ctx.reload_main = true;
  ctx.reload_util = true;
  return OnPressResult::Handled;
}

static OnPressResult id_boot_thanks(OnPressContext &ctx) {
  const bool enabled = value_as_int(ctx);
  if (enabled == g_settings.show_boot_thanks) {
    return OnPressResult::EarlyReturn;
  }
  g_settings.show_boot_thanks = enabled;
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_hype_voice(OnPressContext &ctx) {
  const bool enabled = value_as_int(ctx);
  if (enabled == g_settings.hype_voice) {
    return OnPressResult::EarlyReturn;
  }
  g_settings.hype_voice = enabled;
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_auto_eject_disc(OnPressContext &ctx) {
  const bool enabled = value_as_int(ctx);
  if (enabled == g_settings.auto_eject_disc)
    return OnPressResult::EarlyReturn;
  g_settings.auto_eject_disc = enabled;
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_debug_jb(OnPressContext &ctx) {
  if (atoi(ctx.value.c_str()) == g_settings.debug_app_jb_msg) {
    LOG_WARN("Debug JB already %s",
                g_settings.debug_app_jb_msg ? "Enabled" : "Disabled");
    return OnPressResult::EarlyReturn;
  }
  g_settings.debug_app_jb_msg = !g_settings.debug_app_jb_msg;
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_app_jailbreak_enabled(OnPressContext &ctx) {
  const bool enabled = value_as_int(ctx);
  if (enabled == g_settings.app_jailbreak_enabled) {
    LOG_WARN("App jailbreak listener already %s",
             enabled ? "Enabled" : "Disabled");
    return OnPressResult::EarlyReturn;
  }
  g_settings.app_jailbreak_enabled = enabled;
  ctx.reload_main = true;
  return OnPressResult::Handled;
}

static OnPressResult id_custom_game_opts(OnPressContext &ctx) {
  if (atoi(ctx.value.c_str()) == g_settings.matrixhen_game_opts) {
    LOG_WARN("MatrixHEN Game Options already %s",
                g_settings.matrixhen_game_opts ? "Enabled" : "Disabled");
    return OnPressResult::EarlyReturn;
  }
  g_settings.matrixhen_game_opts = !g_settings.matrixhen_game_opts;
  LOG_DEBUG("MatrixHEN Game Options: %s",
              g_settings.matrixhen_game_opts ? "Enabled" : "Disabled");
  return OnPressResult::Handled;
}

static OnPressResult id_ui_lang(OnPressContext &ctx) {
  int v = atoi(ctx.value.c_str());
  if (v < onion::kUiLanguageSystem || v > onion::kUiLanguageMax)
    v = onion::kUiLanguageSystem;
  if (v == g_settings.ui_lang)
    return OnPressResult::EarlyReturn;
  g_settings.ui_lang = v;
  LOG_DEBUG("UI language: %s", onion::language_name(v));
  toolbox_i18n::apply_system_or_ui_lang(v);
  /* Language is process-local. This only re-reads config.ini in daemon/util
     (LoadSettings); it does not inject or restart SceShellUI. Cheat toasts
     are sent by util, so it must apply the new language too. */
  ctx.reload_main = true;
  ctx.reload_util = true;
  /* XML is built when the page opens; current tree stays in the old language. */
  notify("notify.lang.saved");
  return OnPressResult::Handled;
}

static OnPressResult id_rest_1(OnPressContext &ctx) {
  char *end = nullptr;
  const long selected = std::strtol(ctx.value.c_str(), &end, 10);
  if (end == ctx.value.c_str() || *end != '\0' ||
      selected < onion::kRestModeDelayMinSeconds ||
      selected > onion::kRestModeDelayMaxSeconds) {
    LOG_WARN("Rejected Rest Mode delay: %s", ctx.value.c_str());
    return OnPressResult::EarlyReturn;
  }
  const uint64_t delay = static_cast<uint64_t>(selected);
  if (delay == g_settings.rest_mode_delay_seconds) {
    return OnPressResult::EarlyReturn;
  }
  g_settings.rest_mode_delay_seconds = delay;
  ctx.reload_main = true;
  LOG_INFO("Rest Mode toolbox delay: %llu s",
           static_cast<unsigned long long>(delay));
  return OnPressResult::Handled;
}

static OnPressResult id_enable_fan_speed(OnPressContext &ctx) {
  if (atol(ctx.value.c_str()) == g_settings.enable_fan_speed) {
    LOG_WARN("Fan speed control already %s",
                g_settings.enable_fan_speed ? "Enabled" : "Disabled");
    return OnPressResult::EarlyReturn;
  }
  g_settings.enable_fan_speed = !g_settings.enable_fan_speed;
  IPC_Client::getInstance(false).Set_Fan_Threshold(g_settings.fan_threshold,
                                                   g_settings.enable_fan_speed);
  return OnPressResult::Handled;
}

static OnPressResult id_fan_speed(OnPressContext &ctx) {
  int &fan_speed = g_settings.fan_threshold;
  fan_speed = atoi(ctx.value.c_str());
  if (!g_settings.enable_fan_speed) {
    notify("notify.fan.not_enabled");
    return OnPressResult::EarlyReturn;
  }
  LOG_DEBUG("Setting fan speed to %d%%", fan_speed);
  IPC_Client::getInstance(false).Set_Fan_Threshold(fan_speed,
                                                   g_settings.enable_fan_speed);
  return OnPressResult::Handled;
}

static OnPressResult id_cheats_mirror(OnPressContext &ctx) {
  char *end = nullptr;
  const long selected = std::strtol(ctx.value.c_str(), &end, 10);
  if (end == ctx.value.c_str() || *end != '\0' ||
      (selected != onion::kCheatsMirrorAuto &&
       selected != onion::kCheatsMirrorGithub &&
       selected != onion::kCheatsMirrorCnb)) {
    LOG_WARN("Rejected unsupported cheats mirror: %s", ctx.value.c_str());
    return OnPressResult::EarlyReturn;
  }
  const int mirror = static_cast<int>(selected);
  if (mirror == g_settings.cheats_mirror) {
    return OnPressResult::EarlyReturn;
  }
  g_settings.cheats_mirror = mirror;
  ctx.reload_util = true;
  LOG_INFO("Cheats mirror: %d", mirror);
  return OnPressResult::Handled;
}

static OnPressResult id_cheats_shortcut(OnPressContext &ctx) {
  if (atoi(ctx.value.c_str()) == g_settings.cheats_shortcut_opt) {
    LOG_WARN("Cheats_shortcut already %i", g_settings.cheats_shortcut_opt);
    return OnPressResult::EarlyReturn;
  }
  Cheats_Shortcut opt = (Cheats_Shortcut)atoi(ctx.value.c_str());
  if (opt == CHEATS_SINGLE_SHARE) {
    if (g_settings.toolbox_shortcut_opt == TOOLBOX_SINGLE_SHARE) {
      notify("notify.shortcut.toolbox_cheats");
      return OnPressResult::EarlyReturn;
    }
  } else if (opt == CHEATS_LONG_SHARE) {
    if (g_settings.toolbox_shortcut_opt == TOOLBOX_LONG_SHARE) {
      notify("notify.shortcut.toolbox_cheats_long");
      return OnPressResult::EarlyReturn;
    }
  }
  g_settings.cheats_shortcut_opt = static_cast<int>(opt);
  return OnPressResult::Handled;
}

static OnPressResult id_toolbox_shortcut(OnPressContext &ctx) {
  if (atoi(ctx.value.c_str()) == g_settings.toolbox_shortcut_opt) {
    LOG_WARN("toolbox_shortcut_opt already %i",
                g_settings.toolbox_shortcut_opt);
    return OnPressResult::EarlyReturn;
  }
  Toolbox_Shortcut opt = (Toolbox_Shortcut)atoi(ctx.value.c_str());
  if (opt == TOOLBOX_SINGLE_SHARE) {
    if (g_settings.cheats_shortcut_opt == CHEATS_SINGLE_SHARE) {
      notify("notify.shortcut.cheats_toolbox");
      return OnPressResult::EarlyReturn;
    }
  } else if (opt == TOOLBOX_LONG_SHARE) {
    if (g_settings.cheats_shortcut_opt == CHEATS_LONG_SHARE) {
      notify("notify.shortcut.cheats_toolbox_long");
      return OnPressResult::EarlyReturn;
    }
  }
  g_settings.toolbox_shortcut_opt = static_cast<int>(opt);
  return OnPressResult::Handled;
}

/* =====================================================================
 * PS Play integration onpress handlers (v1.0-psplay)
 * Integrated into the system exact table, no dynamic registration needed.
 * ===================================================================== */
#include <unistd.h>
#include <stdio.h>

namespace { // extend the anonymous namespace for our handlers

static OnPressResult id_psplay_open(OnPressContext &ctx) {
    (void)ctx;
    FILE *f = fopen("/data/ps_play/pph/open_app.txt", "wb");
    if (f) { fputs("1\n", f); fclose(f); }
    notify("notify.psplay.opening", "PS Play");
    return OnPressResult::Consumed;
}

static OnPressResult id_psplay_hen(OnPressContext &ctx) {
    (void)ctx;
    FILE *f = fopen("/data/ps_play/pph/relaunch.txt", "wb");
    if (f) { fputs("1\n", f); fclose(f); }
    notify("notify.psplay.hen", "PS Play HEN");
    return OnPressResult::Consumed;
}

static void psplay_ppd_cmd(const char *cmd) {
    FILE *f = fopen("/data/ps_play/ppd/cmd", "wb");
    if (f) { fputs(cmd, f); fclose(f); }
}

static OnPressResult id_psplay_mus_toggle(OnPressContext &ctx) {
    (void)ctx; psplay_ppd_cmd("toggle\n"); return OnPressResult::Consumed;
}
static OnPressResult id_psplay_mus_prev(OnPressContext &ctx) {
    (void)ctx; psplay_ppd_cmd("prev\n"); return OnPressResult::Consumed;
}
static OnPressResult id_psplay_mus_next(OnPressContext &ctx) {
    (void)ctx; psplay_ppd_cmd("next\n"); return OnPressResult::Consumed;
}
static OnPressResult id_psplay_mus_stop(OnPressContext &ctx) {
    (void)ctx; psplay_ppd_cmd("stop\n"); return OnPressResult::Consumed;
}

static OnPressResult id_psplay_svc(OnPressContext &ctx) {
    (void)ctx;
    const bool pph  = access("/data/ps_play/pph/pph_daemon.pid", F_OK) == 0;
    const bool ppd  = access("/data/ps_play/ppd/state", F_OK) == 0;
    const bool ppbt = access("/data/ps_play/bt/state", F_OK) == 0;
    char msg[256];
    snprintf(msg, sizeof msg, "PS Play HEN: %s  |  Musica: %s  |  Bluetooth: %s",
             pph ? "ATTIVO" : "inattivo",
             ppd ? "ATTIVO" : "inattivo",
             ppbt ? "ATTIVO" : "inattivo");
    notify("notify.psplay.services", msg);
    return OnPressResult::Consumed;
}

static OnPressResult id_psplay_panel_sc(OnPressContext &ctx) {
    int v = 0;
    try { v = std::stoi(ctx.value); } catch (...) {}
    g_settings.psplay_panel_shortcut = v;
    ctx.dirty = true;
    ctx.reload_main = true;
    SaveSettings();
    return OnPressResult::Handled;
}
static OnPressResult id_psplay_pip_sc(OnPressContext &ctx) {
    int v = 0;
    try { v = std::stoi(ctx.value); } catch (...) {}
    g_settings.psplay_pip_shortcut = v;
    ctx.dirty = true;
    ctx.reload_main = true;
    SaveSettings();
    return OnPressResult::Handled;
}

} // namespace

static const OnPressExactEntry kExact[] = {
    {"id_linux_loader", id_linux_loader},
    {"id_start_opt", id_start_opt},
    {"id_log_level", id_log_level},
    {"id_log_max_bytes", id_log_max_bytes},
    {"id_boot_thanks", id_boot_thanks},
    {"id_hype_voice", id_hype_voice},
    {"id_auto_eject_disc", id_auto_eject_disc},
    {"id_app_jailbreak_enabled", id_app_jailbreak_enabled},
    {"id_debug_jb", id_debug_jb},
    {"id_custom_game_opts", id_custom_game_opts},
    {"id_ui_lang", id_ui_lang},
    {"id_rest_1", id_rest_1},
    {"id_enable_fan_speed", id_enable_fan_speed},
    {"id_fan_speed", id_fan_speed},
    {"id_cheats_mirror", id_cheats_mirror},
    {"id_cheats_shortcut", id_cheats_shortcut},
    {"id_toolbox_shortcut", id_toolbox_shortcut},
    /* v1.0-psplay: PS Play integration */
    {"id_psplay_open",    id_psplay_open},
    {"id_psplay_hen",     id_psplay_hen},
    {"id_psplay_muss",    id_psplay_mus_toggle},
    {"id_psplay_musprev", id_psplay_mus_prev},
    {"id_psplay_musnext", id_psplay_mus_next},
    {"id_psplay_musstop", id_psplay_mus_stop},
    {"id_psplay_svc",     id_psplay_svc},
    {"id_psplay_panel_sc", id_psplay_panel_sc},
    {"id_psplay_pip_sc",   id_psplay_pip_sc},
};

const OnPressExactEntry *onpress_system_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}
