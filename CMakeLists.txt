# CMakeLists.txt - build di gitgraph.
#
# Libreria "core" (util, config, gitdata, history, layout, render) senza
# dipendenze esterne, strumento di dump testuale, test automatici (ctest) e GUI
# SDL3/SDL3_ttf facoltativa (gitgraph). La geometria della scena (render) resta
# senza SDL: il solo disegno e' in src/gui_main.c.
#
# PIATTAFORMA: solo Windows. src/gitdata.c usa le API Win32 (CreateProcessW,
# pipe, thread) e i test chiamano cmd.exe per generare il repository di prova:
# portare il progetto altrove richiederebbe un altro strato di esecuzione dei
# processi, quindi qui il tentativo di compilare viene fermato subito e con un
# messaggio chiaro invece di errori a cascata.
#
# CMake 3.20 e' il minimo effettivamente usato.
cmake_minimum_required(VERSION 3.20)
project(gitgraph C)

if(NOT WIN32)
    message(FATAL_ERROR
            "gitgraph e' supportato solo su Windows (usa le API Win32 in "
            "src/gitdata.c e cmd.exe negli script di test).")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# --- core: nessuna dipendenza da SDL -----------------------------------------
add_library(gg_core STATIC
    src/util.c
    src/config.c
    src/gitdata.c
    src/history.c
    src/layout.c
    src/render.c
    src/gui_search.c
    src/repo_tools.c
)
target_include_directories(gg_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

if(MSVC)
    target_compile_options(gg_core PRIVATE /W4 /utf-8)
else()
    # gcc/clang su Windows (MSYS2 UCRT64 e simili)
    target_compile_options(gg_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# --- strumento di ispezione testuale -----------------------------------------
add_executable(gitgraph_dump src/dump_main.c)
target_link_libraries(gitgraph_dump PRIVATE gg_core)

# --- test automatici (senza finestra) ----------------------------------------
enable_testing()

add_executable(test_core tests/test_core.c)
target_link_libraries(test_core PRIVATE gg_core)

add_executable(test_scale tests/test_scale.c)
target_link_libraries(test_scale PRIVATE gg_core)

add_executable(test_config tests/test_config.c)
target_link_libraries(test_config PRIVATE gg_core)

# Disposizione del grafo dei branch (fase 3): nodi per branch, righe per
# punta, corsie per famiglia, archi padre/suggerito. Headless, senza SDL.
add_executable(test_layout tests/test_layout.c)
target_link_libraries(test_layout PRIVATE gg_core)

# Geometria della scena (fase 5): punti dei commit, archi, ancore delle
# etichette. Headless, senza SDL: verifica coordinate e determinismo.
add_executable(test_render tests/test_render.c)
target_link_libraries(test_render PRIVATE gg_core)

# Risoluzione delle ricerche della toolbar (branch/tag/hash), senza SDL.
add_executable(test_gui_search tests/test_gui_search.c)
target_link_libraries(test_gui_search PRIVATE gg_core)

# Generatore di repository sintetici: scrive su stdout uno stream per
# "git fast-import" (nessuna dipendenza dal core, serve solo la libc).
add_executable(scale_repo_gen tests/make_scale_repo.c)

# Finto git.exe per il test di sicurezza: scrive un file sentinella e fallisce.
# Serve a verificare che gitgraph non lo esegua al posto del vero git.
add_executable(fake_git tests/fake_git.c)

# Repository di prova generato prima dei test (fixture ctest). La generazione
# passa da uno script CMake che invoca make_test_repo.bat: ctest non lancia
# mai "cmd /c" direttamente (quoting di cmd poco controllabile).
#
# Lo script crea il repository e non cancella mai nulla: la pulizia la fa
# questa fixture, che rimuove solo i due percorsi attesi
# <build>/test-repos/gitgraph_test_repo e <build>/test-repos/longrefs, scritti
# nel codice della fixture e ricavati dalla directory di build
# (non da un parametro).
set(GG_TEST_ROOT "${CMAKE_CURRENT_BINARY_DIR}/test-repos")
set(GG_TEST_REPO "${GG_TEST_ROOT}/gitgraph_test_repo")
set(GG_LONGREFS_REPO "${GG_TEST_ROOT}/longrefs")
add_test(NAME make_test_repo
         COMMAND "${CMAKE_COMMAND}"
                 "-DGG_BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
                 "-DGG_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                 "-P"
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/make_test_repo_fixture.cmake")
set_tests_properties(make_test_repo PROPERTIES FIXTURES_SETUP testrepo)

# Riceve anche il percorso del finto git.exe, per il test di sicurezza sulla
# ricerca del programma.
add_test(NAME core COMMAND test_core "${GG_TEST_REPO}" "$<TARGET_FILE:fake_git>" "${GG_LONGREFS_REPO}")
set_tests_properties(core PROPERTIES FIXTURES_REQUIRED testrepo)
add_test(NAME go_here COMMAND "${CMAKE_COMMAND}" "-DTEST_CORE=$<TARGET_FILE:test_core>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/go_here.cmake")
add_test(NAME difftool COMMAND test_core "${GG_TEST_REPO}" --difftool)
set_tests_properties(difftool PROPERTIES FIXTURES_REQUIRED testrepo
    ENVIRONMENT "GIT_CONFIG_COUNT=2;GIT_CONFIG_KEY_0=diff.guitool;GIT_CONFIG_VALUE_0=ggtest;GIT_CONFIG_KEY_1=difftool.ggtest.cmd;GIT_CONFIG_VALUE_1=test -d \"$LOCAL\" && test ! -e \"$LOCAL/wip.txt\" && test -f \"$REMOTE/wip.txt\"")

# graph.cfg: sintassi, wildcard, validazione e uso end-to-end sul repo di prova
# (il test scrive e rimuove graph.cfg dentro quel repository).
add_test(NAME config COMMAND test_config "${CMAKE_CURRENT_BINARY_DIR}" "${GG_TEST_REPO}")
set_tests_properties(config PROPERTIES FIXTURES_REQUIRED testrepo)

# Disposizione del grafo dei branch (fase 3).
add_test(NAME layout COMMAND test_layout "${GG_TEST_REPO}")
set_tests_properties(layout PROPERTIES FIXTURES_REQUIRED testrepo)

# Geometria della scena (fase 5): coordinate dei punti, degli archi e delle
# ancore, e determinismo. Headless, senza SDL.
add_test(NAME render COMMAND test_render "${GG_TEST_REPO}")
set_tests_properties(render PROPERTIES FIXTURES_REQUIRED testrepo)

add_test(NAME gui_search COMMAND test_gui_search)
add_test(NAME graph_regressions COMMAND "${CMAKE_COMMAND}"
    "-DDUMP=$<TARGET_FILE:gitgraph_dump>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/graph_regressions.cmake")
add_executable(test_repo_tools tests/test_repo_tools.c)
target_link_libraries(test_repo_tools PRIVATE gg_core)
add_test(NAME repo_tools COMMAND "${CMAKE_COMMAND}"
    "-DTEST_TOOLS=$<TARGET_FILE:test_repo_tools>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/repo_tools.cmake")

# Invarianza per rinomina: la genealogia non deve dipendere dall'ordine
# alfabetico dei nomi. Il test rinomina i riferimenti in memoria (stessi commit,
# stesse punte) e confronta stato, padre, candidati e padre suggerito per punta
# di commit. Costruisce inoltre due repository piccoli nella directory
# temporanea e li rimuove alla fine (controllando il percorso).
add_executable(test_invariance tests/test_invariance.c)
target_link_libraries(test_invariance PRIVATE gg_core)
add_test(NAME invariance COMMAND test_invariance "${CMAKE_CURRENT_BINARY_DIR}" "${GG_TEST_REPO}")
set_tests_properties(invariance PROPERTIES FIXTURES_REQUIRED testrepo TIMEOUT 600)

add_test(NAME dump_smoke COMMAND gitgraph_dump "${GG_TEST_REPO}")
set_tests_properties(dump_smoke PROPERTIES FIXTURES_REQUIRED testrepo)

# Un commit con timestamp INT64_MAX non e' rappresentabile dalle API tempo:
# il dump deve mostrare il fallback "-" invece di una data costruita da tm
# non inizializzato. Il repository e' creato dalla fixture di make_test_repo.
add_test(NAME dump_invalid_date COMMAND gitgraph_dump "${GG_LONGREFS_REPO}")
set_tests_properties(dump_invalid_date PROPERTIES
                     FIXTURES_REQUIRED testrepo
                     PASS_REGULAR_EXPRESSION "genitori: [0-9a-f]+  -  Test +huge")

# Igiene dei file di testo: src/ e tests/ sono ASCII. Fallisce se un file
# contiene un byte oltre 0x7F (compresi i byte C3 82 / C3 83 del mojibake).
# Script CMake puro, gira senza compilare e senza fixture.
add_test(NAME encoding
         COMMAND "${CMAKE_COMMAND}"
                 "-DGG_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                 -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_encoding.cmake")

# --- test di scala ------------------------------------------------------------
# Due repository sintetici (vedi tests/make_scale_repo.c) con gli obiettivi di
# progetto: ~350 riferimenti / 10.000 commit entro 3 s e ~1.100 riferimenti /
# 50.000 commit entro 30 s. La generazione e' una fixture separata: il budget
# misura solo lettura del repository e costruzione del modello.
#
# Anche questi repository stanno sotto <build>/test-repos/, come il repository
# di prova: lo script cancella e scrive solo il percorso atteso, col nome
# scritto nel codice di questo file.
set(GG_SCALE_SMALL "${CMAKE_CURRENT_BINARY_DIR}/test-repos/scale_small")
set(GG_SCALE_LARGE "${CMAKE_CURRENT_BINARY_DIR}/test-repos/scale_large")
set(GG_SCALE_DEEP_REPO "${CMAKE_CURRENT_BINARY_DIR}/test-repos/scale_deep")

function(gg_add_scale_test name repo commits feature_every sub_every budget timeout sub_index)
    add_test(NAME make_${name}
             COMMAND "${CMAKE_COMMAND}"
                     "-DGG_SCALE_GEN=$<TARGET_FILE:scale_repo_gen>"
                     "-DGG_SCALE_NAME=${name}"
                     "-DGG_SCALE_COMMITS=${commits}"
                     "-DGG_SCALE_FEATURE=${feature_every}"
                     "-DGG_SCALE_SUB=${sub_every}"
                     "-DGG_BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/make_scale_repo.cmake")
    set_tests_properties(make_${name} PROPERTIES FIXTURES_SETUP ${name}
                                                TIMEOUT ${timeout})
    add_test(NAME ${name} COMMAND test_scale "${repo}" "${budget}" "${sub_index}")
    set_tests_properties(${name} PROPERTIES FIXTURES_REQUIRED ${name}
                                         TIMEOUT ${timeout})
endfunction()

# Gerarchia profonda: ogni feature nasce dal feature precedente (catena lunga),
# per verificare che il controllo delle relazioni circolari resti lineare.
function(gg_add_scale_deep_test name repo commits feature_every budget timeout)
    add_test(NAME make_${name}
             COMMAND "${CMAKE_COMMAND}"
                     "-DGG_SCALE_GEN=$<TARGET_FILE:scale_repo_gen>"
                     "-DGG_SCALE_NAME=${name}"
                     "-DGG_SCALE_COMMITS=${commits}"
                     "-DGG_SCALE_FEATURE=${feature_every}"
                     "-DGG_SCALE_SUB=0"
                     "-DGG_SCALE_DEEP=1"
                     "-DGG_BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/make_scale_repo.cmake")
    set_tests_properties(make_${name} PROPERTIES FIXTURES_SETUP ${name}
                                                TIMEOUT ${timeout})
    add_test(NAME ${name} COMMAND test_scale "${repo}" "${budget}" "" 200)
    set_tests_properties(${name} PROPERTIES FIXTURES_REQUIRED ${name}
                                         TIMEOUT ${timeout})
endfunction()

gg_add_scale_test(scale_small "${GG_SCALE_SMALL}" 10000 30 5 3 300 4)
gg_add_scale_test(scale_large "${GG_SCALE_LARGE}" 50000 50 5 30 600 4)
gg_add_scale_deep_test(scale_deep "${GG_SCALE_DEEP_REPO}" 20000 20 15 300)

# --- GUI SDL3/SDL3_ttf (fase 5) ----------------------------------------------
# La GUI e' facoltativa: il core e i test restano senza dipendenze esterne. Se
# SDL3 e SDL3_ttf non si trovano, o se GG_BUILD_GUI=OFF, il target non viene
# creato e i test restano quelli headless.
option(GG_BUILD_GUI "Compila la GUI SDL3 (gitgraph)" ON)
set(GG_PORTABLE_DEFAULT OFF)
if(MINGW AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(GG_PORTABLE_DEFAULT ON)
endif()
option(GG_PORTABLE "GUI Windows x64 statica, senza DLL da distribuire" ${GG_PORTABLE_DEFAULT})

set(GG_GUI_OK OFF)
if(GG_BUILD_GUI AND GG_PORTABLE)
    if(NOT MINGW OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "GG_PORTABLE richiede MinGW-w64 a 64 bit")
    endif()
    enable_language(CXX)
    include(cmake/portable.cmake)
    set(GG_GUI_OK ON)
elseif(GG_BUILD_GUI)
    find_package(SDL3 CONFIG QUIET)
    find_package(SDL3_ttf CONFIG QUIET)
    if(SDL3_FOUND AND SDL3_ttf_FOUND)
        set(GG_GUI_OK ON)
    endif()
endif()

if(GG_GUI_OK)
    # gui_open.c contiene i servizi di apertura (callback del selettore e
    # normalizzazione dei percorsi) ed e' compilato sia nella GUI sia nel test
    # headless, cosi' le correzioni restano coperte senza aprire finestre.
    enable_language(RC)
    add_executable(gitgraph src/gui_main.c src/gui_open.c src/gui_tools.c src/winmain.c src/settings.rc)
    add_test(NAME gui_unicode COMMAND "${CMAKE_COMMAND}"
        "-DGITGRAPH=$<TARGET_FILE:gitgraph>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_unicode.cmake")
    # Sottosistema grafico: nessuna console nera all'avvio. Gli output dei
    # comandi headless restano utilizzabili quando stdout/stderr sono rediretti.
    set_target_properties(gitgraph PROPERTIES WIN32_EXECUTABLE TRUE)
    if(MSVC)
        target_sources(gitgraph PRIVATE src/gitgraph.manifest)
    else()
        target_sources(gitgraph PRIVATE src/gitgraph.rc)
        set_source_files_properties(src/gitgraph.rc PROPERTIES
            OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/gitgraph.manifest")
    endif()
    target_link_libraries(gitgraph PRIVATE gg_core SDL3::SDL3 SDL3_ttf::SDL3_ttf comdlg32)

    add_executable(test_gui_open tests/test_gui_open.c src/gui_open.c)
    add_executable(test_gui_dpi tests/test_gui_dpi.c)
    target_link_libraries(test_gui_dpi PRIVATE gg_core SDL3::SDL3)
    foreach(scale IN ITEMS 1.25 1.5)
        set(shot "${CMAKE_CURRENT_BINARY_DIR}/gui_dpi_${scale}.bmp")
        add_test(NAME gui_dpi_render_${scale}
                 COMMAND gitgraph --width 1200 --height 900
                         --screenshot "${shot}" "${GG_TEST_REPO}")
        set_tests_properties(gui_dpi_render_${scale} PROPERTIES
            ENVIRONMENT "GITGRAPH_HEADLESS_SCALE=${scale}"
            FIXTURES_REQUIRED testrepo FIXTURES_SETUP dpi_${scale})
        add_test(NAME gui_dpi_check_${scale} COMMAND test_gui_dpi "${shot}" ${scale})
        set_tests_properties(gui_dpi_check_${scale} PROPERTIES
            FIXTURES_REQUIRED dpi_${scale})
    endforeach()
    target_link_libraries(test_gui_open PRIVATE gg_core SDL3::SDL3 comdlg32)
    if(MSVC)
        target_compile_options(test_gui_open PRIVATE /W4 /utf-8)
    else()
        target_compile_options(test_gui_open PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(MSVC)
        target_compile_options(gitgraph PRIVATE /W4 /utf-8)
    else()
        target_compile_options(gitgraph PRIVATE "$<$<COMPILE_LANGUAGE:C>:-Wall;-Wextra;-Wpedantic>")
        # sqrtf: su MinGW-w64 basta la CRT, ma -lm e' innocuo e rende esplicita
        # la dipendenza altrove.
        target_link_libraries(gitgraph PRIVATE m)
    endif()

    # Copia le DLL importate (SDL3, SDL3_ttf e le loro dipendenze) accanto
    # all'eseguibile, cosi' il programma e i test funzionano anche se la
    # directory dei binari di SDL non e' nel PATH. $<TARGET_RUNTIME_DLLS>
    # richiede CMake 3.21.
    if(GG_PORTABLE)
        include(cmake/notices.cmake)
        foreach(target gitgraph test_gui_open test_gui_dpi)
            target_link_options(${target} PRIVATE -static "$<$<CONFIG:Release>:-s>")
        endforeach()
        install(TARGETS gitgraph RUNTIME DESTINATION . COMPONENT Portable)
        add_test(NAME portable_licenses COMMAND gitgraph --licenses)
        set_tests_properties(portable_licenses PROPERTIES
            PASS_REGULAR_EXPRESSION "The FreeType Project LICENSE")
        add_test(NAME portable_imports COMMAND "${CMAKE_COMMAND}"
            "-DEXE=$<TARGET_FILE:gitgraph>" "-DOBJDUMP=${CMAKE_OBJDUMP}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_imports.cmake")
    elseif(CMAKE_VERSION VERSION_GREATER_EQUAL 3.21)
        add_custom_command(TARGET gitgraph POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_RUNTIME_DLLS:gitgraph>
                    "$<TARGET_FILE_DIR:gitgraph>"
            COMMAND_EXPAND_LISTS)
    endif()

    # Callback del selettore e normalizzazione dei percorsi: filter = -1,
    # annullamento, errore, .git file/directory, spazi, Unicode, radice.
    add_test(NAME gui_open COMMAND test_gui_open
             "${CMAKE_CURRENT_BINARY_DIR}" "${GG_TEST_REPO}")
    set_tests_properties(gui_open PROPERTIES FIXTURES_REQUIRED testrepo
                                          TIMEOUT 60)

    # Disegno senza finestra (driver video "dummy"): disegna due fotogrammi,
    # salva un BMP e verifica che la scena sia stata costruita (riga "render:").
    add_test(NAME gui_headless
             COMMAND gitgraph --headless --frames 2
                     --screenshot "${CMAKE_CURRENT_BINARY_DIR}/gui_headless.bmp"
                     "${GG_TEST_REPO}")
    set_tests_properties(gui_headless PROPERTIES
                         FIXTURES_REQUIRED testrepo
                         PASS_REGULAR_EXPRESSION "render:"
                         TIMEOUT 120)

    # Finestra piccola con pannello e selezione: esercita focus/clamp della
    # vista, wrapping e clipping dei dettagli e cache delle texture su piu'
    # fotogrammi.
    add_test(NAME gui_headless_panel
             COMMAND gitgraph --headless --frames 2 --width 520 --height 320
                     --select main
                     --screenshot "${CMAKE_CURRENT_BINARY_DIR}/gui_headless_panel.bmp"
                     "${GG_TEST_REPO}")
    set_tests_properties(gui_headless_panel PROPERTIES
                         FIXTURES_REQUIRED testrepo
                         PASS_REGULAR_EXPRESSION "screenshot:"
                         TIMEOUT 120)

    # Vista filtrata (senza remoti) su finestra piccola: ricostruisce la scena
    # e ricalcola gli extent mantenendo la selezione possibile.
    add_test(NAME gui_headless_filter
             COMMAND gitgraph --headless --frames 2 --width 420 --height 260
                     --filter local
                     --screenshot "${CMAKE_CURRENT_BINARY_DIR}/gui_headless_filter.bmp"
                     "${GG_TEST_REPO}")
    set_tests_properties(gui_headless_filter PROPERTIES
                         FIXTURES_REQUIRED testrepo
                         PASS_REGULAR_EXPRESSION "screenshot:"
                         TIMEOUT 120)

    # Ricerca della toolbar provata end-to-end da CLI: branch, tag, hash,
    # prefisso, errori e filtro attivo.
    add_test(NAME gui_search_cli
             COMMAND "${CMAKE_COMMAND}"
                     "-DGITGRAPH=$<TARGET_FILE:gitgraph>"
                     "-DREPO=${GG_TEST_REPO}"
                     "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_search_cli.cmake")
    set_tests_properties(gui_search_cli PROPERTIES
                         FIXTURES_REQUIRED testrepo
                         PASS_REGULAR_EXPRESSION "gui_search_cli: ok"
                         TIMEOUT 120)

    # Senza argomenti, in modalita' headless, resta la directory corrente:
    # la schermata iniziale e' solo interattiva e non deve rompere gli script.
    add_test(NAME gui_headless_default_cwd
             COMMAND gitgraph --headless --frames 1
                     --screenshot "${CMAKE_CURRENT_BINARY_DIR}/gui_headless_default.bmp")
    set_tests_properties(gui_headless_default_cwd PROPERTIES
                         WORKING_DIRECTORY "${GG_TEST_REPO}"
                         FIXTURES_REQUIRED testrepo
                         PASS_REGULAR_EXPRESSION "render:"
                         TIMEOUT 120)

    # Un percorso non valido passato a CLI deve essere un errore, non una
    # schermata iniziale silenziosa (che in headless non ha senso). Va messo
    # fuori dall'albero dei sorgenti: la CLI risale fino al primo .git, quindi
    # un percorso finto sotto build/ aprirebbe legittimamente questo progetto.
    string(REGEX MATCH "^[A-Za-z]:" GG_TEST_DRIVE "${CMAKE_CURRENT_BINARY_DIR}")
    if(NOT GG_TEST_DRIVE)
        set(GG_TEST_DRIVE "$ENV{SystemDrive}")
    endif()
    if(NOT GG_TEST_DRIVE)
        set(GG_TEST_DRIVE "C:")
    endif()
    add_test(NAME gui_headless_bad_repo
             COMMAND gitgraph --headless
                     "${GG_TEST_DRIVE}\\repo_inesistente_gui_test")
    # PASS_REGULAR_EXPRESSION verifica il messaggio concreto: WILL_FAIL
    # accetterebbe anche un crash o un SDL_Init fallito.
    set_tests_properties(gui_headless_bad_repo PROPERTIES
                         PASS_REGULAR_EXPRESSION "errore:"
                         TIMEOUT 120)

    # Un argomento vuoto (per esempio "%REPO%" non espansa) deve essere un
    # errore esplicito, non una chiusura silenziosa con codice 0.
    add_test(NAME gui_headless_empty_arg
             COMMAND gitgraph --headless "")
    set_tests_properties(gui_headless_empty_arg PROPERTIES
                         PASS_REGULAR_EXPRESSION "errore:"
                         TIMEOUT 120)

    message(STATUS "GUI SDL3 abilitata: target gitgraph (eseguibile in build/gitgraph.exe)")
else()
    message(STATUS "GUI SDL3 non compilata (SDL3/SDL3_ttf assenti o GG_BUILD_GUI=OFF)")
endif()
