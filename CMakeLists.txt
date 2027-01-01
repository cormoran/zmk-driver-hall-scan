zephyr_include_directories(include)
if(CONFIG_ZMK_HALL)
    target_sources(app PRIVATE src/settings.c src/extra.c src/stream.c src/diagnostics.c)
    target_sources_ifdef(CONFIG_ZMK_HALL_INPUT app PRIVATE src/move.c)
    target_sources_ifdef(CONFIG_BOARD_NRF52_BSIM app PRIVATE tests/ble/bsim.c)
    target_sources_ifdef(CONFIG_ZMK_HALL_TEST app PRIVATE tests/studio/scanner.c)
    target_sources_ifdef(CONFIG_ZMK_HALL_TEST_LEVELS app PRIVATE tests/renode/levels.c)
    if(CONFIG_DT_HAS_CORMORAN_HALL_KSCAN_ENABLED)
        target_sources(app PRIVATE src/kscan.c)
    endif()
    target_sources_ifdef(CONFIG_DT_HAS_CORMORAN_HALL_MULTIPLEXER_ENABLED app PRIVATE src/multiplexer.c)
    if(CONFIG_DT_HAS_CORMORAN_SLEEP_CHAIN_ENABLED)
        target_sources(app PRIVATE src/sleep_chain.c)
    endif()

    if(CONFIG_ZMK_HALL_STUDIO_RPC)
        file(GLOB C_FILES ${CMAKE_CURRENT_SOURCE_DIR}/src/studio/*.c)
        target_sources(app PRIVATE ${C_FILES})

        list(APPEND CMAKE_MODULE_PATH ${ZEPHYR_BASE}/modules/nanopb)
        include(nanopb)
        set(NANOPB_GENERATE_CPP_APPEND_PATH TRUE)
        set(NANOPB_GENERATE_CPP_STANDALONE OFF)

        # NOTE: adding to app target directly causes build issues, so we create a library instead
        zephyr_library()
        file(GLOB_RECURSE PROTO_FILES ${CMAKE_CURRENT_SOURCE_DIR}/proto/*.proto)

        nanopb_generate_cpp(proto_srcs proto_hdrs RELPATH ${CMAKE_CURRENT_SOURCE_DIR} ${PROTO_FILES})
        target_include_directories(${ZEPHYR_CURRENT_LIBRARY} PUBLIC ${CMAKE_CURRENT_BINARY_DIR})
        target_sources(${ZEPHYR_CURRENT_LIBRARY} PRIVATE ${proto_srcs} ${proto_hdrs})

        # app should depend on the generated proto files
        target_include_directories(app PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/proto)
        add_dependencies(app ${ZEPHYR_CURRENT_LIBRARY})
    endif()
endif()
