# Shared by the just plug-ins: edit justAudio/shared/cmake/SuiteCli.cmake, then run python3 shared/sync.py.
FetchContent_Declare(CLI11
    URL https://codeload.github.com/CLIUtils/CLI11/tar.gz/refs/tags/v2.7.2
    URL_HASH SHA256=46eef3101da70852ec7af026e09d485ccee81813331c8c6052d39344443b83da
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(CLI11)
