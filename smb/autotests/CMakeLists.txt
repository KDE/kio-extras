if(NOT BUILD_TESTING)
    return()
endif()

# allow coercing cstring to qstring, easier to write
remove_definitions(-DQT_NO_CAST_FROM_ASCII)

find_package(Qt6Test ${QT_MIN_VERSION} CONFIG REQUIRED)

include(ECMAddTests)

ecm_add_tests(
    smbauthenticatortest.cpp
    smburltest.cpp
    transfertest.cpp
    shouldresumetest.cpp
    LINK_LIBRARIES
        Qt::Test
        kio_smb_static
)

# Copies and listings through a Samba server that the test starts as the current user.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_program(SMBD_EXECUTABLE smbd PATHS /usr/sbin /usr/local/sbin)
    find_program(PDBEDIT_EXECUTABLE pdbedit PATHS /usr/bin /usr/sbin /usr/local/bin /usr/local/sbin)
    if(SMBD_EXECUTABLE AND PDBEDIT_EXECUTABLE)
        ecm_add_test(smbcopytest.cpp run_smbserver.cpp
            TEST_NAME smbcopytest
            LINK_LIBRARIES Qt::Test Qt::Network KF6::KIOCore
        )
        ecm_add_test(smblisttest.cpp run_smbserver.cpp
            TEST_NAME smblisttest
            LINK_LIBRARIES Qt::Test Qt::Network KF6::KIOCore
        )
    else()
        message(STATUS "smbd or pdbedit not found. smbcopytest and smblisttest skipped.")
    endif()
endif()
