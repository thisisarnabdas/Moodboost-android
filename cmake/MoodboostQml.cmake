# SPDX-License-Identifier: GPL-3.0-or-later
# Helpers for the (byte-identical, do-not-touch) Android QML module.
#
# The Android UI is a flat qml/ directory registered as URI
# MoodboostAndroid; Main.qml imports it as `import MoodboostAndroid`.
# Resource aliases must therefore be the bare file names (Main.qml,
# Theme.qml, ...), not qml/Main.qml. This helper only sets alias
# properties -- it never edits, moves or regenerates a .qml file.
include_guard(GLOBAL)

function(moodboost_alias_qml_files)
    foreach(qml_file IN LISTS ARGN)
        get_filename_component(qml_alias "${qml_file}" NAME)
        set_source_files_properties("${qml_file}" PROPERTIES
            QT_RESOURCE_ALIAS "${qml_alias}")
    endforeach()
endfunction()

# Resource compression policy for qt_add_resources() call sites.
# rcc's default --threshold 70 only compresses a file when >70% is saved,
# leaving most JSON embedded raw in the app .so. --threshold 10 compresses
# anything saving >10%; Qt decompresses transparently on read. On desktop
# this stored the 1,280,056 B ChatGuard asset as 898,290 B (zstd, rcc's
# default algorithm when built with zstd support, as Qt 6.12 is); the
# bundled Android JSON (~82 KB raw) compresses to roughly a third.
# Trade-off: a one-time decompress on first read of each resource, in
# exchange for permanently smaller APK / install size / page faults.
# Do not use this for already-compressed payloads (PNG logo): rcc stores
# them raw when compression does not pay, which the threshold handles.
set(MOODBOOST_RESOURCE_OPTIONS --threshold 10)
