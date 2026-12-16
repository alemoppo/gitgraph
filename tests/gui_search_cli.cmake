# gui_search_cli.cmake - test end-to-end della ricerca da riga di comando.
#
# Eseguito da ctest come:
#   cmake -DGITGRAPH=<gitgraph.exe> -DREPO=<repo> -DBUILD_DIR=<build> -P questo-file
#
# Verifica: branch, tag, hash completo, prefisso univoco, prefisso corto,
# ricerca inesistente e ricerca nascosta da un filtro attivo. Il risultato
# positivo viene anche disegnato in un fotogramma headless.

foreach(v GITGRAPH REPO BUILD_DIR)
    if(NOT DEFINED ${v})
        message(FATAL_ERROR "${v} non definita")
    endif()
endforeach()

execute_process(
    COMMAND git -C "${REPO}" rev-parse main
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "git rev-parse main fallito: ${err}")
endif()
string(STRIP "${out}" main_hash)
string(SUBSTRING "${main_hash}" 0 8 main_prefix)

function(run_ok name query)
    execute_process(
        COMMAND "${GITGRAPH}" --headless --frames 1 --search "${query}"
                --screenshot "${BUILD_DIR}/gui_search_${name}.bmp"
                "${REPO}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR
                "ricerca '${query}' fallita (rc=${rc}): ${out} ${err}")
    endif()
    string(FIND "${out}" "screenshot:" pos)
    if(pos EQUAL -1)
        message(FATAL_ERROR "ricerca '${query}': screenshot non disegnato")
    endif()
endfunction()

function(run_fail name query expected)
    execute_process(
        COMMAND "${GITGRAPH}" --headless --frames 1 --search "${query}"
                "${REPO}"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if(rc EQUAL 0)
        message(FATAL_ERROR "ricerca '${query}': doveva fallire")
    endif()
    string(FIND "${err}" "${expected}" pos)
    if(pos EQUAL -1)
        message(FATAL_ERROR
                "ricerca '${query}': messaggio atteso '${expected}' assente: ${err}")
    endif()
endfunction()

run_ok("branch" "main")
run_ok("tag" "v1.0")
run_ok("hash" "${main_hash}")
run_ok("prefix" "${main_prefix}")
run_fail("short" "abc" "troppo corta")
run_fail("missing" "non-esiste-xyz" "non trovato")

execute_process(
    COMMAND "${GITGRAPH}" --headless --frames 1 --filter ancestors:main
            --search branch2 "${REPO}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
if(rc EQUAL 0)
    message(FATAL_ERROR "ricerca con filtro: branch2 doveva essere nascosto")
endif()
string(FIND "${err}" "non visibile con il filtro attivo" pos)
if(pos EQUAL -1)
    message(FATAL_ERROR "ricerca con filtro: messaggio errato: ${err}")
endif()

message(STATUS "gui_search_cli: ok")
