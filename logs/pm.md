# 專案管理進度

## 2026-12-07

- 建立 C17／CMake 專案與同一套子程序介面。Windows 使用 Win32 管線和 Job Object。Linux 和 macOS 共用 POSIX 程序群組。
- 實作 `team run`，支援即時輸出、指定工作目錄、逾時與中斷取消。加入模擬 AI 和三平台 GitHub Actions 設定。
- Windows（MinGW）與 Ubuntu（WSL）各跑完 5 項測試，全部通過。兩邊也實際用 `team run` 啟動 Git。Ubuntu 額外驗證中斷訊號使執行器回傳 130。
- macOS 尚未執行測試。專案尚無遠端儲存庫。下一步接上 Codex 與 Claude Code，保存對話 ID 並驗證一次交接。
- 依 Sean 指定，將桌面的 terminal project 設為後續開發目錄。已在該路徑重建，Windows 與 Ubuntu（WSL）各通過 5 項測試。
- Sean 建立 funshowme/terminal-ai-team。已連結桌面專案到 origin，將 C17 骨架、測試與三平台工作流程納入初次提交。
- 依 Sean 的試玩畫面修正接力審查輸出。互動終端機顯示常用 Markdown 格式，重導向保留原文，模型送出的終端控制碼會過濾。Windows 17/17、WSL Ubuntu 18/18，並用 Windows 偽終端核對實際粗體、項目符號及程式碼顏色。
- 依試玩回饋，審查標題和 Markdown 粗體加底線，不指定強調色。Windows 17/17、WSL Ubuntu 18/18，Windows 偽終端確認同時輸出粗體與底線。

## 2026-12-24

- 重新確認方向：目標是讓不同公司的 AI 扮演角色，在終端機裡互相聊天、一起工作，像 Grok Bot，但不限一家公司的模型。原本的程式是單向的審查流程（一家改程式、另一家看差異），角色之間不能對話，人也不能插話，所以重新設計。
- 改成角色聊天室。執行 `crossplay` 會打開聊天室，角色用 `@名字` 找隊友接手，各自記得之前的對話，人隨時可以插話或喊停。角色名單放在 `.crossplay/team.ini`。
- 舊指令 `run`、`relay`、`status`、`retry`、`send`、`ui` 都移除，換成 `crossplay`、`crossplay say`、`crossplay check`、`crossplay log`。舊程式留在 Git 紀錄裡。
- 新增 Grok，也可以用 `ai = custom` 接其他程式，例如 Ollama 的本機模型。
- 重新測試各家的權限。舊版用 agy 和 OpenCode 的 plan 模式當成唯讀，實際上擋不住改檔案和執行指令，現在改用各家真正會執行的禁止規則。MCP、Codex 的外掛和 Antigravity 的瀏覽器也擋下，因為它們不受沙箱限制。
- 名單裡的 AI、權限或程式改變時，要由人重新同意才會執行。
- 真實對話：Claude 分工、OpenCode 提點子、Codex 寫出猜數字遊戲、Antigravity 編譯並試玩，找到一個多餘的空白。額度或模型不能用時，代打也正常接手。
- 自動測試 14 項在 Windows（MinGW）全部通過。Linux（WSL）用記憶體檢查工具跑過 5 個 C 測試和聊天室畫面，沒有問題。
- 尚未測試：Grok 的真實帳號、macOS、Visual Studio。
- Sean 決定改名為 Crossplay（cross 是跨平台，play 是扮演），原名 Terminal AI Team。GitHub 專案已改成 funshowme/crossplay，舊網址會自動轉址。指令、設定資料夾 `.crossplay` 和環境變數 `CROSSPLAY_*` 一起改名。

## 2026-12-25

- 依 Sean 的要求拿掉預設角色。在新的資料夾第一次打開時，會一題一題問，請使用者自己創第一個角色，創好就存檔並進入聊天室。題目依序是稱呼（已經記得就跳過）、名字、由哪一家 AI 扮演、職務、個性、能做什麼。
- 聊天室新增 `/add`，用一樣的題目再創角色，馬上加入對話，最多 8 個。中途取消不會存任何東西。
- 代打自動選另一家有裝的 AI。可以執行指令的角色，會優先選執行前有檢查的那幾家。選到 OpenCode 加上可以執行指令時，畫面上會提醒。
- 自己創的角色不用再確認權限。如果回答題目的時候 `team.ini` 被別人改過，還是會要求確認。
- `crossplay say`、`check`、`log` 在還沒有角色時，會請使用者先執行 `crossplay`，不再自動建立名單。
- 已經有名單的資料夾照舊使用。用 Sean 之前試玩的資料夾複製一份測過，不用重新確認，`team.ini` 也沒有變。
- 新增兩組自動測試：`test_create` 檢查每一題的答案，`test_tui` 用假的終端機照人的方式操作整個程式。
- Windows（MinGW）15 項自動測試全部通過。Linux（WSL）沒有 CMake，所以手動編譯：7 個 C 測試加上記憶體檢查，另外用腳本跑過 `tests/cli.cmake` 的同樣 7 種情況，全部通過。兩邊也都用模擬終端機走過創角色、聊天和 `/add`。
- 新版先推上 GitHub 的 `feat/role-play-chat-room` 分支，再合併到 `main`，取代舊版。GitHub 的自動測試在 Windows（Visual Studio）和 Linux 都通過。第一次在 Linux 有 6 項指令測試失敗，原因是測試腳本改寫了路徑裡的空格，已經修好。
- 在 macOS 上改用 `select` 等待按鍵，因為系統說明寫 `poll` 不支援終端機。新增 `test_terminal`，用真的偽終端測 Linux 和 macOS 的按鍵。第一次在 GitHub 的 macOS 上執行時，讀按鍵正常，但 17 項測試有 1 項沒過：macOS 還原終端機設定時會自己加上 `PENDIN` 記號，測試卻要求前後完全一樣。已經改成只比較聊天室改過的設定。
- 尚未測試：用真的 AI 走一次新的創角色流程（只確認過會列出電腦上有裝的 AI）、在 macOS 上實際操作聊天室。
