#pragma once
/* v9.74: the running version, compared at start with <install folder>/assets/app_version.txt (the patch_vXXX_z_version script updates it) */
#define PSPLAY_VERSION "1.005 RC"
/* v1.005: build number, bumped automatically by tools/bump_build.sh before every build (so each build is identifiable) */
#define PSPLAY_BUILD 106
#define PP_STR2(x) #x
#define PP_STR(x) PP_STR2(x)
/* v1.005: full version string with the build number, for EVERY place that shows the version to the user, so each build
 * is visibly distinct (not just the home screen). Use this instead of PSPLAY_VERSION for any on-screen version text. */
#define PSPLAY_VERSION_FULL PSPLAY_VERSION " build " PP_STR(PSPLAY_BUILD)
