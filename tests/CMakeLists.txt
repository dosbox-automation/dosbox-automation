# Tests support

# If we're compiling with GCC on BSD systems, build GTest from source instead of
# using the system-provided package because it's typically built with the base
# Clang/libc++ toolchain, which fails to link (detected on GhostBSD + GCC 16.x).

if (DOSBOX_IS_BSD_GCC)
  option(DOSBOX_ALLOW_SOURCE_DOWNLOAD
    "Allow CMake to download GoogleTest source (recommended on BSD+GCC, where the system package's ABI is often incompatible)"
    OFF)

  if (DOSBOX_ALLOW_SOURCE_DOWNLOAD)
    message(STATUS "BSD + GCC detected: vendoring GoogleTest to match compiler ABI")

    include(FetchContent)
    FetchContent_Declare(
      googletest
      URL https://github.com/google/googletest/releases/download/v1.18.0/googletest-1.18.0.tar.gz
      URL_HASH SHA256=6e3191c1455468b3fc35a417fb565c1c5071aee1b7e7f85e30cf48a98d37d8b5
    )
    set(INSTALL_GTEST OFF)
    set(BUILD_GMOCK ON)
    set(BUILD_SHARED_LIBS OFF)
    FetchContent_MakeAvailable(googletest)
    unset(BUILD_SHARED_LIBS)

  else()
    message(WARNING
      "BSD + GCC detected: the system GoogleTest package is often built with "
      "the base Clang/libc++ toolchain and may fail to link against GCC. "
      "Falling back to find_package(GTest) anyway; re-run with "
      "-DDOSBOX_ALLOW_SOURCE_DOWNLOAD=ON to vendor a matching build instead.")

    find_package(GTest REQUIRED)
  endif()

else()
  find_package(GTest REQUIRED)
endif()


add_executable(dosbox_tests
    ansi_code_markup_tests.cpp
    archive_activity_tests.cpp
    archive_cache_tests.cpp
    archive_chain_tests.cpp
    archive_entry_names_tests.cpp
    archive_cp437_tests.cpp
    archive_cue_rewrite_tests.cpp
    archive_exclusive_file_tests.cpp
    archive_helper_client_tests.cpp
    archive_helper_protocol_tests.cpp
    archive_images_tests.cpp
    archive_identity_tests.cpp
    archive_isz_tests.cpp
    archive_legacy_zip_tests.cpp
    archive_lock_tests.cpp
    archive_management_tests.cpp
    archive_member_path_tests.cpp
    archive_random_name_tests.cpp
    archive_reader_tests.cpp
    archive_window_tests.cpp
    config_program_tests.cpp
    config_text_tests.cpp
    archive_toml_tests.cpp
    archive_tree_tests.cpp
    archive_zip_central_directory_tests.cpp
    autoexec_archive_tests.cpp
    doskey_tests.cpp
    head_sniff_tests.cpp
    rar4_headers_tests.cpp
    sidecar_locator_tests.cpp
    sidecar_record_tests.cpp
    batch_file_tests.cpp
    bda_cursor_type_tests.cpp
    vga_text_panning_tests.cpp
    vga_dac_pel_mask_tests.cpp
    vga_mode_switch_tests.cpp
    bit_view_tests.cpp
    bitops_tests.cpp
    cache_dir_tests.cpp
    cd_companion_tests.cpp
    cdrom_image_tests.cpp
    child_process_tests.cpp
    cmd_move_tests.cpp
    dos_names_tests.cpp
    drive_archive_tests.cpp
    drive_search_slots_tests.cpp
    drive_union_tests.cpp
    command_line_tests.cpp
    config_help_tests.cpp
    dos_fcb_io_tests.cpp
    dos_files_tests.cpp
    dos_int21_subfunction_tests.cpp
    dos_settings_tests.cpp
    dos_io_delay_tests.cpp
    dos_keyboard_layout_setting_tests.cpp
    dos_memory_struct_tests.cpp
    dos_psp_environment_tests.cpp
    dos_runtime_settings_tests.cpp
    dosbox_test_fixture.h
    drive_swap_tests.cpp
    drives_tests.cpp
    floppy_image_tests.cpp
    fraction_tests.cpp
    fs_utils_tests.cpp
    fs_utf8_shortname_tests.cpp
    gus_dma_tests.cpp
    hardware_audio_gus_tests.cpp
    hardware_network_ipx_tests.cpp
    serial_loopback_tests.cpp
    i8042_wide_read_tests.cpp
    int10_modes_tests.cpp
    ipx_setting_tests.cpp
    joystick_reinit_tests.cpp
    label_tests.cpp
    language_territory_tests.cpp
    math_utils_tests.cpp
    messages_adjust_tests.cpp
    mixer_tests.cpp
    mode_symbolic_tests.cpp
    archive_chooser_tests.cpp
    package_autoexec_tests.cpp
    package_runtime_tests.cpp
    package_start_tests.cpp
    package_profile_tests.cpp
    menu_session_tests.cpp
    mount_archive_tests.cpp
    mount_run_tests.cpp
    mount_tests.cpp
    ne2000_tests.cpp
    path_command_tests.cpp
    port_containers_tests.cpp
    prompt_command_tests.cpp
    program_append_tests.cpp
    program_join_tests.cpp
    program_mixer_tests.cpp
    rect_tests.cpp
    rgb_tests.cpp
    ring_buffer_tests.cpp
    rwqueue_tests.cpp
    shader_common_tests.cpp
    shader_pragma_parser_tests.cpp
    shell_args_tests.cpp
    shell_banner_tests.cpp
    shell_cmds_tests.cpp
    shell_history_tests.cpp
    shell_redirection_tests.cpp
    string_utils_tests.cpp
    # stubs.cpp
    support_tests.cpp
    dynlib_tests.cpp
    engine_files_hidden_tests.cpp
    drive_local_host_names_tests.cpp
    exit_log_tests.cpp
    log_signals_tests.cpp
    test_home.cpp
    test_home.h
    test_home_tests.cpp
    test_temp_dir.h
    test_temp_dir_tests.cpp
    truetype_character_block_tests.cpp
    truetype_tests.cpp
    unicode_tests.cpp
    volume_label_tests.cpp
    webserver_auth_tests.cpp
    capture_audio_tests.cpp
    image_capturer_tests.cpp
    conf_anchor_tests.cpp
    host_only_tests.cpp
    webserver_bridge_tests.cpp
    webserver_tools_tests.cpp
    webserver_tool_launch_tests.cpp
    host_browser_tests.cpp
    home_folders_tests.cpp
    host_layout_table_tests.cpp
    docs_location_tests.cpp
    osd_tests.cpp
    mount_policy_tests.cpp
    mount_policy_system_paths_tests.cpp
    lua_engine_tests.cpp
    lua_coroutine_tests.cpp
    lua_api_tests.cpp
    script_validator_tests.cpp
    text_input_tests.cpp
    timer_gate_tests.cpp
    host_path_words_tests.cpp
    webserver_mem_search_tests.cpp
    webserver_freeze_tests.cpp
    webserver_request_json_tests.cpp
    guest_memory_tests.cpp
    webserver_memory_paging_tests.cpp
    guest_memory_callers_tests.cpp
    expected_tests.cpp
    archive_iso_names_tests.cpp
    archive_cd_track_tests.cpp
    webserver_dos_map_tests.cpp
    webserver_io_port_tests.cpp
    webserver_cpu_write_tests.cpp
    webserver_frame_tap_tests.cpp
    multi_prefix_tests.cpp
    one_process_hint.cpp
    one_process_hint_tests.cpp
    zmbv_tests.cpp
    render_scale_tests.cpp
    sdl_renderer_tests.cpp
    truetype_freetype_tests.cpp
    cross_tests.cpp
)

