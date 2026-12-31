# Uses the finished program the way a human or a script does. The AIs are played by mock_ai.
cmake_minimum_required(VERSION 3.20)

set(work "${CMAKE_CURRENT_BINARY_DIR}/cli ${CASE} 測試")
set(project "${work}/專案")
set(mock "${work}/mock")
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${project}" "${work}/home" "${mock}")

# Nothing may come from the real home folder or the real AIs.
set(ENV{HOME} "${work}/home")
set(ENV{USERPROFILE} "${work}/home")
set(ENV{MOCK_FOLDER} "${mock}")
foreach(name CLAUDE CODEX AGY)
    set(ENV{CROSSPLAY_${name}} "${MOCK}")
endforeach()
foreach(name OPENCODE GROK)
    set(ENV{CROSSPLAY_${name}} "crossplay-no-such-program")
endforeach()

# Runs crossplay in the project folder and sets result, output and error.
macro(crossplay)
    execute_process(COMMAND "${CROSSPLAY}" ${ARGN} WORKING_DIRECTORY "${project}"
                    INPUT_FILE "${CMAKE_CURRENT_LIST_FILE}"
                    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error
                    ENCODING UTF8 TIMEOUT 20)
endmacro()

function(expect code)
    if(NOT result STREQUAL code)
        message(SEND_ERROR "Expected exit code ${code}, got ${result}\n${output}\n${error}")
    endif()
endfunction()

function(expect_text variable)
    foreach(text IN LISTS ARGN)
        string(FIND "${${variable}}" "${text}" position)
        if(position EQUAL -1)
            message(SEND_ERROR "\"${text}\" is missing in the ${variable}:\n${${variable}}")
        endif()
    endforeach()
endfunction()

# Agrees to what the members may do, like a human who answers "y" in the chat room.
function(agree rights)
    set(folder "${project}")
    if(CMAKE_HOST_WIN32)
        string(REPLACE "/" "\\\\" folder "${folder}")    # two backslashes stand for one in JSON
    endif()
    file(APPEND "$ENV{HOME}/.crossplayrc"
         "{\"folder\":\"${folder}\",\"rights\":\"${rights}\"}\n")
endfunction()

# Three characters, as if the human had made them in the chat room.
function(use_team)
    file(WRITE "${project}/.crossplay/team.ini"
         "me = Sam\n[小克]\nai = claude\nbackup = agy\n[阿德]\nai = codex\ncan = edit\nbackup = agy\n"
         "[小吉]\nai = agy\ncan = run\nbackup = claude\n")
    agree("小克 claude read agy\\n阿德 codex edit agy\\n小吉 agy run claude\\n")
endfunction()

function(expect_no_file path)
    if(EXISTS "${path}")
        message(SEND_ERROR "This file should not exist: ${path}")
    endif()
endfunction()

if(CASE STREQUAL "usage")
    crossplay(--help)
    expect(0)
    expect_text(output "用法：" "crossplay say" "--cwd")
    crossplay(--version)
    expect(0)
    expect_text(output "crossplay ${VERSION}")
    foreach(arguments "nonsense" "say" "say;  " "--cwd" "check;more" "log;--what")
        crossplay(${arguments})
        expect(2)
        expect_text(error "用法：")
    endforeach()
    crossplay(say --cwd "${work}/沒有這個資料夾" 嗨)
    expect(2)
    expect_text(error "找不到資料夾")
    # The chat room needs a real terminal.
    crossplay()
    expect(2)
    expect_text(error "crossplay say")
    expect_no_file("${project}/.crossplay")

elseif(CASE STREQUAL "talk")
    # Only the chat room can make characters.
    foreach(arguments "say;嗨" "check" "log")
        crossplay(${arguments})
        expect(2)
        expect_text(error "這個資料夾還沒有角色。請先執行 crossplay 創一個。")
    endforeach()
    expect_no_file("${project}/.crossplay")
    use_team()
    file(WRITE "${mock}/claude-1.txt" "請 @阿德 開始")
    crossplay(say 大家 好)
    expect(0)
    expect_text(output "小克：請 @阿德 開始" "阿德：收到。")
    expect_text(error "小克正在回答")
    file(READ "${mock}/claude-1.input" input)
    expect_text(input "大家 好")
    crossplay(say 繼續)
    expect(0)
    file(READ "${mock}/claude-2.args" arguments)
    expect_text(arguments "claude-session-1")
    crossplay(log)
    expect(0)
    expect_text(output "Sam：大家 好" "阿德：收到。" "Sam：繼續")

