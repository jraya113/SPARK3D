# Project include hook that builds the unaltered SolveSpace sources as a static library.
# iPad apps can't load loose shared libraries, but upstream only offers a shared libslvs.
set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS FALSE)

# Upstream doesn't install the allocator, which a static libslvs still needs.
cmake_language(DEFER CALL install
    FILES "$<TARGET_FILE:mimalloc-static>" DESTINATION lib RENAME libslvs_mimalloc.a)
