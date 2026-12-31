# Uruchamiane przy każdym budowaniu: zapisuje wersję, commit i czas do nagłówka.
execute_process (COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY "${SOURCE_DIR}" OUTPUT_VARIABLE commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process (COMMAND git status --porcelain --untracked-files=no
    WORKING_DIRECTORY "${SOURCE_DIR}" OUTPUT_VARIABLE changes OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

if (NOT commit)
    set (commit "bez gita")
elseif (changes)
    string (APPEND commit "+zmiany")
endif()

string (TIMESTAMP built "%Y-%m-%d %H:%M")
file (WRITE "${OUTPUT}" "#pragma once\n#define LOOPER_BUILD_INFO \"v${VERSION} | ${commit} | ${built}\"\n")
