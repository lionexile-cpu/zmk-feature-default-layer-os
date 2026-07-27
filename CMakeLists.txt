# Per-endpoint / per-OS default layers.

zephyr_include_directories(include)

if(CONFIG_ZMK_DEFAULT_LAYER)
    target_sources(app PRIVATE src/default_layer/default_layer.c)
    target_sources(app PRIVATE src/behaviors/behavior_default_layer.c)

    if(CONFIG_ZMK_DEFAULT_LAYER_STUDIO_RPC)
        target_sources(app PRIVATE src/studio/default_layer_handler.c)

        list(APPEND CMAKE_MODULE_PATH ${ZEPHYR_BASE}/modules/nanopb)
        include(nanopb)
        set(NANOPB_GENERATE_CPP_APPEND_PATH TRUE)
        set(NANOPB_GENERATE_CPP_STANDALONE OFF)

        zephyr_library_named(default_layer_proto)
        file(GLOB DEFAULT_LAYER_PROTO_FILES
             ${CMAKE_CURRENT_SOURCE_DIR}/proto/cormoran/default_layer/*.proto)

        nanopb_generate_cpp(default_layer_proto_srcs default_layer_proto_hdrs
                            RELPATH ${CMAKE_CURRENT_SOURCE_DIR} ${DEFAULT_LAYER_PROTO_FILES})
        target_include_directories(default_layer_proto PUBLIC ${CMAKE_CURRENT_BINARY_DIR})
        target_sources(default_layer_proto PRIVATE ${default_layer_proto_srcs}
                                                   ${default_layer_proto_hdrs})

        target_include_directories(app PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/proto)
        add_dependencies(app default_layer_proto)
    endif()
endif()