# Disable some warnings for deliberately flawed test cases
if (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU" AND NOT MSVC)
    target_compile_options(dosbox_tests PRIVATE
        "-Wno-effc++"
        "-Wno-gnu-zero-variadic-macro-arguments"
    )
    # Clang does not support -Wno-format-overflow
    if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(dosbox_tests PRIVATE
            "-Wno-format-overflow"
        )
    endif()
endif()

target_link_libraries(dosbox_tests PRIVATE
    GTest::gmock_main
    dosboxcommon
    exitlog
    lua
    nlohmann_json::nlohmann_json
    SDL3::Headers
    Freetype::Freetype
    ${ZMBV_ZLIB_TARGET}
)

# The helper client tests spawn the real helper binary.
add_dependencies(dosbox_tests dosbox_archive_helper)
target_compile_definitions(dosbox_tests PRIVATE
    DOSBOX_ARCHIVE_HELPER_PATH="$<TARGET_FILE:dosbox_archive_helper>"
)

if (DOSBOX_IS_BSD_GCC)
    target_link_options(dosbox_tests PRIVATE -static-libstdc++ -static-libgcc)
endif()

# %TEMP% is on the Windows mount denylist, so the mount suites keep their
# fixtures in the build tree there (ada-925x)
if (WIN32)
    target_compile_definitions(dosbox_tests PRIVATE
        DOSBOX_TEST_SCRATCH_DIR="${CMAKE_BINARY_DIR}/test-scratch"
    )
endif()

include(GoogleTest)

# `DISCOVERY_MODE PRE_TEST` is needed for local builds on macOS for test
# discovery to work, otherwise the build will just fail with an error.
#
# Probably related to:
# https://gitlab.kitware.com/cmake/cmake/-/issues/21845
#
gtest_discover_tests(
  dosbox_tests WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
  DISCOVERY_MODE PRE_TEST
  DISCOVERY_TIMEOUT 60
  TEST_FILTER "-SdlRendererOffscreenTest.*"
)

# Mesa's EGL frames carry no frame pointers, so LSan matches the suppression
# only with the slow unwinder; it is slow, so only this suite gets it.
add_test(
  NAME SdlRendererOffscreenTest
  COMMAND dosbox_tests --gtest_filter=SdlRendererOffscreenTest.*
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(SdlRendererOffscreenTest PROPERTIES ENVIRONMENT
  "ASAN_OPTIONS=fast_unwind_on_malloc=0;LSAN_OPTIONS=suppressions=${CMAKE_SOURCE_DIR}/tests/lsan.supp"
)
