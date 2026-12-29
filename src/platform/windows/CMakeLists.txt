configure_file(winres.rc.in winres.rc @ONLY)

target_sources(dosbox PRIVATE 
    ${CMAKE_CURRENT_BINARY_DIR}/winres.rc
    dosbox.manifest
)

# The helper names archive members in the same code page as the engine
# (ada-po0p).
target_sources(dosbox_archive_helper PRIVATE dosbox.manifest)

if (OPT_TESTS)
    target_sources(dosbox_tests PRIVATE dosbox.manifest)
endif()