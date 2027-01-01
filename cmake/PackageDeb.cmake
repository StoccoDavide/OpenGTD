set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "${ARCHITECTURE}")
set(CPACK_DEBIAN_PACKAGE_SECTION "games")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
# OpenGTD: own package name; installs bin/opengtd and share/opengtd, so it can
# coexist with a distribution "openttd" package.
set(CPACK_DEBIAN_PACKAGE_NAME "opengtd")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "${CPACK_PACKAGE_HOMEPAGE_URL}")
