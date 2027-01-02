# Crossplay

[English](README.en.md)

讓不同公司的 AI 扮演角色，在同一個終端機聊天室裡互相聊天、一起把事情做完。

你可以找 Claude 當產品經理、Codex 當工程師、Antigravity 當測試員、OpenCode 當設計師。大家看得到彼此說的話，會用 `@名字` 交接工作，也會說出不同意的理由。你隨時可以插話、指定誰回答，或請大家停下來。

## 三步開始

1. 選一家 AI，裝好它的[命令列工具](#一需要準備什麼)並登入。
2. [編譯並安裝 Crossplay](#二安裝)，再到你的專案資料夾執行 `crossplay`。
3. 如果同意讓這一隊改檔案、執行指令，按 Enter 就能開始聊。

## 看起來像這樣

![聊天室的畫面：左邊是三個角色和他們改過的檔案，右邊是對話，最下面是打字的地方](docs/chat-zh.png)

圖裡是示範用的對話。下面這段節錄自一次真實的對話（文字有刪減），三個角色背後是三家不同公司的 AI：

```text
阿碼 · 設計師（OpenCode）
  我提兩個點子：
  1. 冷熱提示：每猜一次，除了「太大／太小」，再跟上一猜比，告訴你「越來越近了」或「跑遠了」。
  …

阿德 · 工程師（Codex）
  guess.c 已完成：三種難度、限次倒數、冷熱提示、猜中評價和再玩一局；無效輸入不扣次數。
  我已檢查檔案內容，尚未編譯或試玩。
  @小吉 請先編譯，再試玩確認冷熱提示、勝敗流程及無效輸入不扣次數，回報結果。
  ↳ 改了 guess.c；執行了 3 個指令，最後是 Get-Content -Encoding UTF8 guess.c

小吉 · 測試員（Antigravity）
  編譯跟試玩都完成了！用 gcc -Wall -Wextra 編譯一次過、零警告……
  硬要挑個小毛病的話，只有 guess.c 第 88 行的 "距離和上次一樣。 " 句尾多了一個空白字元，完全不影響遊玩。
```

這個專案的靈感來自 xAI 的 [Grok Bot](https://docs.grok.com/grok-bot/overview)：幾個有名字、有職務的 AI 助手在同一個對話裡分工。差別是 Grok Bot 用自家的模型，這裡的每個角色可以接不同公司的 AI，而且在你自己的電腦和終端機裡執行。

名字裡的 cross 是「跨平台」，play 是「扮演」。指令是 `crossplay`，用純 C17 寫成，不需要安裝其他函式庫，支援 Windows、macOS 和 Linux。

## 一、需要準備什麼

### 1. AI 的命令列工具

命令列工具是在終端機裡打字操作的程式。`crossplay` 自己沒有 AI，它會去執行你電腦上已經安裝、已經登入的這些工具。至少要有一個；裝兩家以上，不同的 AI 才能互相聊天。

| AI | 名單裡的寫法 | 安裝說明 | 登入方式 |
| --- | --- | --- | --- |
| Claude Code | `claude` | [官方文件](https://code.claude.com/docs/en/setup) | 執行 `claude`，再輸入 `/login` |
| Codex | `codex` | [官方文件](https://learn.chatgpt.com/docs/codex/cli) | 執行 `codex login` |
| Antigravity | `agy` | [官方文件](https://antigravity.google/docs/getting-started/?tab=cli) | 執行一次 `agy`，照畫面登入 |
| OpenCode | `opencode` | [官方文件](https://opencode.ai/docs/) | 執行 `opencode auth login` |
| Grok | `grok` | [官方文件](https://docs.grok.com/build/overview) | 執行 `grok login` |

這五家以外，Crossplay 也認得 Gemini CLI、Cursor、GitHub Copilot 等三十幾種程式，寫在「十一、更多 AI」。

每次有角色說話，用的都是你在那一家的帳號和額度。

### 2. 編譯工具

下載現成的執行檔就不需要這些，自己編譯才要準備：

- Git（下載程式碼用）
- CMake 3.20 以上
- 支援 C17 的 C 編譯器：
  - Windows：Visual Studio，或 MSYS2 的 MinGW-w64 加上 Ninja
  - macOS：Xcode Command Line Tools（執行 `xcode-select --install`）
  - Linux 和 WSL：GCC 或 Clang

## 二、安裝

可以下載現成的執行檔，或自己編譯。

### 下載執行檔

在 [Releases](https://github.com/funshowme/crossplay/releases) 找最新的版本，下載適合你電腦的檔案，解壓縮後直接做步驟 3。還沒有發布任何版本時，那一頁是空的，請自己編譯。

| 檔名結尾 | 適合的電腦 |
| --- | --- |
| `windows-x64.zip` | Windows 10 和 11（x64） |
| `macos-universal.tar.gz` | macOS 11 以上，Apple 晶片和 Intel 都可以 |
| `linux-x64.tar.gz` | 64 位元 Intel 或 AMD 處理器的 Linux 和 WSL |

這些檔案沒有數位簽章（證明是誰做的電子印章），所以第一次執行時系統會跳出警告：

- Windows 顯示「Windows 已保護您的電腦」：按「其他資訊」，再按「仍要執行」。
- macOS 顯示無法打開或無法驗證：在解壓縮的資料夾裡執行 `xattr -d com.apple.quarantine crossplay`。

照做之前，先確認檔案是從上面那一頁下載的，而且沒有被換過。算出檔案的 SHA-256，和同一頁的 `SHA256SUMS.txt` 比對，要完全一樣：

```shell
# Windows（PowerShell）
(Get-FileHash 下載的檔案.zip).Hash.ToLower()

# macOS
shasum -a 256 下載的檔案.tar.gz

# Linux
sha256sum 下載的檔案.tar.gz
```

### 步驟 1：下載程式碼

```shell
git clone https://github.com/funshowme/crossplay.git
cd crossplay
```

### 步驟 2：編譯

Windows，用 Visual Studio：

```powershell
cmake -S . -B build
cmake --build build --config Release
```

執行檔是 `build\Release\crossplay.exe`。

Windows，用 MinGW 和 Ninja：

```powershell
cmake -S . -B build-windows -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-windows
```

執行檔是 `build-windows\crossplay.exe`。

macOS、Linux 和 WSL：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

執行檔是 `build/crossplay`。

### 步驟 3：讓每個資料夾都能執行 `crossplay`

PATH 是系統尋找程式的資料夾清單。把執行檔所在的資料夾加進去，之後在任何地方輸入 `crossplay` 都能執行。設定完要重開終端機。

Windows（PowerShell）：

```powershell
# 換成你電腦上 crossplay.exe 所在的資料夾
$crossplayDir = "C:\path\to\crossplay\build-windows"
$current = [Environment]::GetEnvironmentVariable("Path", "User")
if ($current -notlike "*$crossplayDir*") {
    [Environment]::SetEnvironmentVariable("Path", "$current;$crossplayDir", "User")
}
```

macOS 和 Linux：

```bash
# 換成你電腦上 crossplay 所在的資料夾。用 bash 的話，把 ~/.zshrc 改成 ~/.bashrc
echo 'export PATH="/path/to/crossplay/build:$PATH"' >> ~/.zshrc
```

## 三、第一次使用

```shell
cd 你的專案資料夾
crossplay
```

`crossplay` 會看你的電腦裝了哪些 AI，先幫你配好一隊：

- 第一節的 AI 有三家以上：產品經理、工程師和測試員，一家扮演一個。
- 有兩家：產品經理和工程師，一家扮演一個。
- 不到兩家：用第十一節的 AI 補到兩家。補不到的話，產品經理和工程師都由同一家扮演。

一家都找不到的時候，會請你自己創第一個角色，可以用別的 AI，也可以用自己的程式。

一打開預設是「寫程式」，按 Tab 或用滑鼠點可以在五隊之間換：

| 隊伍 | 適合什麼 | 誰可以改檔案 |
| --- | --- | --- |
| 寫程式 | 一起規劃、寫程式、測試 | 全部都能改檔案和執行指令 |
| 做報告 | 訂大綱、撰寫和審稿 | 企劃、撰稿人可以改檔案；審稿人只能看 |
| 準備考試 | 講解觀念、出題、整理筆記 | 只有助教可以改檔案；兩位老師只能看 |
| 抓錯誤 | 重現問題、找原因、修好並確認 | 全部都能改檔案和執行指令 |
| 說故事 | 推進劇情、扮演角色、製造轉折 | 全部只能看檔案 |

直接按 Enter 就是「用這一隊開始」，馬上可以聊天。想先調整就選「改一下」，想從第一個角色開始自己創就選「自己從頭創」。按 Esc 會離開，什麼都不會存。

**每張卡片上都會寫那個角色能做什麼。像「寫程式」這一隊，可以改這個資料夾裡的檔案，也能執行指令。**按下「用這一隊開始」就是同意。想保守一點的話，先選「改一下」，或進去之後打 `/permission`。

大家會先用你在這台電腦上的使用者名稱叫你，進去之後打 `/name` 就能改。

### 看懂畫面

- 左邊是所有角色，看得到誰正在回答、正在做什麼、已經多久。下面是這次聊天改過的檔案，也包括用指令新增或修改的檔案。視窗不到 90 欄寬的時候，角色會移到最上面那一行。
- 中間是對話。你說的話有底色，每個角色有自己的顏色。回答下面會寫這次改了哪些檔案、執行了哪些指令。
- 最下面是輸入框，框上寫著這句話要傳給誰。再下面是現在可以按的鍵。

滑鼠可以點名字、按鈕和選單，不用滑鼠也能做每一件事。視窗至少要 40 欄寬、12 行高。

### 哪些改過的檔案會列出來

角色執行過指令時，Crossplay 會比對回答前後的檔案，補上編輯工具沒列出的變動。

- 比的是檔案大小和修改時間。兩者都沒變就看不出來。別人同時改的也會算進去，刪掉的不列。
- 同一個子資料夾裡超過 10 個檔案有變，就只列資料夾名稱。`build`、`dist`、`out`、`obj`、`coverage`，以及名稱以 `build-` 或 `cmake-build-` 開頭的資料夾，改幾個檔案都只列資料夾名稱。
- 合計超過 20 項時，先把最上層的子資料夾各收成一項。還是太多就用 `./` 代表專案資料夾本身。
- `node_modules`、`.venv`、`venv`、`target`、`.next`、`.nuxt`、`.gradle`、`Pods` 只看資料夾本身有沒有新增或改過，不檢查裡面的檔案。
- `.git`、`.crossplay`、`.DS_Store` 和快取資料夾（`__pycache__`、`.pytest_cache`、`.mypy_cache`、`.ruff_cache`、`.cache`）都不列。沒有權限讀的資料夾也不列。
- 檔案和資料夾合計超過 100,000 個，或 2 秒內看不完，就只列用編輯工具改的檔案。

### 加角色和改角色

打 `/add`，或點「＋ 新角色」，會打開一張表。名字、職務和個性都先填好了，不滿意再改，按 Enter 就馬上加入對話。

- ↑ ↓ 換一格，← → 換選項。在 AI 那一格按空白鍵會列出全部，可以打字找。
- 每次打開都會重新找這台電腦有哪些 AI。剛裝好的不用重開 `crossplay`，也不用改設定。
- 最多 8 個角色，同一家 AI 可以扮演好幾個。
- `/edit 名字` 會打開一樣的表，可以改設定，也可以讓那個角色離開。
- `/permission` 可以一次調整每個角色能做什麼。
- `/team` 可以換成另一組現成的隊伍，例如 `/team 做報告`。現在的對話會收起來，原本的 `team.ini` 也會留一份在 `.crossplay/old`。想換回原本的隊伍，先關掉 Crossplay，再把那一份複製成 `.crossplay/team.ini`。
- 有人正在回答的時候也可以改，正在說話的角色會先把這一次說完。

### 確認 AI 都能用

```shell
crossplay check
```

`crossplay check` 會請每個 AI 各回一句話，代打也會問到。沒通過時會說明原因，例如還沒登入、額度用完，或帳號不能用那個模型。如果回答是空白的，會顯示「已連線，但沒有收到回答」，也算沒通過。

## 四、怎麼聊天

### 誰會回答

- 寫 `@名字` 可以指定誰回答，例如 `@阿德 請加上錯誤處理`。一次可以找好幾位，會照順序回答。
- `@大家` 會請每一位都回答。
- 也可以用 AI 的名字，例如 `@codex`。
- 沒有寫 `@` 的時候，會接著傳給你剛剛在對話的角色。如果最後說話的角色問了你問題，就傳給那個角色。都沒有的話，傳給名單上的第一位，也就是隊長。
- 輸入框上面會寫這句話要傳給誰，送出前可以先看一眼。按 Tab 或點名字可以換人。

角色也會用 `@名字` 找隊友接手，被找到的人會自動接著說話。同一時間只有一位在說話，所以不會有兩個 AI 同時改同一個檔案。

### 插話和停止

- 有人正在回答時也可以打字送出，對方說完後就會看到。
- 按 Esc 會請正在回答的人停下來，也會取消後面等著說話的人。
- 你每說一次話，角色最多接著說 12 次。到了會停下來等你，避免一直聊而用光額度。這時按 Enter 可以讓大家繼續。

### 按鍵

| 按鍵 | 功能 |
| --- | --- |
| Enter | 送出 |
| Alt+Enter 或 Ctrl+J | 換行 |
| Tab、Shift+Tab | 換一個人回答 |
| `@` 或 `/` | 打開名字或指令的選單，↑ ↓ 選擇，Enter 確定，Esc 關掉 |
| ↑ ↓ | 找以前說過的話 |
| PgUp、PgDn 或滑鼠滾輪 | 看前面的對話 |
| Esc | 請大家停下來 |
| F1 | 看說明 |
| Ctrl+C | 清空輸入框；沒有字的時候是停止，3 秒內再按一次會離開 |
| Ctrl+D | 輸入框沒有字時離開 |
| Ctrl+L | 重畫畫面 |

想用滑鼠選文字的話，按住 Shift 再拖曳（macOS 的終端機是 Fn，iTerm2 是 Option）。

### 聊天室裡的指令

| 指令 | 功能 |
| --- | --- |
| `/add` | 再加一個角色，也可以寫成 `/add 名字` |
| `/edit` | 改角色的設定，或讓角色離開，也可以寫成 `/edit 名字` |
| `/permission` | 調整每個角色能做什麼，也可以寫成 `/permission 名字` |
| `/team` | 換成另一隊，也可以寫成 `/team 隊名`；對話和原本的隊伍都會收進 `.crossplay/old` |
| `/who` | 看聊天室裡有誰，這次聊天各回答了幾次、用了多少 token |
| `/copy` | 複製上一則回答 |
| `/name` | 改大家怎麼叫你，也可以寫成 `/name 名字` |
| `/help` | 看說明 |
| `/new` | 收起現在的對話，重新開始 |
| `/stop` | 和 Esc 一樣 |
| `/quit` | 離開。對話會留著，下次接著聊 |

開頭是 `/` 加英文字的訊息（像 `/edit` 或 `/edit小艾`）會當成指令，拼錯了也不會傳給 AI。英文字後面緊接著數字或半形符號的不算，像 `/src/main.c`，會照常傳出去。真的想傳看起來像指令的句子，就在最前面加一個空格。

### 用量

AI 用 token 計算文字的量，一個 token 大約是一個字或一小段英文。`/who` 顯示的是這次聊天的合計，用 `/new` 重新開始就從零算起：

- 輸入：AI 讀進去的量，包含聊天規則、對話和它看過的檔案。重複讀到的內容也算在內，有些公司對這種內容收得比較便宜。
- 輸出：AI 寫出來的量，包含思考的部分。
- 那一家的工具有提供數字才會顯示，不會估算。只有一部分的回答有數字時，會寫明只計其中幾次。沒有回答成功的多半不算在內，所以實際用掉的可能多一點。

### 語言

系統的語言是中文時，畫面、說明和給 AI 的提示都用中文，其他語言用英文。想自己指定的話，執行時加上 `--lang zh` 或 `--lang en`，或把環境變數 `CROSSPLAY_LANG` 設成 `zh` 或 `en`。這只決定 `crossplay` 說什麼語言；AI 會用你說話的語言回答你。

有些 Linux 沒有設定語言（`LANG` 沒有值，或是 `C`、`C.UTF-8`），這時候會用中文。

## 五、角色名單

你創的角色都存在 `.crossplay/team.ini`。常用的設定在聊天室裡就能改，不用打開這個檔案。想改 `max_turns`、`timeout_minutes` 和 `effort`，或一次改很多東西時才需要。它是一般的文字檔，用任何編輯器都能改，最上面有每個設定的說明。改完存檔，重新執行 `crossplay` 就會生效。

```ini
me = 小明
max_turns = 12
timeout_minutes = 15

[小克]
ai = claude sonnet
role = 產品經理
persona = 沉穩、有條理。先弄清楚目標，把工作拆小後分給適合的隊友，最後替大家整理結論。
can = read
backup = agy

[阿德]
ai = codex
role = 工程師
persona = 動手派，說話直接。先看懂現有的東西再動手，做完會說清楚改了哪裡。
can = edit
effort = medium
backup = claude
```

最上面的設定：

| 設定 | 意思 | 沒有寫的話 |
| --- | --- | --- |
| `me` | 大家怎麼稱呼你 | 使用者 |
| `max_turns` | 你每說一次話，角色最多接著說幾次（1 到 100） | 12 |
| `timeout_minutes` | 每次回答最多幾分鐘（1 到 600） | 15 |

每個 `[名字]` 是一個角色，最多 8 個，第一個是隊長：

| 設定 | 意思 |
| --- | --- |
| `ai` | 由哪一家扮演，一定要寫，寫法在第一節和第十一節的表裡。後面可以加模型名稱，例如 `claude sonnet`。沒加就用預設的模型 |
| `role` | 職務 |
| `persona` | 個性和說話方式，寫得越清楚，角色越鮮明 |
| `can` | 能做什麼：`read`、`edit` 或 `run`，說明在下一節。沒有寫就是 `read` |
| `effort` | 思考多久：`low`、`medium` 或 `high`。有些 AI 沒有這個選項，例如 OpenCode，就會忽略 |
| `backup` | 選清單裡的另一家 AI 代打，後面可以加模型名稱。不能填 `acp` 或 `custom` |

同一家 AI 可以扮演好幾個角色，每個角色有各自的記憶。

### 代打

創角色時，如果電腦上還有第一節裡的別家 AI，Crossplay 會自動選一家當代打。用「其他 AI」或「其他」創角色時，想要代打就得自己選。想請第十一節的 AI 代打，也要自己選。用 `/edit` 可以換人或取消代打。

原本的 AI 沒安裝、沒登入、額度用完或不能用指定的模型時，代打會用同一個角色的身分回答。聊天室裡會說明原因。如果 AI 已經開始改檔案或執行指令，中途才出問題，Crossplay 不會自動重試，也不會換人重做，會請你先看看做到哪裡。看過之後說一聲「繼續」，就會接著做。

### 接其他程式

表裡的 AI 那一格，最後兩個選擇是給清單裡沒有的程式用的，要自己寫執行的指令。像 `./bot` 這樣的路徑從專案資料夾算起。

「**其他 AI**」是會說 ACP 的程式。ACP 是編輯器和 AI 之間的共通標準，這種角色可以看檔案、改檔案和執行指令。指令通常是程式的名字加上 `acp` 或 `--acp`，要看那個程式的說明。在名單裡是這樣：

```ini
[小波]
ai = acp
command = mybot --acp
role = 工程師
can = edit
```

「**其他**」適合只用文字聊天的程式。程式要能從標準輸入讀取對話，再印出回答。Crossplay 只傳送對話文字。程式會直接在專案資料夾裡執行，仍然能用你的帳號權限讀寫檔案或執行指令。請只用你信任的程式。下例用 [Ollama](https://ollama.com/) 在自己的電腦上執行模型。

```ini
[小歐]
ai = custom
command = ollama run gemma3:4b
role = 吐槽役
```

## 六、角色能做什麼

`can` 決定一個角色在專案資料夾裡的權限。這些限制由各家的工具自己執行，做法不太一樣。表格裡的「沙箱」是受限制的執行環境，在裡面執行的指令只能改到允許的地方。

| 設定 | Claude | Codex | Antigravity | OpenCode | Grok |
| --- | --- | --- | --- | --- | --- |
| `read`：只能看檔案 | 只有讀檔和搜尋的工具 | 不能寫入的沙箱 | 擋下改檔案和執行指令 | 擋下改檔案和執行指令 | 只有讀檔和搜尋的工具 |
| `edit`：可以改檔案 | 多了改檔案的工具 | 只能寫入專案和暫存資料夾的沙箱，**也能在裡面執行指令** | 擋下執行指令 | 擋下執行指令 | 沒有執行指令的工具 |
| `run`：可以改檔案和執行指令 | 指令先由 Claude 檢查 | 和 `edit` 一樣 | 指令在沙箱裡執行，要到沙箱外會先檢查 | **直接執行，沒有沙箱也沒有檢查** | 指令先由 Grok 檢查 |

第十一節的 AI 和「其他 AI」都用 ACP。**Crossplay 沒辦法保證它們照權限做。** 選到它們時，畫面上會提醒你。改檔案或執行指令前要不要先問，由 AI 自己決定。它先問的話，Crossplay 會照 `can` 回答。如果是專案資料夾以外的檔案，只有 `run` 才會答應。改了這類角色的權限後，下次輪到它回答時，Crossplay 會開一段新對話，再把最近的聊天內容傳給它。

使用前請知道：

- 開始前先用 Git 存一次檔（commit），改壞了才能還原。
- 只在你信任的資料夾裡使用。各家工具會讀專案裡的設定檔，有些設定檔可以讓它們執行程式。
- `read` 是不能改檔案，不是只能看這個資料夾。有些 AI 還是讀得到別的地方的檔案。
- OpenCode 的 `run` 沒有任何檢查，請特別小心。創角色時選到這個組合，畫面上會提醒你。
- Codex 在沙箱裡執行的指令不能連網路，所以下載套件這類工作會失敗。
- Ubuntu 24.04 以後的版本預設不讓 Antigravity 建立沙箱，它就只能改檔案，不能執行指令，聊天室也會告訴你。想開放的話，照[官方說明](https://antigravity.google/docs/sandbox/#ubuntu-apparmor-user-namespace-restriction)只替 `agy` 加一個 AppArmor 設定檔。
- MCP 讓 AI 使用信箱、GitHub 等外部服務。上面的權限管不到這些服務，所以表裡五家 AI 的 MCP 工具，Crossplay 全部擋下。用 ACP 的 AI 就算先問，Crossplay 也不一定認得出那是 MCP 工具。請在那個 AI 的設定裡關掉不想讓它用的 MCP 伺服器。
- 你在聊天室裡創的和改的角色不用再確認。如果是 `team.ini` 裡的 AI、權限或執行的程式改變了，`crossplay` 會列出每個角色能做什麼，請你同意一次。這樣別人的專案，或是 AI 自己，都不能偷偷給角色更多權限。
- 各家工具還是會讀你的個人設定檔，例如 `CLAUDE.md` 和 `AGENTS.md`。

## 七、寫在腳本裡

| 指令 | 功能 |
| --- | --- |
| `crossplay say 訊息` | 說一句話，等大家回答完就結束 |
| `crossplay check` | 請每個 AI 回一句話，確認都能使用 |
| `crossplay log` | 印出全部的對話 |
| `--cwd 資料夾` | 使用別的專案資料夾，可以加在上面每個指令後面 |
| `--lang zh` 或 `--lang en` | 用中文或英文，也可以加在每個指令後面 |

這些指令不會自己建立角色。資料夾裡還沒有角色的話，會請你先執行 `crossplay` 創一個。

例如：

```shell
crossplay say --cwd ./my-project "@阿德 請把 README 的錯字改好"
```

回答印在標準輸出，「正在回答」這類提示印在標準錯誤輸出，所以可以用 `>` 只把回答存成檔案。

結束時的代碼：

| 代碼 | 意思 |
| --- | --- |
| 0 | 順利完成 |
| 1 | 有角色沒辦法回答，或對話沒辦法存檔 |
| 2 | 指令寫錯、還沒有角色，或名單有問題 |
| 3 | 達到 `max_turns`，還有人等著說話 |
| 130 | 被 Ctrl+C 停止，或在開始聊天前就離開 |

## 八、資料放在哪裡

| 位置 | 內容 |
| --- | --- |
| `.crossplay/team.ini` | 角色名單 |
| `.crossplay/chat.jsonl` | 現在的對話和每次回答的用量，每行一則訊息 |
| `.crossplay/old/` | 用 `/new` 收起來的舊對話 |
| 家目錄的 `.crossplayrc` | 你的名字，以及你在每個專案同意過的權限 |

`.crossplay` 資料夾裡有自己的 `.gitignore`，所以對話不會被 Git 存進專案。

除了各家的命令列工具，`crossplay` 不會把資料傳到其他地方。對話和檔案內容會由那些工具傳給各家的 AI，和你平常直接使用時一樣。

## 九、常見問題

**我在 Codex 裡選的模型沒有生效。** 為了不啟用外部服務，`crossplay` 不會讀 Codex 的個人設定檔 `config.toml`。想指定模型請寫在名單裡，例如 `ai = codex gpt-6-astra`。

**出現「不能用現在這個模型」。** 有些模型不開放給你的帳號或方案。用 `/edit` 換一個模型，或把模型名稱刪掉，改用預設的模型。

**出現「用量到上限了」。** 等額度恢復，或用 `/edit` 選一家代打。想省額度的話，可以在名單裡把 `effort` 改成 `low`、把 `max_turns` 調小，或少用 `@大家`。

**角色一直互相聊天，停不下來。** 按 Esc。角色之間聊到 `max_turns` 次也會自動停。

**改了名單以後 `crossplay say` 不能用。** 權限改變後要重新確認。先執行一次 `crossplay`，看過名單，選「同意，開始聊」。

**畫面上出現奇怪的符號，或不能用滑鼠。** 請改用 Windows Terminal，或其他支援 UTF-8 的終端機。

**`/copy` 之後貼不出來。** 有些終端機不讓程式使用剪貼簿，有些要先在設定裡打開。按住 Shift 用滑鼠選文字，再用終端機自己的複製就可以。

**工具不在 PATH 裡。** 可以用 `CROSSPLAY_CLAUDE`、`CROSSPLAY_CODEX`、`CROSSPLAY_AGY`、`CROSSPLAY_OPENCODE` 或 `CROSSPLAY_GROK` 這幾個環境變數指定程式的位置。別的 AI 沒有這種變數，請選「其他 AI」，在指令裡寫完整的程式路徑和需要的參數。

**Windows 上裝好了，還是找不到或打不開。** Crossplay 支援 `.exe` 和用 npm 安裝的程式。它會讀取 npm 的 `.cmd` 啟動檔，找出要執行的程式。無法辨識的 `.cmd` 會跳過，也不會執行 `.bat` 或 `.ps1`。選「其他 AI」時，如果路徑裡有空格，只把路徑放進雙引號，後面接工具需要的參數。例如 `"C:\Program Files\MyBot\bot.exe" --acp`。

## 十、給想改程式的人

程式碼都在 `src`，分成四層，下面的不會用到上面的：

| 層 | 檔案 | 工作 |
| --- | --- | --- |
| 畫面 | `main.c` `tui.c` `start.c` `form.c` `allow.c` `talk.c` `side.c` `menu.c` `view.c` `draw.c` `screen.c` `editor.c` `keys.c` `terminal*.c` | 指令、第一頁、聊天室、角色和權限的表、選單、按鍵和終端機 |
| 聊天室 | `room.c` `prompt.c` `chat.c` `team.c` `lineup.c` `setup.c` `home.c` | 輪到誰說話、要告訴 AI 什麼、對話紀錄、配隊、存名單和記住同意過的權限 |
| AI | `turn.c` `ai.c` `ai_*.c` `acp.c` | 執行各家的工具，把輸出整理成同一種格式 |
| 基礎 | `process*.c` `files*.c` `json.c` `text.c` `buffer.c` `lang.c` | 執行程式、檔案、JSON、文字、語言 |

想加入新的 AI，先看它會不會說 ACP。會的話，在 `ai.c` 最上面的表格加一行就好，兩份 README 的表也要加，測試會檢查。不會的話，寫一個 `ai_名稱.c`，裡面有兩個函式：一個決定要用什麼參數執行，一個讀懂它印出來的事件，再把它加進同一張表格。

畫面上的文字都寫成 `T("中文", "English")`，兩種語言放在一起，改的時候請一起改。

畫面先畫在一張格子裡（`screen.c`），再只送出有改變的格子。

測試用假的 AI（`tests/mock_ai.c`），不需要帳號，也不會用到額度。畫面的測試用假的終端機（`tests/fake_terminal.c`），檢查真正看得到的內容：

```shell
# macOS、Linux 和 WSL
ctest --test-dir build --output-on-failure

# Windows，用 Visual Studio
ctest --test-dir build -C Release --output-on-failure

# Windows，用 MinGW 和 Ninja
ctest --test-dir build-windows --output-on-failure
```

`tests/events` 裡是 Claude Code、Codex、Antigravity 和 OpenCode 真實輸出的紀錄（刪短過），用來檢查程式有沒有讀對。

### 實際測過的版本

2026 年 12 月在 Windows 11 上，用真的帳號測過 Claude Code 2.1.331、Codex 0.153.4、Antigravity CLI 1.5.25 和 OpenCode 2.6.6，也測過用 Ollama 執行的本機模型。

2027 年 1 月在 Linux 上，用真的帳號測過 Claude Code 2.1.358、Codex 0.180.0、Antigravity CLI 1.6.7 和 OpenCode 2.4.2：創角色、聊天、接續對話和用量。前三家也測過改檔案。新的畫面用 Claude Code、Codex、Antigravity 和 OpenCode 2.7.0 試過，也在 herdr 裡試過。ACP 測過哪些程式，寫在第十一節。

還沒有測過的部分：

- Grok 1.0.34 只確認過參數和「還沒登入」的訊息，沒有用真的帳號聊過。
- WSL 只用假的 AI 測過。
- macOS 和 Visual Studio 還沒有試過真的對話。
- 新的畫面還沒有在真的 Windows 和 macOS 上試過。

各家工具的輸出格式之後可能會改，遇到問題請先執行 `crossplay check`。

## 十一、更多 AI

很多 AI 工具會說 [ACP](https://agentclientprotocol.com/)（Agent Client Protocol），這是編輯器和 AI 之間的共通標準。Crossplay 用它和下面的程式說話。

- 打開「新角色」時，Crossplay 會在 PATH 裡找這些程式，不會先執行或下載。Crossplay 目前打不開 Cursor 的 Windows 啟動檔，所以在 Windows 上不會列出 Cursor。
- 偵測到還沒登入時，聊天室會提示登入方式。下表寫「照它的說明」的，請點 AI 名稱查看官方說明。Crossplay 不會向你要密碼或金鑰。
- 權限沒辦法保證，原因在第六節。
- 表裡沒有的程式，用「其他 AI」自己寫指令，見第五節的「接其他程式」。
- 有幾家的程式名字，別的工具也會用，例如 `goose` 和 `duo`。所以它們不會自動配進隊伍，要你自己選。

### 實際測過

2027 年 1 月在 Linux 上，用真的帳號測過這兩個程式，都是當「其他 AI」用：

| 指令 | 測過什麼 |
| --- | --- |
| `agy acp`（Antigravity CLI 1.6.7） | 聊天、接著上次的對話、看檔案、改檔案、執行指令，執行到一半也能停下來。設成只能看檔案時，它沒有改檔案。執行指令前會先問，但是**改檔案前不會問**，連專案裡指到外面的連結也照改 |
| `opencode acp`（OpenCode 2.7.0） | 聊天、看檔案、執行指令，執行到一半也能停下來。設成只能看檔案時，它沒有改檔案，但是**沒有先問就執行了一個指令** |

平常請直接選 Antigravity 和 OpenCode。那兩份是專門為它們寫的，權限管得比較好，用量的數字也比較完整。

### 照公開資料加的，還沒測過

| AI | 名單裡的寫法 | 要找的程式 | 登入方式 |
| --- | --- | --- | --- |
| [Amp](https://github.com/tao12345666333/amp-acp) | `amp-acp` | `amp-acp` | 執行 `amp login` |
| [Auggie CLI](https://www.augmentcode.com/) | `auggie` | `auggie` | 執行 `auggie login` |
| [Autohand Code](https://github.com/autohandai/code-cli/blob/main/docs/guides/ACP.md) | `autohand` | `autohand` | 執行 `autohand --login` |
| [Bob](https://bob.ibm.com) | `bob` | `bob` | 執行 `bob` |
| [Cline](https://cline.bot/cli) | `cline` | `cline` | 執行 `cline auth` |
| [Codebuddy Code](https://www.codebuddy.cn/cli/) | `codebuddy-code` | `codebuddy` | 執行 `codebuddy` |
| [Cortex Code](https://docs.snowflake.com/en/user-guide/cortex-code/cortex-code) | `cortex-code` | `cortex` | 執行 `cortex auth login` |
| [crow-cli](https://crow-ai.dev) | `crow-cli` | `crow-cli` | 執行 `crow-cli init` |
| [Cursor](https://cursor.com/cli) | `cursor` | `cursor-agent` | 執行 `cursor-agent login` |
| [DeepAgents](https://docs.langchain.com/oss/javascript/deepagents/overview) | `deepagents` | `deepagents-acp` | 照它的說明 |
| [Devin](https://docs.devin.ai/cli) | `devin` | `devin` | 執行 `devin auth login` |
| [DimCode](https://dimagent.cn/) | `dimcode` | `dimcode` | 照它的說明 |
| [Dirac](https://dirac.run) | `dirac` | `dirac` | 執行 `dirac auth` |
| [Gemini CLI](https://geminicli.com) | `gemini` | `gemini` | 執行 `gemini` |
| [GitHub Copilot](https://github.com/features/copilot/cli/) | `github-copilot-cli` | `copilot` | 執行 `copilot login` |
| [GitLab Duo](https://docs.gitlab.com/user/gitlab_duo_cli/use/#use-the-gitlab-duo-cli-in-an-acp-client) | `gitlab-duo` | `duo` | 執行 `glab auth login` |
| [GLM Agent](https://github.com/stefandevo/glm-acp-agent) | `glm-acp-agent` | `glm-acp-agent` | 執行 `glm-acp-agent --setup` |
| [goose](https://block.github.io/goose/) | `goose` | `goose` | 執行 `goose configure` |
| [Harn](https://harnlang.com) | `harn` | `harn` | 照它的說明 |
| [Junie](https://junie.jetbrains.com) | `junie` | `junie` | 執行 `junie` |
| [Kilo](https://kilo.ai/) | `kilo` | `kilo` | 執行 `kilo auth` |
| [Kimchi](https://kimchi.dev) | `kimchi` | `kimchi` | 執行 `kimchi login` |
| [Kimi Code](https://moonshotai.github.io/kimi-code/) | `kimi-code` | `kimi` | 執行 `kimi` |
| [Kiro CLI](https://kiro.dev/docs/cli/acp/) | `kiro` | `kiro-cli` | 執行 `kiro-cli login` |
| [MiniMax Code](https://agent.minimax.io) | `minimax-code` | `mcode` | 執行 `mcode login` |
| [Minion Code](https://github.com/femto/minion-code) | `minion-code` | `minion-code` | 照它的說明 |
| [Mistral Vibe](https://mistral.ai/products/vibe) | `mistral-vibe` | `vibe-acp` | 執行 `vibe` |
| [Muse Code](https://dev.meta.ai/docs/muse-code) | `muse-code` | `muse` | 執行 `muse` |
| [Nova](https://www.compassap.ai/portfolio/nova.html) | `nova` | `nova` | 執行 `nova setup` |
| [pi ACP](https://github.com/svkozak/pi-acp) | `pi-acp` | `pi-acp` | 照它的說明 |
| [Poolside](https://poolside.ai) | `poolside` | `pool` | 執行 `pool login` |
| [Qwen Code](https://qwenlm.github.io/qwen-code-docs/en/users/overview) | `qwen-code` | `qwen` | 執行 `qwen` |
| [Stakpak](https://stakpak.dev) | `stakpak` | `stakpak` | 執行 `stakpak auth login` |

## 參考資料

- [Grok Bot 介紹](https://docs.grok.com/grok-bot/overview)、[Grok Bot 的群組聊天](https://docs.grok.com/grok-bot/chat-and-collaboration)
- [Claude Code 命令列參考](https://code.claude.com/docs/en/cli-reference)
- [Codex 命令列工具](https://learn.chatgpt.com/docs/codex/cli)
- [Antigravity 的 headless 模式](https://antigravity.google/docs/cli/headless/)、[沙箱](https://antigravity.google/docs/sandbox/)、[權限](https://antigravity.google/docs/permissions/)
- [OpenCode 命令列工具](https://opencode.ai/docs/cli/)、[權限](https://opencode.ai/docs/permissions/)

## 授權

Crossplay 用 [MIT 授權](LICENSE)：可以自由使用、修改和散布，包括商業用途，只要保留授權聲明。
