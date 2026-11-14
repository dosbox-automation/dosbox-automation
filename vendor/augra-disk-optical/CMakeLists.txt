# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#

# The cue sheet parser and track ranges of augra-disk, unchanged (README.md).
add_library(augra-disk-optical STATIC
  optical/cue_parser.cpp
  optical/bin_reader.cpp
)
target_include_directories(augra-disk-optical SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
disable_warnings(augra-disk-optical)
