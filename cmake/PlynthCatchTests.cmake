# A full test run starts each big Catch program once per batch of cases (Catch's --shard-count), not once per
# case. The single cases stay registered with the label "case" for runs that pick tests by name or tag.

# Catch's random order with a fixed seed, so every batch works out the same split and slow cases spread over the
# batches instead of sitting together in the order of the files.
set(PLYNTH_TEST_SHARD_SEED 1)

# Registers a Catch program as batches plus one test per case. ALONE takes Catch test specs whose cases stay out
# of the batches and run as their own tests in every run.
function(plynth_add_catch_tests target)
    cmake_parse_arguments(arg "TAGS_AS_LABELS" "SHARDS" "ALONE;PROPERTIES" ${ARGN})
    set(tags)
    if(arg_TAGS_AS_LABELS)
        set(tags ADD_TAGS_AS_LABELS)
    endif()

    set(rest)
    set(number 0)
    foreach(spec IN LISTS arg_ALONE)
        list(APPEND rest "~${spec}")
        catch_discover_tests(${target} DISCOVERY_MODE PRE_TEST ${tags} TEST_SPEC "${spec}"
            TEST_LIST ${target}_ALONE_${number} PROPERTIES ${arg_PROPERTIES})
        math(EXPR number "${number} + 1")
    endforeach()

    # CTest adds the tag labels to the label "case" rather than replacing it.
    catch_discover_tests(${target} DISCOVERY_MODE PRE_TEST ${tags} TEST_SPEC ${rest}
        TEST_LIST ${target}_CASES PROPERTIES LABELS case ${arg_PROPERTIES})

    math(EXPR last "${arg_SHARDS} - 1")
    foreach(index RANGE ${last})
        string(LENGTH "${index}" width)
        set(padded "${index}")
        if(width EQUAL 1)
            set(padded "0${index}")
        endif()
        set(name ${target}_shard_${padded})
        add_test(NAME ${name} COMMAND $<TARGET_FILE:${target}> ${rest}
            --order rand --rng-seed ${PLYNTH_TEST_SHARD_SEED}
            --shard-count ${arg_SHARDS} --shard-index ${index}
            --reporter console --reporter "JUnit::out=$<TARGET_FILE_DIR:${target}>/${name}.xml")
        # Return code 4 is Catch's answer when every case it ran was skipped, as for the single cases.
        set_tests_properties(${name} PROPERTIES LABELS shard SKIP_RETURN_CODE 4 ${arg_PROPERTIES})
    endforeach()
endfunction()
