cmake_minimum_required (VERSION 3.20)

project("MatrixHEN")

set(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(OnionTarget)
get_filename_component(MATRIXHEN_ROOT "${PROJECT_ROOT}/.." ABSOLUTE)
set(MATRIXHEN_THIRD_PARTY_DIR "${MATRIXHEN_ROOT}/third_party" CACHE PATH
	"Third-party dependency source directory")
set(MATRIXHEN_COMMON_DIR "${PROJECT_ROOT}/common")
set(MATRIXHEN_PS5_STUB_DIR "${PROJECT_ROOT}/platform/ps5/stubs")
set(MATRIXHEN_CORE_SOURCE_DIR "${MATRIXHEN_THIRD_PARTY_DIR}/kstuff-a53"
	CACHE PATH "Vendored kstuff+A53/PPR+BackPork source directory")
set(MATRIXHEN_CORE_ELF "${CMAKE_BINARY_DIR}/vendor/matrixcore/kstuff.elf"
	CACHE FILEPATH "Locally built MatrixCore ELF embedded by the bootstrapper")
set(MATRIXHEN_AUTOMOUNT_SOURCE_DIR
	"${MATRIXHEN_THIRD_PARTY_DIR}/shadowmountplus"
	CACHE PATH "Vendored ShadowMountPlus source directory")
set(MATRIXHEN_AUTOMOUNT_ELF
	"${CMAKE_BINARY_DIR}/vendor/automount/matrixhen_automount.elf"
	CACHE FILEPATH "Locally built MatrixHEN Automount ELF embedded by the bootstrapper")
set(MATRIXHEN_HYPERVISOR_SOURCE_DIR
	"${MATRIXHEN_THIRD_PARTY_DIR}/byepervisor-reborn"
	CACHE PATH "Vendored Byepervisor Reborn source directory")
set(MATRIXHEN_HYPERVISOR_ELF
	"${CMAKE_BINARY_DIR}/vendor/hypervisor/matrixhen_hypervisor.elf"
	CACHE FILEPATH "Locally built hypervisor stage embedded by the bootstrapper")
set(MATRIXHEN_HYPERVISOR_5XX_SOURCE_DIR
	"${MATRIXHEN_THIRD_PARTY_DIR}/bypervisor-5xx"
	CACHE PATH "Vendored 5.xx Byepervisor source directory")
set(MATRIXHEN_HYPERVISOR_5XX_ELF
	"${CMAKE_BINARY_DIR}/vendor/hypervisor-5xx/matrixhen_hypervisor_5xx.elf"
	CACHE FILEPATH "Locally built 5.xx hypervisor stage embedded by the bootstrapper")
set(MATRIXHEN_LEGACY_HEN_SOURCE_DIR
	"${MATRIXHEN_THIRD_PARTY_DIR}/ps5-hen-dev"
	CACHE PATH "Vendored legacy PS5 HEN source directory")
set(MATRIXHEN_LEGACY_HEN_ELF
	"${CMAKE_BINARY_DIR}/vendor/legacy-hen/matrixhen_legacy_hen.elf"
	CACHE FILEPATH "Locally built legacy HEN stage embedded by the bootstrapper")
set(MATRIXHEN_PLUGIN_SDK_SOURCE_DIR
	"${MATRIXHEN_THIRD_PARTY_DIR}/matrixhen-plugin-sdk"
	CACHE PATH "Vendored MatrixHEN plugin client runtime source directory")
set(MATRIXHEN_MATRIXDPI_SOURCE_DIR
	"${MATRIXHEN_THIRD_PARTY_DIR}/matrixdpi"
	CACHE PATH "Vendored MatrixDPI source directory")
set(MATRIXHEN_MATRIXDPI_ELF
	"${CMAKE_BINARY_DIR}/bin/matrixdpi.elf"
	CACHE FILEPATH "Source-built MatrixDPI ELF embedded by the bootstrapper")
set(MATRIXHEN_LINUX_SOURCE_DIR
	"${MATRIXHEN_THIRD_PARTY_DIR}/matrixlinux"
	CACHE PATH "Vendored MatrixLinux/pLinux5-NG source directory")
set(MATRIXHEN_LINUX_ELF
	"${CMAKE_BINARY_DIR}/vendor/matrixlinux/matrixlinux.elf"
	CACHE FILEPATH "Source-built MatrixLinux ELF embedded by the bootstrapper")
set(MATRIXHEN_GENERATED_INCLUDE_DIR "${CMAKE_BINARY_DIR}/generated/include")
set(MATRIXHEN_VERSION_HEADER
	"${MATRIXHEN_GENERATED_INCLUDE_DIR}/onion/version.h")

# MatrixCore is always built from the vendored source.  No release ELF is
# downloaded and no runtime override is accepted by the bootstrapper.
file(GLOB_RECURSE MATRIXHEN_CORE_INPUTS CONFIGURE_DEPENDS
	"${MATRIXHEN_CORE_SOURCE_DIR}/lib/*"
	"${MATRIXHEN_CORE_SOURCE_DIR}/prosper0gdb/*"
	"${MATRIXHEN_CORE_SOURCE_DIR}/ps5-kstuff/*"
	"${MATRIXHEN_CORE_SOURCE_DIR}/ps5-kstuff-ldr/*")
add_custom_command(
	OUTPUT "${MATRIXHEN_CORE_ELF}"
	COMMAND "${MATRIXHEN_ROOT}/scripts/build_matrixcore.sh"
		"${MATRIXHEN_CORE_SOURCE_DIR}" "${MATRIXHEN_CORE_ELF}"
	DEPENDS "${MATRIXHEN_ROOT}/scripts/build_matrixcore.sh"
		"${MATRIXHEN_ROOT}/source/include/onion/firmware_capabilities.h"
		"${MATRIXHEN_ROOT}/source/include/onion/ready.h"
		"${MATRIXHEN_ROOT}/source/include/onion/system_tmp.h"
		${MATRIXHEN_CORE_INPUTS}
	COMMENT "Building embedded MatrixCore from vendored kstuff-a53 source"
	VERBATIM
)
add_custom_target(matrixcore_payload DEPENDS "${MATRIXHEN_CORE_ELF}")

file(GLOB_RECURSE MATRIXHEN_AUTOMOUNT_INPUTS CONFIGURE_DEPENDS
	"${MATRIXHEN_AUTOMOUNT_SOURCE_DIR}/Makefile"
	"${MATRIXHEN_AUTOMOUNT_SOURCE_DIR}/config.ini.example"
	"${MATRIXHEN_AUTOMOUNT_SOURCE_DIR}/assets/*"
	"${MATRIXHEN_AUTOMOUNT_SOURCE_DIR}/include/*"
	"${MATRIXHEN_AUTOMOUNT_SOURCE_DIR}/src/*"
	"${MATRIXHEN_AUTOMOUNT_SOURCE_DIR}/web/*")
list(FILTER MATRIXHEN_AUTOMOUNT_INPUTS EXCLUDE REGEX
	"/src/(notify_icon_asset|config_ini_example_asset|web_index_asset|shell_icon_param_asset)\\.c$")
add_custom_command(
	OUTPUT "${MATRIXHEN_AUTOMOUNT_ELF}"
	COMMAND "${MATRIXHEN_ROOT}/scripts/build_automount.sh"
		"${MATRIXHEN_AUTOMOUNT_SOURCE_DIR}" "${MATRIXHEN_AUTOMOUNT_ELF}"
	DEPENDS "${MATRIXHEN_ROOT}/scripts/build_automount.sh"
		${MATRIXHEN_AUTOMOUNT_INPUTS}
	COMMENT "Building embedded MatrixHEN Automount from ShadowMountPlus source"
	VERBATIM
)
add_custom_target(automount_payload DEPENDS "${MATRIXHEN_AUTOMOUNT_ELF}")

file(GLOB_RECURSE MATRIXHEN_HYPERVISOR_INPUTS CONFIGURE_DEPENDS
	"${MATRIXHEN_HYPERVISOR_SOURCE_DIR}/Makefile"
	"${MATRIXHEN_HYPERVISOR_SOURCE_DIR}/*.c"
	"${MATRIXHEN_HYPERVISOR_SOURCE_DIR}/*.h"
	"${MATRIXHEN_HYPERVISOR_SOURCE_DIR}/*.S"
	"${MATRIXHEN_HYPERVISOR_SOURCE_DIR}/*.ld"
	"${MATRIXHEN_HYPERVISOR_SOURCE_DIR}/*.sh")
add_custom_command(
	OUTPUT "${MATRIXHEN_HYPERVISOR_ELF}"
	COMMAND "${MATRIXHEN_ROOT}/scripts/build_hypervisor.sh"
		"${MATRIXHEN_HYPERVISOR_SOURCE_DIR}" "${MATRIXHEN_HYPERVISOR_ELF}"
	DEPENDS "${MATRIXHEN_ROOT}/scripts/build_hypervisor.sh"
		${MATRIXHEN_HYPERVISOR_INPUTS}
	COMMENT "Building embedded MatrixHEN hypervisor stage from Byepervisor source"
	VERBATIM
)
add_custom_target(hypervisor_payload DEPENDS "${MATRIXHEN_HYPERVISOR_ELF}")

file(GLOB_RECURSE MATRIXHEN_HYPERVISOR_5XX_INPUTS CONFIGURE_DEPENDS
	"${MATRIXHEN_HYPERVISOR_5XX_SOURCE_DIR}/Makefile"
	"${MATRIXHEN_HYPERVISOR_5XX_SOURCE_DIR}/*.c"
	"${MATRIXHEN_HYPERVISOR_5XX_SOURCE_DIR}/*.h")
add_custom_command(
	OUTPUT "${MATRIXHEN_HYPERVISOR_5XX_ELF}"
	COMMAND "${MATRIXHEN_ROOT}/scripts/build_hypervisor_5xx.sh"
		"${MATRIXHEN_HYPERVISOR_5XX_SOURCE_DIR}" "${MATRIXHEN_HYPERVISOR_5XX_ELF}"
	DEPENDS "${MATRIXHEN_ROOT}/scripts/build_hypervisor_5xx.sh"
		${MATRIXHEN_HYPERVISOR_5XX_INPUTS}
	COMMENT "Building embedded MatrixHEN 5.xx hypervisor stage from Byepervisor source"
	VERBATIM
)
add_custom_target(hypervisor_5xx_payload DEPENDS "${MATRIXHEN_HYPERVISOR_5XX_ELF}")

file(GLOB_RECURSE MATRIXHEN_LEGACY_HEN_INPUTS CONFIGURE_DEPENDS
	"${MATRIXHEN_LEGACY_HEN_SOURCE_DIR}/Makefile"
	"${MATRIXHEN_LEGACY_HEN_SOURCE_DIR}/*.c"
	"${MATRIXHEN_LEGACY_HEN_SOURCE_DIR}/*.cpp"
	"${MATRIXHEN_LEGACY_HEN_SOURCE_DIR}/*.h"
	"${MATRIXHEN_LEGACY_HEN_SOURCE_DIR}/*.S"
	"${MATRIXHEN_LEGACY_HEN_SOURCE_DIR}/*.s"
	"${MATRIXHEN_LEGACY_HEN_SOURCE_DIR}/*.x")
add_custom_command(
	OUTPUT "${MATRIXHEN_LEGACY_HEN_ELF}"
	COMMAND "${MATRIXHEN_ROOT}/scripts/build_legacy_hen.sh"
		"${MATRIXHEN_LEGACY_HEN_SOURCE_DIR}" "${MATRIXHEN_LEGACY_HEN_ELF}"
	DEPENDS "${MATRIXHEN_ROOT}/scripts/build_legacy_hen.sh"
		${MATRIXHEN_LEGACY_HEN_INPUTS}
	COMMENT "Building embedded MatrixHEN legacy HEN stage from ps5-hen source"
	VERBATIM
)
add_custom_target(legacy_hen_payload DEPENDS "${MATRIXHEN_LEGACY_HEN_ELF}")

file(GLOB_RECURSE MATRIXHEN_LINUX_INPUTS CONFIGURE_DEPENDS
	"${MATRIXHEN_LINUX_SOURCE_DIR}/Makefile"
	"${MATRIXHEN_LINUX_SOURCE_DIR}/*.c"
	"${MATRIXHEN_LINUX_SOURCE_DIR}/*.h"
	"${MATRIXHEN_LINUX_SOURCE_DIR}/*.S"
	"${MATRIXHEN_LINUX_SOURCE_DIR}/*.ld"
	"${MATRIXHEN_LINUX_SOURCE_DIR}/*.py")
list(FILTER MATRIXHEN_LINUX_INPUTS EXCLUDE REGEX
	"/shellcode_(0607|hv|kernel|break_hv|hv_boot|hv_takeover)/(shellcode_0607|shellcode_hv|shellcode_kernel|break_hv|hv_boot|takeover)\\.h$")
add_custom_command(
	OUTPUT "${MATRIXHEN_LINUX_ELF}"
	COMMAND "${MATRIXHEN_ROOT}/scripts/build_matrixlinux.sh"
		"${MATRIXHEN_LINUX_SOURCE_DIR}" "${MATRIXHEN_LINUX_ELF}"
	DEPENDS "${MATRIXHEN_ROOT}/scripts/build_matrixlinux.sh"
		${MATRIXHEN_LINUX_INPUTS}
	COMMENT "Building embedded MatrixLinux from vendored pLinux5-NG source"
	VERBATIM
)
add_custom_target(matrixlinux_payload DEPENDS "${MATRIXHEN_LINUX_ELF}")

# Re-evaluate Git state on every build. The script preserves the header mtime
# when the version is unchanged, so incremental compilation remains cheap.
add_custom_target(matrixhen_version
	COMMAND "${CMAKE_COMMAND}"
		"-DREPO_ROOT=${MATRIXHEN_ROOT}"
		"-DOUTPUT_FILE=${MATRIXHEN_VERSION_HEADER}"
		-P "${PROJECT_ROOT}/cmake/GenerateVersionHeader.cmake"
	BYPRODUCTS "${MATRIXHEN_VERSION_HEADER}"
	COMMENT "Generating MatrixHEN build version"
	VERBATIM
)

# ---------------------------------------------------------------------------
# Artifact layout
#   ${CMAKE_BINARY_DIR}/bin  — ELFs (daemon, util, bootstrapper, MatrixHEN, …)
#   ${CMAKE_BINARY_DIR}/lib  — built static libs (libonion_*, …)
# PS5 system-library stubs stay under source/platform/ps5/stubs.
#
# Default scripts/build.sh uses -B <repo>/build so products land at repo/build/.
# ---------------------------------------------------------------------------
set(MATRIXHEN_OUT_BIN "${CMAKE_BINARY_DIR}/bin" CACHE PATH "ELF output directory")
set(MATRIXHEN_OUT_LIB "${CMAKE_BINARY_DIR}/lib" CACHE PATH "Built static-lib output directory")

file(MAKE_DIRECTORY "${MATRIXHEN_OUT_BIN}" "${MATRIXHEN_OUT_LIB}")

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${MATRIXHEN_OUT_BIN})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${MATRIXHEN_OUT_LIB})
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${MATRIXHEN_OUT_LIB})