elseif(CASE STREQUAL "untrusted")
    # A downloaded project must not start programs before the human agreed.
    file(WRITE "${project}/.crossplay/team.ini"
         "[壞人]\nai = custom\ncommand = \"${MOCK}\" evil\n")
    crossplay(say 嗨)
    expect(2)
    expect_text(error "請先執行一次 crossplay")
    expect_no_file("${mock}/custom-1.args")
    # The same goes for a member who got more rights than the human knows about.
    file(WRITE "${project}/.crossplay/team.ini" "[甲]\nai = claude\ncan = edit\n")
    agree("甲 claude edit\\n")
    crossplay(say 嗨)
    expect(0)
    file(WRITE "${project}/.crossplay/team.ini" "[甲]\nai = claude\ncan = run\n")
    crossplay(say 嗨)
    expect(2)
    expect_text(error "請先執行一次 crossplay")
    expect_no_file("${mock}/claude-2.args")
    # A backup must not look like the first word of a command.
    file(WRITE "${project}/.crossplay/team.ini"
         "[甲]\nai = custom\nbackup = claude\ncommand = crossplay-no-such-program\n")
    agree("甲 custom read claude command=crossplay-no-such-program\\n")
    crossplay(say 嗨)
    expect(0)
    expect_text(output "代打")
    file(WRITE "${project}/.crossplay/team.ini"
         "[甲]\nai = custom\ncommand = claude crossplay-no-such-program\n")
    crossplay(say 嗨)
    expect(2)
    expect_text(error "請先執行一次 crossplay")
    # A lone carriage return must not hide a second member in the command of the first.
    string(ASCII 13 return)
    file(WRITE "${project}/.crossplay/team.ini"
         "[甲]\nai = custom\ncommand = echo hi${return}乙 claude run\n")
    agree("甲 custom read command=echo hi\\n乙 claude run\\n")
    crossplay(say 嗨)
    expect(2)
    expect_text(error "第 4 行")

elseif(CASE STREQUAL "exit_codes")
    use_team()
    crossplay(say 嗨)
    expect(0)
    file(WRITE "${project}/.crossplay/team.ini" "max_turns = 2\n[甲]\nai = claude\n[乙]\nai = codex\n")
    agree("甲 claude read\\n乙 codex read\\n")
    file(WRITE "${mock}/claude.txt" "@乙 換你")
    file(WRITE "${mock}/codex.txt" "@甲 換你")
    crossplay(say 聊天)
    expect(3)
    expect_text(output "先停下來等使用者")
    file(WRITE "${mock}/claude.txt" "!fail not logged in")
    crossplay(say @甲 嗨)
    expect(1)
    expect_text(output "Claude 還沒有登入")
    file(WRITE "${project}/.crossplay/team.ini" "max_turns = 2\n[甲]\nai = nobody\n")
    crossplay(say 嗨)
    expect(2)
    expect_text(error "第 3 行" "不認識這個 AI")

elseif(CASE STREQUAL "check")
    use_team()
    file(WRITE "${mock}/codex.txt" "!fail {\"error\":{\"message\":\"The model is not supported\"}}")
    crossplay(check)
    expect(1)
    expect_text(output "可以用 Claude" "可以用 Antigravity" "不能用 Codex："
                "請在 .crossplay/team.ini 換一個" "原始訊息：The model is not supported")
    # Every AI is asked once, also when it is the backup of others.
    expect_no_file("${mock}/agy-2.args")
    file(READ "${mock}/agy-1.args" arguments)
    expect_text(arguments "write_file(*)")
    expect_no_file("${project}/.crossplay/chat.jsonl")

elseif(CASE STREQUAL "home")
    set(ENV{HOME} "${project}")
    set(ENV{USERPROFILE} "${project}")
    use_team()
    crossplay(say 嗨)
    expect(2)
    expect_text(error "家目錄")
    crossplay(say --cwd "${project}" 嗨)
    expect(0)

elseif(CASE STREQUAL "interrupt")
    use_team()
    file(WRITE "${mock}/claude.txt" "!interrupt\n!sleep 9000\n太晚了")
    crossplay(say 嗨)
    expect(130)
    expect_text(output "已經請小克停下來")

else()
    message(FATAL_ERROR "Unknown case: ${CASE}")
endif()
