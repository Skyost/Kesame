# SPDX-License-Identifier: GPL-3.0-only
# Optional local build for the Fedora 45 kwallet-pam 6.8.4 source. No network
# access, no changes to the distribution's PAM module or other PAM clients.
enable_language(C)
find_path(GCRYPT_INCLUDE_DIR gcrypt.h REQUIRED)
find_library(GCRYPT_LIBRARY NAMES gcrypt libgcrypt.so.20 REQUIRED)
set(source "${KESAME_KWALLET_SOURCE_DIR}/pam_kwallet.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
file(READ "${source}" content)
string(SHA256 original "${content}")
if(NOT original STREQUAL "29a740c155f1ea754822f928ec99fc2e6946ab68737852ea4faf741716ac3dcf")
  message(FATAL_ERROR "Expected the unmodified kwallet-pam 6.8.4 source.")
endif()
# All 14 exit calls in this exact revision run in children of fork(). Do
# not run the lock screen's Qt DBus shutdown handlers in these children.
string(REPLACE " exit(" " _exit(" content "${content}")
string(SHA256 corrected "${content}")
if(NOT corrected STREQUAL "d2f20b7778fa5451456b14b3a402fd7de6339d1e33c25849da77430e9e36033e")
  message(FATAL_ERROR "Unexpected changes in the private kwallet-pam source.")
endif()
file(WRITE "${CMAKE_BINARY_DIR}/pam_kwallet.c" "${content}")
add_library(kesame_kwallet MODULE "${CMAKE_BINARY_DIR}/pam_kwallet.c")
set_target_properties(kesame_kwallet PROPERTIES PREFIX "" OUTPUT_NAME "pam_kwallet5")
target_compile_definitions(kesame_kwallet PRIVATE HAVE_PAM_EXT HAVE_PAM_APPL HAVE_EXPLICIT_BZERO
    KWALLETD_BIN_PATH="/usr/bin/ksecretd" _FORTIFY_SOURCE=3)
target_include_directories(kesame_kwallet PRIVATE "${GCRYPT_INCLUDE_DIR}" "${PAM_INCLUDE_DIR}")
target_compile_options(kesame_kwallet PRIVATE -Wall -Wformat=2 -Werror=format-security
    -fstack-protector-strong -fstack-clash-protection)
target_link_libraries(kesame_kwallet PRIVATE "${PAM_LIBRARY}" "${GCRYPT_LIBRARY}")
target_link_options(kesame_kwallet PRIVATE -Wl,-z,relro,-z,now,-z,defs)
set(wallet_module "${CMAKE_INSTALL_FULL_LIBDIR}/kesame/pam_kwallet5.so")
set(test_wallet_module "/test-wallet.so")
set(sandbox_backend "$<TARGET_FILE:kesame_kwallet>")
install(TARGETS kesame_kwallet LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/kesame")
install(FILES "${KESAME_KWALLET_SOURCE_DIR}/LICENSES/LGPL-2.1-or-later.txt"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/kesame")
# Bind this local workaround to the installed vendor build. If the vendor
# file changes, require a fresh compatibility check before using it again.
file(WRITE "${CMAKE_BINARY_DIR}/private-backend" "${wallet_module}\n${vendor_hash}\n")
install(FILES "${CMAKE_BINARY_DIR}/private-backend" DESTINATION "${CMAKE_INSTALL_DATADIR}/kesame")