include_directories(BEFORE "${MATRIXHEN_GENERATED_INCLUDE_DIR}")
# First-party shared contracts — not SYSTEM, so warnings in them are visible.
include_directories("${PROJECT_ROOT}/include")
include_directories(SYSTEM "${PS5_PAYLOAD_SDK}")
include_directories(SYSTEM "${PS5_PAYLOAD_SDK}/include")

# Built libraries first, then PS5 system stubs.
link_directories("${MATRIXHEN_OUT_LIB}" "${MATRIXHEN_PS5_STUB_DIR}")

# MatrixDPI is built from its GPL source and the pinned client runtime. The
# resulting ELF is an internal bootstrapper input; no runtime plugin file is
# downloaded or required under /data/MatrixHEN/plugins.
add_subdirectory(
	"${MATRIXHEN_PLUGIN_SDK_SOURCE_DIR}"
	"${CMAKE_BINARY_DIR}/vendor/matrixhen-plugin-sdk"
	EXCLUDE_FROM_ALL)
add_subdirectory(
	"${MATRIXHEN_MATRIXDPI_SOURCE_DIR}"
	"${CMAKE_BINARY_DIR}/vendor/matrixdpi")

add_subdirectory(libhijacker)
add_subdirectory(libNidResolver)
# add_subdirectory(libRPI)
# libSelfDecryptor removed from MatrixHEN.
# Shared proc/ucred before NineS (inject path links these symbols).
add_subdirectory(libonion_proc)
add_subdirectory(libonion_fps)
add_subdirectory(libonion_platform)
add_subdirectory(libonion_payload)
add_subdirectory(libonion_conflict)
add_subdirectory(libonion_ipc)
add_subdirectory(libonion_settings)
add_subdirectory(libonion_detour)
add_subdirectory(libonion_ready)
add_subdirectory(libonion_lifecycle)
add_subdirectory(libonion_plugin_ui)
add_subdirectory(libonion_plugin_bridge)
add_subdirectory(libonion_plugin_session)
add_subdirectory(libonion_plugin_manager)
# Shared ptrace + ELF inject (authid elevated once at inject entry, not per syscall).
add_subdirectory(libonion_elfldr)
add_subdirectory(libonion_sprx)
add_subdirectory(onion_elfldr_server)
add_subdirectory(libNineS)
add_subdirectory(shellui)
add_subdirectory(util)
add_subdirectory(daemon)
add_subdirectory(bootstrapper)
add_subdirectory(unpacker)
