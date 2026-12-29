string(RANDOM LENGTH 12 id)
string(ASCII 195 168 230 151 165 unicode)
set(repo "${CMAKE_CURRENT_BINARY_DIR}/repo ${unicode}-${id}")
set(ENV{GIT_CONFIG_GLOBAL} "NUL")
execute_process(COMMAND git init -q -b main "${repo}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND git -C "${repo}" -c user.name=Tester -c user.email=test@example.org
    commit --allow-empty -qm sample COMMAND_ERROR_IS_FATAL ANY)
file(WRITE "${repo}/HEAD" "test")
execute_process(COMMAND git -C "${repo}" -c user.name=Tester -c user.email=test@example.org
    tag -a -m first first COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND git -C "${repo}" -c user.name=Tester -c user.email=test@example.org
    -c advice.nestedTag=false tag -a -m outer outer first COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${GITGRAPH}" --headless --search outer "${repo}"
    COMMAND_ERROR_IS_FATAL ANY)
file(WRITE "${repo}/graph.cfg" "[invalid]\n")
execute_process(COMMAND "${GITGRAPH}" --headless --search "author:Tester message:sample"
    "${repo}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(REMOVE_RECURSE "${repo}")
if(NOT rc EQUAL 0 OR NOT out MATCHES "1 commit" OR NOT err MATCHES "invalid")
    message(FATAL_ERROR "Percorso UTF-8 o graph.cfg: ${rc} ${out} ${err}")
endif()
