if(WITH_LIBPROXY)
    add_subdirectory(wpad-detector)
endif()

find_package(Qt6 ${QT_MIN_VERSION} CONFIG REQUIRED COMPONENTS Qml QuickControls2)

kcmutils_add_qml_kcm(kcm_proxy
    SOURCES
        proxy.cpp
        proxy.h
        ksaveioconfig.cpp
        ksaveioconfig.h
)

kconfig_add_kcfg_files(kcm_proxy kioslave.kcfgc GENERATE_MOC)

kcmutils_generate_module_data(kcm_proxy
    MODULE_DATA_HEADER proxydata.h
    MODULE_DATA_CLASS_NAME ProxyData
    SETTINGS_HEADERS kioslave.h
    SETTINGS_CLASSES ProxySettings
)

target_link_libraries(kcm_proxy PRIVATE
    Qt::Qml
    KF6::CoreAddons
    KF6::ConfigCore
    KF6::I18n
    KF6::I18nQml
    KF6::KCMUtils
    KF6::KIOCore
)

if(USE_DBUS)
  target_link_libraries(kcm_proxy PRIVATE Qt6::DBus)
  target_compile_definitions(kcm_proxy PUBLIC -DWITH_DBUS)
endif()

install(FILES kioslave.kcfg DESTINATION ${KDE_INSTALL_KCFGDIR})
