# Its own library: the archive reader logs through it and may link nothing
# of dosboxcommon.
add_library(exitlog STATIC exit_log.cpp)
target_link_libraries(exitlog PUBLIC project_headers augra-log)

target_sources(dosboxcommon PRIVATE
  ansi_code_markup.cpp
  child_process.cpp
  console.cpp
  cross.cpp
  dos_rwops.cpp
  fs_utils.cpp
  help_util.cpp
  home_folders.cpp
  host_browser.cpp
  host_locale.cpp
  image_decoder.cpp
  iso_locale_codes.cpp
  log_signals.cpp
  messages_adjust.cpp
  messages_po_entry.cpp
  rwqueue.cpp
  support.cpp
  unicode.cpp
  unicode_encodings.cpp
  video.cpp
)

if (DOSBOX_PLATFORM_WINDOWS)
  # Windows-only filesystem helpers and locale detection
  target_sources(dosboxcommon PRIVATE
    child_process_win32.cpp
    fs_utils_win32.cpp
    host_locale_win32.cpp
  )
  # Shlwapi needed for PathFileExistsW, Ole32 for CoTaskMemFree
  target_link_libraries(dosboxcommon PRIVATE Shlwapi Ole32)

elseif (DOSBOX_PLATFORM_MACOS)
  # POSIX-compatible filesystem helpers
  target_sources(dosboxcommon PRIVATE fs_utils_posix.cpp)

  # macOS-only locale detection
  target_sources(dosboxcommon PRIVATE host_locale_macos.cpp)

elseif (DOSBOX_PLATFORM_LINUX OR DOSBOX_PLATFORM_BSD)
  # POSIX-compatible filesystem helpers
  target_sources(dosboxcommon PRIVATE fs_utils_posix.cpp)

  # Linux and BSD-compatible locale detection
  target_sources(dosboxcommon PRIVATE host_locale_linux.cpp)

endif()

target_sources(dosbox PRIVATE messages.cpp)

if (OPT_TESTS)
  target_sources(dosbox_tests PRIVATE messages_stubs.cpp)
endif()

target_include_directories(dosboxcommon SYSTEM PRIVATE ../../vendor/include)
target_link_libraries(dosboxcommon PRIVATE whereami)

