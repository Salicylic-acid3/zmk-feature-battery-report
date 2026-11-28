if(CONFIG_ZMK_BATTERY_REPORT)
    zephyr_include_directories(include)
    target_sources(app PRIVATE src/battery_report.c)

    if(CONFIG_ZMK_BATTERY_REPORT_STUDIO_RPC)
        target_sources(app PRIVATE src/studio/battery_report_subsystem.c)
    endif()
endif()

if(CONFIG_ZMK_BOOT_TIMELINE)
    zephyr_include_directories(include)
    target_sources(app PRIVATE src/boot_timeline.c)

    if(CONFIG_ZMK_BOOT_TIMELINE_STUDIO_RPC)
        target_sources(app PRIVATE src/studio/boot_timeline_subsystem.c)
    endif()
endif()
