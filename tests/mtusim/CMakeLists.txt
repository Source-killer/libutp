# mtusim: the MTU search and slow readers over a simulated path, not a ctest test
# (see runs.sh and slow-reader.sh). POSIX only.
if(NOT WIN32)
    add_executable(mtusim mtusim.c)
    target_compile_definitions(mtusim PRIVATE _DEFAULT_SOURCE)
    target_link_libraries(mtusim PRIVATE libutp)
endif()
