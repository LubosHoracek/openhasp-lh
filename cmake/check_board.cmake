# Stops the build when the generated board code does not belong to the selected preset.
#
# components/gen_bmgr_codes is shared by all presets and is only rewritten by "idf.py bmgr".
# Code left over from another board often builds without an error and then fails on the device.

function(check_board_matches_preset preset_name)
    set(presets_file "${CMAKE_CURRENT_SOURCE_DIR}/CMakePresets.json")
    set(generated_file "${CMAKE_CURRENT_SOURCE_DIR}/components/gen_bmgr_codes/board_manager.defaults")
    if(NOT EXISTS "${presets_file}" OR NOT EXISTS "${generated_file}")
        return()
    endif()

    # Check again whenever the board code is regenerated
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${presets_file}" "${generated_file}")

    # The build directory is named after the preset
    file(READ "${presets_file}" json)
    string(JSON count ERROR_VARIABLE error LENGTH "${json}" configurePresets)
    if(error OR count EQUAL 0)
        return()
    endif()
    set(preset "")
    math(EXPR last "${count} - 1")
    foreach(i RANGE ${last})
        string(JSON name ERROR_VARIABLE error GET "${json}" configurePresets ${i} name)
        if(name STREQUAL preset_name)
            string(JSON preset GET "${json}" configurePresets ${i})
            break()
        endif()
    endforeach()
    if(preset STREQUAL "")
        return()  # custom build directory, nothing to compare with
    endif()

    string(JSON board ERROR_VARIABLE error GET "${preset}" environment BSP_BOARD)
    if(error)
        return()
    endif()

    file(STRINGS "${generated_file}" line REGEX "^CONFIG_ESP_BOARD_NAME=" LIMIT_COUNT 1)
    string(REGEX REPLACE "^CONFIG_ESP_BOARD_NAME=\"(.*)\"$" "\\1" generated "${line}")

    if(NOT generated STREQUAL board)
        set(command "idf.py --preset ${preset_name} bmgr -b ${board}")
        string(JSON amend ERROR_VARIABLE error GET "${preset}" environment BSP_AMEND)
        if(NOT error AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${amend}")
            string(APPEND command " -a ${amend}")
        endif()
        message(FATAL_ERROR
            "Wrong board code\n"
            "  preset '${preset_name}' needs board: ${board}\n"
            "  components/gen_bmgr_codes is for:   ${generated}\n"
            "Generate the code for this board and build again:\n"
            "  ${command}\n")
    endif()

    # A smaller size than the chip has is safe, a larger one crashes at start-up
    file(STRINGS "${generated_file}" line REGEX "^CONFIG_ESPTOOLPY_FLASHSIZE_[0-9]+MB=y" LIMIT_COUNT 1)
    string(REGEX MATCH "[0-9]+" board_mb "${line}")
    string(JSON defaults ERROR_VARIABLE error GET "${preset}" cacheVariables SDKCONFIG_DEFAULTS)
    string(REGEX MATCH "partitions/sdkconfig\\.defaults\\.([0-9]+)mb" match "${defaults}")
    set(preset_mb "${CMAKE_MATCH_1}")
    if(board_mb AND match AND preset_mb GREATER board_mb)
        message(FATAL_ERROR
            "Wrong flash size\n"
            "  preset '${preset_name}' is for ${preset_mb} MB of flash\n"
            "  board '${board}' has ${board_mb} MB, the firmware would crash at start-up\n"
            "Choose a preset of this board for ${board_mb} MB or less.\n")
    endif()

    message(STATUS "Board code matches preset ${preset_name}: ${board}")
endfunction()
