# make_test_repo_fixture.cmake - generazione del repository di prova per ctest.
#
# Eseguito da ctest come:
#   cmake -DGG_BUILD_ROOT=<build> -DGG_SOURCE_DIR=<repo> -P questo-file
#
# La pulizia la fa questa fixture e non lo script: vengono rimossi solo i due
# percorsi attesi, <build>/test-repos/gitgraph_test_repo e
# <build>/test-repos/longrefs, scritti qui e ricavati dalla directory di build
# (non da un parametro). Poi make_test_repo.bat crea il repository principale
# (che non cancella mai nulla) e qui viene creato quello con i ref lunghi.
# Passare da uno script CMake evita del tutto le bizzarrie di quoting di
# "cmd /c" quando ctest lancia direttamente un file .bat. Gitgraph e'
# supportato solo su Windows: fuori da qui la generazione non e' prevista.

foreach(v GG_BUILD_ROOT GG_SOURCE_DIR)
    if(NOT DEFINED ${v})
        message(FATAL_ERROR "${v} non definita")
    endif()
endforeach()

if(NOT WIN32)
    # gitgraph e' supportato solo su Windows (src/gitdata.c usa le API Win32):
    # non c'e' un percorso di generazione del repository di prova altrove.
    message(FATAL_ERROR "gitgraph supporta solo Windows")
endif()

# si cancellano solo i percorsi attesi, scritti qui sotto e dentro la build
set(gg_repo "${GG_BUILD_ROOT}/test-repos/gitgraph_test_repo")
file(REMOVE_RECURSE "${gg_repo}")

# cmd non accetta le barre normali in rmdir/mkdir: percorso nativo
file(TO_NATIVE_PATH "${gg_repo}" repo_native)
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env "GG_TEST_REPO=${repo_native}"
            cmd /c "${GG_SOURCE_DIR}/tests/make_test_repo.bat"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)

if(NOT rc EQUAL 0)
    message(FATAL_ERROR
            "creazione del repository di prova fallita (rc=${rc})\n"
            "output: ${out}\n"
            "errori: ${err}")
endif()

# Repository separato con un branch e un tag il cui nome supera 512 byte:
# serve a verificare che parse_refs() non scarti silenziosamente i ref lunghi.
# Lo teniamo fuori dalla fixture principale per non alterarne i conteggi.
function(gg_git_or_fail)
    execute_process(
        COMMAND ${ARGN}
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR
                "comando Git fallito (rc=${rc}): ${ARGN}\n"
                "output: ${out}\n"
                "errori: ${err}")
    endif()
endfunction()

set(gg_longrefs "${GG_BUILD_ROOT}/test-repos/longrefs")
file(REMOVE_RECURSE "${gg_longrefs}")
file(MAKE_DIRECTORY "${gg_longrefs}")
string(REPEAT "a" 100 long_seg)
set(long_name
    "${long_seg}/${long_seg}/${long_seg}/${long_seg}/${long_seg}/${long_seg}/end")

gg_git_or_fail(git init -q -b main "${gg_longrefs}")
gg_git_or_fail(git -C "${gg_longrefs}" config core.longpaths true)
gg_git_or_fail(git -C "${gg_longrefs}" -c user.name=Test
    -c user.email=test@example.com commit -q --allow-empty -m base)
# Timestamp non rappresentabile: il dump deve mostrare il fallback, non una
# data costruita da struct tm non inizializzata.
gg_git_or_fail("${CMAKE_COMMAND}" -E env
    "GIT_AUTHOR_DATE=@9223372036854775807 +0000"
    "GIT_COMMITTER_DATE=@9223372036854775807 +0000"
    git -C "${gg_longrefs}" -c user.name=Test -c user.email=test@example.com
    commit -q --allow-empty -m huge)
gg_git_or_fail(git -C "${gg_longrefs}" branch "${long_name}")
gg_git_or_fail(git -C "${gg_longrefs}" tag "${long_name}")
