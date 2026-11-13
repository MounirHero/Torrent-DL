/* Copyright (C) 2025 OnionHEN / LightningMods
 * Extracted from hook_functions.cpp — hook_boot
 */
#include "hooked_funcs.hpp"
#include "debug_settings_route_runtime.hpp"
#include "detour.h"
#include "ipc.hpp"
#include <msg.hpp>
#include <pthread.h>
#include <sys/stat.h>
#include <fstream>
#include <unistd.h>
#include <vector>
#include <atomic>
#include <cstring>

#include "shellui_state.hpp"
#include "shellui_types.hpp"
#include <onion/platform.h>

std::string Mono_to_String(MonoString *str);

static constexpr const char kHomeTopNavUri[] = "MatrixHEN?NavUI=1";
static constexpr const char kLegacyHomeTopNavUri[] = "MatrixHEN?NavUI";

static bool is_home_top_nav_uri(const std::string &uri) {
  return uri == kHomeTopNavUri || uri == kLegacyHomeTopNavUri;
}

bool handle_uri_boot_common(MonoString* uri, int opt, MonoString* titleIdForBootAction) {
    std::string uri_string = Mono_to_String(uri);
    std::string titleId = titleIdForBootAction ? Mono_to_String(titleIdForBootAction) : "";
    
    LOG_DEBUG("Boot: %s (%s), OPT %i", 
                uri_string.c_str(), 
                !titleId.empty() ? titleId.c_str() : "NULL", 
                opt);
  
    if(uri_string == "MatrixHEN?Cheats") {
      LOG_DEBUG("cheats_shortcut URI detected");
      g_ui.cheats_shortcut_activated = true;
      return true; // Signal to redirect
    }
    else if(uri_string == "MatrixHEN?Cheats_not_open") {
      LOG_DEBUG("cheats_shortcut (not open) URI detected");
      g_ui.cheats_shortcut_activated_not_open = true;
      return true;
    }
    else if (uri_string == "MatrixHEN?DL_UPDATE") {
        LOG_DEBUG("DL_UPDATE URI detected");
        
        return true; // Signal to redirect
    }
    else if (is_home_top_nav_uri(uri_string)) {
      LOG_DEBUG("HomeUI top-nav MatrixHEN URI detected");
      return true;
    }

    return false; // No redirect needed
  }
  
  bool uri_boot_hook(MonoString* uri, int opt, MonoString* titleIdForBootAction) {
    if (!shellui_hooks_are_ready())
      return boot_orig ? boot_orig(uri, opt, titleIdForBootAction) : false;

    if(handle_uri_boot_common(uri, opt, titleIdForBootAction)) {
      return boot_orig(
          mono_string_new(Root_Domain, shellui_debug_settings_toolbox_uri()), opt,
          titleIdForBootAction);
    }

    // On 11.6+, appdb Debug Settings and other deeplinks must avoid the RN screen.
    const std::string original_uri = Mono_to_String(uri);
    const std::string rewritten = shellui_rewrite_debug_settings_route(original_uri);
    if (rewritten != original_uri) {
      LOG_DEBUG("Boot: rewrite debug_settings → old: %s", rewritten.c_str());
      return boot_orig(mono_string_new(Root_Domain, rewritten.c_str()), opt,
                       titleIdForBootAction);
    }

    return boot_orig(uri, opt, titleIdForBootAction);
  }
  
  bool uri_boot_hook_2(MonoString* uri, int opt) {
    if (!shellui_hooks_are_ready())
      return boot_orig_2 ? boot_orig_2(uri, opt) : false;

    const std::string original_uri = Mono_to_String(uri);
    LOG_DEBUG("uri_boot_hook_2: %s, opt: %i", original_uri.c_str(), opt);
    if(handle_uri_boot_common(uri, opt, nullptr)) {
      // Redirect to debug settings (no titleId parameter for older fw).
      return boot_orig_2(
          mono_string_new(Root_Domain,
                          shellui_debug_settings_toolbox_uri_simple()),
          opt);
    }

    const std::string rewritten = shellui_rewrite_debug_settings_route(original_uri);
    if (rewritten != original_uri) {
      LOG_DEBUG("Boot2: rewrite debug_settings → old: %s", rewritten.c_str());
      return boot_orig_2(mono_string_new(Root_Domain, rewritten.c_str()), opt);
    }

    return boot_orig_2(uri, opt);
  }

  GamePadData GetData_hook(int deviceIndex) {
    if (!shellui_hooks_are_ready())
      return GetData ? GetData(deviceIndex) : GamePadData{};

    GamePadData result;
    bool cheas_sc_activated = false;
    bool toolbox_sc_activated = false;
  
    const std::chrono::milliseconds LONG_PRESS_DURATION(1000); // 1 second
  
    // Static variables for Cheats shortcut hold detection
    static bool cheats_pressed = false;
    static std::chrono::steady_clock::time_point cheats_press_start;
    static bool cheats_long_press_triggered = false;
  
    // Static variables for Toolbox shortcut hold detection
    static bool toolbox_pressed = false;
    static std::chrono::steady_clock::time_point toolbox_press_start;
    static bool toolbox_long_press_triggered = false;

  
    result = GetData(deviceIndex);

    // Cheats Shortcut
    if (g_settings.cheats_shortcut_opt != CHEATS_SC_OFF) {
      bool cheats_buttons_held = false;
  
      switch (g_settings.cheats_shortcut_opt) {
      case R3_L3:
        cheats_buttons_held = (result.Buttons & R3) && (result.Buttons & L3);
        break;
      case L2_TRIANGLE:
        cheats_buttons_held = (result.Buttons & L2) && (result.Buttons & Triangle);
        break;
      case LONG_OPTIONS:
        cheats_buttons_held = (result.Buttons & Option);
        break;
      default:
        break;
      }
  
      if (cheats_buttons_held) {
        if (!cheats_pressed) {
          cheats_pressed = true;
          cheats_press_start = std::chrono::steady_clock::now();
          cheats_long_press_triggered = false;
          LOG_DEBUG("Cheats buttons pressed - starting timer");
        } else {
          auto current_time = std::chrono::steady_clock::now();
          auto hold_duration = std::chrono::duration_cast < std::chrono::milliseconds > (
            current_time - cheats_press_start
          );
  
          // Log every 500ms to track progress
          static auto last_log_time = std::chrono::steady_clock::now();
          if (std::chrono::duration_cast < std::chrono::milliseconds > (
              current_time - last_log_time) >= std::chrono::milliseconds(500)) {
              LOG_DEBUG("Cheats buttons held for %lld ms (need %lld ms)",
              hold_duration.count(),
              LONG_PRESS_DURATION.count());
            last_log_time = current_time;
          }
  
          if (hold_duration >= LONG_PRESS_DURATION && !cheats_long_press_triggered) {
            LOG_DEBUG("Cheats long press threshold reached! Duration: %lld ms",
              hold_duration.count());
            cheas_sc_activated = true;
            cheats_long_press_triggered = true;
          }
        }
      } else {
        if (cheats_pressed) {
          auto current_time = std::chrono::steady_clock::now();
          auto hold_duration = std::chrono::duration_cast < std::chrono::milliseconds > (
            current_time - cheats_press_start
          );
          LOG_DEBUG("Cheats buttons released after %lld ms (needed %lld ms)",
            hold_duration.count(),
            LONG_PRESS_DURATION.count());
        }
        cheats_pressed = false;
        cheats_long_press_triggered = false;
      }
  
      if (cheas_sc_activated) {
        LOG_DEBUG("Cheats Shortcut Activated");
        GoToURI("MatrixHEN?Cheats");
        result.Buttons = None; // Clear the Select button to prevent triggering other actions
        cheas_sc_activated = false; // Reset the flag
      }
    }
  
    // Toolbox Shortcut
    if (g_settings.toolbox_shortcut_opt != TOOLBOX_SC_OFF) {
      bool toolbox_buttons_held = false;
  
      switch (g_settings.toolbox_shortcut_opt) {
      case L2_R3:
        toolbox_buttons_held = (result.Buttons & L2) && (result.Buttons & R3);
        break;
      default:
        break;
      }
  
      if (toolbox_buttons_held) {
        if (!toolbox_pressed) {
          toolbox_pressed = true;
          toolbox_press_start = std::chrono::steady_clock::now();
          toolbox_long_press_triggered = false;
        } else {
          auto current_time = std::chrono::steady_clock::now();
          auto hold_duration = std::chrono::duration_cast < std::chrono::milliseconds > (
            current_time - toolbox_press_start
          );
  
          if (hold_duration >= LONG_PRESS_DURATION && !toolbox_long_press_triggered) {
            toolbox_sc_activated = true;
            toolbox_long_press_triggered = true;
          }
        }
      } else {
        toolbox_pressed = false;
        toolbox_long_press_triggered = false;
      }
  
      if (toolbox_sc_activated) {
        LOG_DEBUG("Toolbox Shortcut Activated");
        GoToURI(shellui_debug_settings_toolbox_uri());
        result.Buttons = None; // Clear the Select button to prevent triggering other actions
      }
    }
  
    if (result.Buttons & Option) {
      LOG_DEBUG("Option button pressed");
    }

    /* v1.0-psplay: R3 held 3s while PiP overlay is active → reopen PS Play player */
    {
      static bool r3_pressed = false;
      static std::chrono::steady_clock::time_point r3_start;
      static bool r3_triggered = false;
      const std::chrono::milliseconds R3_HOLD(3000);
      const bool pip_alive = access("/data/ps_play/ppv/state", F_OK) == 0;
      const bool r3_down   = (result.Buttons & R3) != 0;

      if (pip_alive && r3_down) {
        if (!r3_pressed) { r3_pressed=true; r3_start=std::chrono::steady_clock::now(); r3_triggered=false; }
        else {
          auto dur = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-r3_start);
          if (dur >= R3_HOLD && !r3_triggered) {
            r3_triggered = true;
            /* Write the open sentinel - PS Play daemon will bring the app to foreground */
            if (FILE *f = fopen("/data/ps_play/pph/open_app.txt","wb")) { fputs("1\n",f); fclose(f); }
            notify("notify.psplay.pip", "PS Play");
            result.Buttons = GamePadButtons(result.Buttons & ~R3);
          }
        }
      } else { r3_pressed=false; r3_triggered=false; }
    }

    /* v1.0-psplay: PS Play notification panel shortcut
     * Default: TOUCHPAD (single tap) — disabled until user enables from Toolbox.
     * Alternative: L3+R3 or L1+L3 held 1 second. */
    if (g_settings.psplay_panel_shortcut != PSPLAY_PANEL_OFF) {
      auto fire_panel = [&]() {
        if (FILE *f = fopen("/data/ps_play/pph/show_panel.txt", "wb")) {
          fputs("1\n", f); fclose(f);
        }
        const bool pph  = access("/data/ps_play/pph/pph_daemon.pid", F_OK) == 0;
        const bool ppd  = access("/data/ps_play/ppd/state", F_OK) == 0;
        const bool ppbt = access("/data/ps_play/bt/state", F_OK) == 0;
        char msg[256];
        snprintf(msg, sizeof msg, "PS Play  HEN:%s  Musica:%s  BT:%s",
                 pph ? "\xe2\x9c\x93" : "\xe2\x9c\x97",
                 ppd ? "\xe2\x9c\x93" : "\xe2\x9c\x97",
                 ppbt ? "\xe2\x9c\x93" : "\xe2\x9c\x97");
        notify("notify.psplay.panel", msg);
      };

      if (g_settings.psplay_panel_shortcut == PSPLAY_PANEL_TOUCHPAD) {
        /* Touchpad: single tap = service status panel + music controls notification.
         * Sends both the show_panel sentinel and a notification with current music+service state. */
        static bool tp_was_pressed = false;
        const bool tp_now = (result.Buttons & TouchPad) != 0;
        if (tp_now && !tp_was_pressed) {
          fire_panel();
          /* If music is playing, also send transport controls via ppd */
          const bool ppd_on = access("/data/ps_play/ppd/state", F_OK) == 0;
          if (ppd_on) {
            /* Read current track from ppd/now_playing.txt and show a control notification */
            char track[256] = {};
            FILE *np = fopen("/data/ps_play/ppd/now_playing.txt", "rb");
            if (np) { fgets(track, sizeof track, np); fclose(np);
                      for (int _i=0;track[_i];++_i) if(track[_i]<=0x0d){track[_i]=0;break;} }
            char msg[512];
            snprintf(msg, sizeof msg, "%s  [\xe2\x8f\xae prev]  [\xe2\x8f\xaf pause]  [\xe2\x8f\xad next]",
                     track[0] ? track : "Musica in riproduzione");
            notify("notify.psplay.panel", msg);
          }
          result.Buttons = GamePadButtons(result.Buttons & ~TouchPad);
        }
        tp_was_pressed = tp_now;
      } else {
        static bool panel_pressed = false;
        static std::chrono::steady_clock::time_point panel_press_start;
        static bool panel_triggered = false;
        bool panel_held = false;
        switch (g_settings.psplay_panel_shortcut) {
        case PSPLAY_PANEL_L3_R3: panel_held = (result.Buttons & L3) && (result.Buttons & R3); break;
        case PSPLAY_PANEL_L1_L3: panel_held = (result.Buttons & L1) && (result.Buttons & L3); break;
        default: break;
        }
        if (panel_held) {
          if (!panel_pressed) { panel_pressed = true; panel_press_start = std::chrono::steady_clock::now(); panel_triggered = false; }
          else {
            auto dur = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - panel_press_start);
            if (dur >= LONG_PRESS_DURATION && !panel_triggered) {
              panel_triggered = true; fire_panel();
              result.Buttons = GamePadButtons(result.Buttons & ~(L3 | R3 | L1));
            }
          }
        } else { panel_pressed = false; panel_triggered = false; }
      }
    }

    /* v1.0-psplay: PS Play open shortcut
     * Default: Share (Create) held 3 seconds — disabled until user enables from Toolbox.
     * Alternative: L1+R1 held 1 second. */
    if (g_settings.psplay_pip_shortcut != PSPLAY_PIP_OFF) {
      static bool pip_pressed = false;
      static std::chrono::steady_clock::time_point pip_press_start;
      static bool pip_triggered = false;

      /* Share/Create button on PS5 = Select in this enum (512U) */
      const std::chrono::milliseconds SHARE_HOLD(3000);
      bool pip_held = false;
      std::chrono::milliseconds pip_threshold = LONG_PRESS_DURATION;
      switch (g_settings.psplay_pip_shortcut) {
      case PSPLAY_PIP_LONG_SHARE:
        pip_held = (result.Buttons & Select) != 0;
        pip_threshold = SHARE_HOLD;
        break;
      case PSPLAY_PIP_L1_R1:
        pip_held = (result.Buttons & L1) && (result.Buttons & R1);
        pip_threshold = LONG_PRESS_DURATION;
        break;
      default: break;
      }
      if (pip_held) {
        if (!pip_pressed) { pip_pressed = true; pip_press_start = std::chrono::steady_clock::now(); pip_triggered = false; }
        else {
          auto dur = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - pip_press_start);
          if (dur >= pip_threshold && !pip_triggered) {
            pip_triggered = true;
            if (FILE *f = fopen("/data/ps_play/pph/open_app.txt", "wb")) { fputs("1\n", f); fclose(f); }
            notify("notify.psplay.pip", "PS Play");
            result.Buttons = GamePadButtons(result.Buttons & ~(Select | L1 | R1));
          }
        }
      } else { pip_pressed = false; pip_triggered = false; }
    }

    return result;
  }
