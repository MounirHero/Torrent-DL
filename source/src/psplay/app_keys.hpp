// PS Play v10.02 - the PS Play developer apps registered by the author (October 2026). Used when the user has not
// entered keys of their own (a key saved in /data/ps_play/config always wins). Client ids of PKCE / device apps are
// public by design; the Google "desktop app" secret and the Last.fm shared secret are not confidential for installed
// apps either (both services treat them as visible in the binary).
#pragma once

namespace psplay
{
namespace keys
{
static const char *kTraktClientId = "MJBIfngkiTTBJ1r0Tt6eq20QdK6814dHZtzutK97Swo"; // Trakt, PKCE (no secret issued)
static const char *kSimklClientId = "82ce2257087fa1671be2f24d5c91c904931a783bde20dab86e97b2cc5f8130c5"; // Simkl AUTH V2, device code
static const char *kGoogleClientId = "46922073057-i4pj4u5707jphf8loklhoqrvb8b09mkh.apps.googleusercontent.com"; // Google, desktop app
static const char *kGoogleClientSecret = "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";
static const char *kDropboxAppKey = "d0tcvs5az9yi0jn"; // Dropbox, PKCE
static const char *kAniListClientId = "54815"; // AniList, implicit grant (token shown on anilist.co/api/v2/oauth/pin)
static const char *kJamendoClientId = "18768e00";
static const char *kUnsplashAccessKey = "im9aBOGmEpVcP7wnmn38Hb6E2k8ETO1NZZCNfV2_qSA"; // Unsplash (demo: 50 requests/hour)
static const char *kLastfmApiKey = "5c6da831a651128daf458b526fd41820";
static const char *kLastfmSecret = "c7f0e50fdd176b07729996e6f0696a0c";
// v10.03: PS Play's Microsoft app for OneDrive (device code, personal accounts). Empty = the user is asked for one.
static const char *kOneDriveClientId = "0920b028-b75e-40d1-84f9-fbe5f20bc0be"; // PS Play 3.0 app (public client)
} // namespace keys
} // namespace psplay
