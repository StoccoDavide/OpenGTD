set(CPACK_RPM_PACKAGE_ARCHITECTURE "${ARCHITECTURE}")
# OpenGTD: own package name, so it can coexist with a distribution "openttd" package.
set(CPACK_RPM_PACKAGE_NAME "opengtd")
set(CPACK_RPM_PACKAGE_LICENSE "GPL-2.0-only")
set(CPACK_RPM_PACKAGE_GROUP "Amusements/Games")
set(CPACK_RPM_PACKAGE_URL "${CPACK_PACKAGE_HOMEPAGE_URL}")
# Do not claim ownership of standard directories that belong to the filesystem package.
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
    /usr/share/applications
    /usr/share/icons
    /usr/share/icons/hicolor
    /usr/share/pixmaps
    /usr/share/man
    /usr/share/man/man6
    /usr/share/doc
)
