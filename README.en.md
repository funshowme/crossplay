# Crossplay

[繁體中文](README.md)

Let AIs from different companies play characters who chat with each other in one terminal chat room, and get work done together.

Claude can be your product manager, Codex your engineer, Antigravity your tester and OpenCode your designer. They all see what the others say, hand over work with `@name`, and tell each other why when they disagree. You can join in at any time, choose who answers, or ask everybody to stop.

## Start in three steps

1. Choose an AI, install its [command-line tool](#1-what-you-need) and sign in.
2. [Build and install Crossplay](#2-installation), then run `crossplay` in your project folder.
3. If you agree to let the team edit files and run commands, press Enter to start chatting.

## What it looks like

![The chat room: three characters and the files they changed on the left, the conversation on the right, and the place to type at the bottom](docs/chat-en.png)

The conversation in the picture is only an example. This is part of a real one (shortened, and translated from Chinese). AIs from three companies play the three characters:

```text
Ama · Designer (OpenCode)
  Two ideas:
  1. Warmer or colder: after every guess, do not only say "too high" or "too low". Also compare it
     with the last guess and say "getting closer" or "getting further away".
  …

Ade · Engineer (Codex)
  guess.c is done: three levels, a limit on guesses, warmer/colder hints, a comment when you win
  and another round. Invalid input does not use up a guess.
  I read the file again, but I have not compiled or played it yet.
  @Gigi please compile it, then try the hints, winning and losing, and invalid input, and report back.
  ↳ changed guess.c; ran 3 commands, the last one: Get-Content -Encoding UTF8 guess.c

Gigi · Tester (Antigravity)
  Compiled and played! gcc -Wall -Wextra passes at the first try without warnings…
  If I have to find something: on line 88 of guess.c there is one space too many after "The same
  distance as before. ". It does not change the game at all.
```

The idea comes from [Grok Bot](https://docs.grok.com/grok-bot/overview) by xAI, where AI assistants with names and jobs share the work in one conversation. Grok Bot uses its own models. Here every character can be an AI from another company, and everything runs in the terminal of your own computer.

"Cross" stands for cross-platform and "play" for role play. The command is `crossplay`. It is written in plain C17, needs no other libraries, and supports Windows, macOS and Linux.

## 1. What you need

### 1. Command-line tools of the AIs

A command-line tool is a program that you use by typing in a terminal. `crossplay` has no AI of its own. It runs the tools that are installed on your computer and already signed in. You need at least one, and two or more from different companies if you want different AIs to talk to each other.

| AI | Word in the team file | How to install it | How to sign in |
| --- | --- | --- | --- |
| Claude Code | `claude` | [Documentation](https://code.claude.com/docs/en/setup) | Run `claude`, then type `/login` |
| Codex | `codex` | [Documentation](https://learn.chatgpt.com/docs/codex/cli) | Run `codex login` |
| Antigravity | `agy` | [Documentation](https://antigravity.google/docs/getting-started/?tab=cli) | Run `agy` once and follow the steps |
| OpenCode | `opencode` | [Documentation](https://opencode.ai/docs/) | Run `opencode auth login` |
| Grok | `grok` | [Documentation](https://docs.grok.com/build/overview) | Run `grok login` |

Besides these five, Crossplay knows more than 30 other programs, such as Gemini CLI, Cursor and GitHub Copilot. They are listed in "11. More AIs".

Whenever a character speaks, it uses your account and your quota at that company.

### 2. Tools to compile it

You only need these if you compile it yourself instead of downloading the program:

- Git, to download the code
- CMake 3.20 or newer
- A C compiler that supports C17:
  - Windows: Visual Studio, or MinGW-w64 from MSYS2 together with Ninja
  - macOS: Xcode Command Line Tools (run `xcode-select --install`)
  - Linux and WSL: GCC or Clang

## 2. Installation

Download the finished program, or compile it yourself.

### Download the program

Look for the newest version under [Releases](https://github.com/funshowme/crossplay/releases), download the file for your computer, unpack it and go on with step 3. If nothing has been released yet, that page is empty. Please compile it yourself then.

| End of the file name | For |
| --- | --- |
| `windows-x64.zip` | Windows 10 and 11 (x64) |
| `macos-universal.tar.gz` | macOS 11 or newer, with Apple silicon or Intel |
| `linux-x64.tar.gz` | Linux and WSL with a 64-bit Intel or AMD processor |

These files have no digital signature (an electronic proof of who made them), so your system warns you the first time:

- Windows says "Windows protected your PC": click "More info" and then "Run anyway".
- macOS says that it cannot be opened or checked: run `xattr -d com.apple.quarantine crossplay` in the folder where you unpacked it.

Before you do that, make sure that the file is from the page above and that nobody changed it. Its SHA-256 has to be exactly the one in `SHA256SUMS.txt` on the same page:

```shell
# Windows (PowerShell)
(Get-FileHash downloaded-file.zip).Hash.ToLower()

# macOS
shasum -a 256 downloaded-file.tar.gz

# Linux
sha256sum downloaded-file.tar.gz
```

### Step 1: Download the code

```shell
git clone https://github.com/funshowme/crossplay.git
cd crossplay
```

### Step 2: Compile

Windows with Visual Studio:

```powershell
cmake -S . -B build
cmake --build build --config Release
```

The program is `build\Release\crossplay.exe`.

Windows with MinGW and Ninja:

```powershell
cmake -S . -B build-windows -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-windows
```

The program is `build-windows\crossplay.exe`.

macOS, Linux and WSL:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The program is `build/crossplay`.

### Step 3: Make `crossplay` work in every folder

PATH is the list of folders where your system looks for programs. Add the folder with the program to it, and `crossplay` works everywhere. Open a new terminal afterwards.

Windows (PowerShell):

```powershell
# Change this to the folder with crossplay.exe on your computer
$crossplayDir = "C:\path\to\crossplay\build-windows"
$current = [Environment]::GetEnvironmentVariable("Path", "User")
if ($current -notlike "*$crossplayDir*") {
    [Environment]::SetEnvironmentVariable("Path", "$current;$crossplayDir", "User")
}
```

macOS and Linux:

```bash
# Change this to the folder with crossplay on your computer. With bash, use ~/.bashrc instead of ~/.zshrc
echo 'export PATH="/path/to/crossplay/build:$PATH"' >> ~/.zshrc
```

## 3. The first time

```shell
cd your-project-folder
crossplay
```

`crossplay` looks at which AIs your computer has and puts a team together for you:

- Three or more AIs of section 1: a product manager, an engineer and a tester, each played by another AI.
- Two: a product manager and an engineer, each played by another AI.
- Fewer than two: AIs of section 11 join until there are two. If there is still only one AI, it plays both the product manager and the engineer.

When it finds no AI at all, it asks you to make the first character yourself, with another AI or a program of your own.

It starts on Coding, and Tab or a click switches among five ready-made teams:

| Team | Good for | Who may change files |
| --- | --- | --- |
| Coding | Planning, writing and testing code | All can change files and run commands |
| Report | Outlining, writing and reviewing | Planner and writer can change files; editor only reads |
| Exam | Explaining, quizzing and taking notes | Only the tutor can change files; the others only read |
| Bug hunt | Reproducing, fixing and checking bugs | All can change files and run commands |
| Story | Telling a story with characters and twists | All only read files |

Just press Enter for "Use this team" and start to chat. Choose "Change it" to adjust something first, or "Make my own" to start with a character of your own. Esc leaves without saving anything.

**Every card says what that character may do. The Coding team, for example, can change the files in this folder and run commands.** With "Use this team" you agree to that. If you want to be more careful, choose "Change it" first, or type `/permission` later.

Everybody calls you by your user name on this computer at first. Type `/name` in the chat room to change it.

### What you see

- On the left are all characters: who is answering, what they are doing and for how long. Below are the files changed in this chat, including those created or changed by commands. In a window with less than 90 columns, the characters move into the first line.
- In the middle is the conversation. Your own messages have a background, and every character has a color. Below an answer you see which files it changed and which commands it ran.
- At the bottom is the input, and above it stands who will get your message. Below it are the keys that you can use right now.

You can click on names, buttons and menus, but everything also works without a mouse. The window needs at least 40 columns and 12 lines.

### Which changed files are listed

When a character runs a command, Crossplay compares the files before and after the reply to find changes that the editing tools missed.

- Crossplay checks file sizes and modification times. If both stay the same, the change goes unnoticed. Changes other people make at the same time count too. Deleted files are left out.
- If more than 10 files change in one subfolder, you see only the folder name. This also applies to any number of changes in `build`, `dist`, `out`, `obj`, `coverage` and folders whose names start with `build-` or `cmake-build-`.
- If the list has more than 20 items, each top-level folder gets a single entry. If the list is still too long, `./` stands for the project folder itself.
- For `node_modules`, `.venv`, `venv`, `target`, `.next`, `.nuxt`, `.gradle` and `Pods`, Crossplay checks only whether the folder itself is new or has changed. It skips the files inside.
- Crossplay leaves out `.git`, `.crossplay`, `.DS_Store`, cache folders (`__pycache__`, `.pytest_cache`, `.mypy_cache`, `.ruff_cache` and `.cache`) and folders it has no permission to read.
- If there are more than 100,000 files and folders in all, or if looking through them takes over 2 seconds, you see only the files changed with editing tools.

### More characters, and changes

Type `/add`, or click on "+ New character", to open a table. Name, job and personality are already filled in, so change only what you like. Enter lets the character join at once.

- ↑ ↓ go to another line, ← → switch between choices. In the line for the AI, the space bar lists all of them, and you can type to search.
- The table looks for the AIs on this computer every time it opens. A new one is there without restarting `crossplay` and without any setting.
- There can be up to 8 characters, and one AI can play several of them.
- `/edit name` opens the same table to change a character, or to let it leave.
- `/permission` changes what everybody may do in one place.
- `/team` switches to another ready-made team, for example `/team Report`. This chat is put away, and a copy of the old `team.ini` stays in `.crossplay/old`. To get the old team back, close Crossplay and copy that file to `.crossplay/team.ini`.
- This also works while somebody is answering. Whoever speaks finishes that answer first.

### Check that all AIs work

```shell
crossplay check
```

`crossplay check` asks each AI for a short reply, including the backups. If a check fails, it tells you why. You might need to sign in, or your account might be out of quota or lack access to the model. A blank reply also fails the check. Crossplay tells you it connected but received no answer.

## 4. How to chat

### Who answers

- Write `@name` to choose who answers, for example `@Ade please add error handling`. You can name several, and they answer in this order.
- `@everyone` asks all of them.
- The name of an AI works too, for example `@codex`.
- Without an `@`, your message goes to the character you were just talking to. If the last one who spoke asked you something, it goes there. Otherwise it goes to the first one in your team, who leads it.
- Above the input it says who will get your message, so you can check before you send it. Press Tab or click on a name to choose somebody else.

Characters also use `@name` to call each other, and whoever is called goes on by itself. Only one speaks at a time, so two AIs never change the same file at once.

### Joining in and stopping

- You can send messages while somebody is answering. They see them when they are done.
- Esc asks the one who is answering to stop, and cancels everybody who is waiting to speak.
- After each of your messages the characters speak up to 12 times. Then they stop and wait for you, so that they do not use up your quota. Press Enter to let them go on.

### Keys

| Key | What it does |
| --- | --- |
| Enter | Send |
| Alt+Enter or Ctrl+J | New line |
| Tab, Shift+Tab | Choose somebody else to answer |
| `@` or `/` | Open the menu with names or commands. ↑ ↓ choose, Enter takes one, Esc closes it |
| ↑ ↓ | Look for something you said before |
| PgUp, PgDn or the mouse wheel | Look back at the conversation |
| Esc | Ask everybody to stop |
| F1 | See the help |
| Ctrl+C | Clear the input. When it is empty: stop, and leave if you press it again within 3 seconds |
| Ctrl+D | Leave, when the input is empty |
| Ctrl+L | Draw the screen again |

To select text with the mouse, hold Shift while you drag (Fn in the Terminal of macOS, Option in iTerm2).

### Commands in the chat room

| Command | What it does |
| --- | --- |
| `/add` | Make another character, also as `/add name` |
| `/edit` | Change a character or let it leave, also as `/edit name` |
| `/permission` | Choose what everybody may do, also as `/permission name` |
| `/team` | Change to another team, also as `/team name`; the chat and old team stay in `.crossplay/old` |
| `/who` | See who is in the chat room, how often each one answered in this chat and how many tokens that took |
| `/copy` | Copy the last answer |
| `/name` | Change what everybody calls you, also as `/name name` |
| `/help` | See the help |
| `/new` | Put this conversation away and start a new one |
| `/stop` | The same as Esc |
| `/quit` | Leave. The conversation stays and goes on next time |

A message that starts with `/` and English letters, such as `/edit` or `/edit Ade`, is a command. It never goes to an AI, even when it is misspelled. When a digit or a sign follows the letters, as in `/src/main.c`, it is not a command and is sent as usual. To send a message that looks like a command, put a space in front of it.

### Usage

AIs count text in tokens. One token is about one short word or a part of a longer one. `/who` shows the total of this chat, and `/new` starts again from zero:

- Input: what the AI took in, with the rules of the chat, the conversation and the files it looked at. Text that it read again counts again. Some companies charge less for that.
- Output: what the AI produced, including its thinking.
- You only see numbers that the tool of that company reports. Nothing is estimated. If only some of the answers came with numbers, it says how many were counted. Attempts without an answer are mostly not counted, so the real usage can be a little higher.

### Language

If the language of your system is Chinese, the screen, the help and what the AIs are told are in Chinese. Otherwise they are in English. To choose yourself, add `--lang en` or `--lang zh`, or set the environment variable `CROSSPLAY_LANG` to `en` or `zh`. This is only the language of `crossplay`. The AIs answer in the language that you speak.

On some Linux systems no language is set (`LANG` is missing, `C` or `C.UTF-8`). There you get Chinese, so please use `--lang en` or `CROSSPLAY_LANG=en`.

## 5. The team file

Your characters are saved in `.crossplay/team.ini`. You can change the usual settings in the chat room without opening this file. You only need it for `max_turns`, `timeout_minutes` and `effort`, or to change many things at once. It is a plain text file, so any editor works, and the top of the file explains every setting. Save it and start `crossplay` again.

```ini
me = Sam
max_turns = 12
timeout_minutes = 15

[Kay]
ai = claude sonnet
role = Product manager
persona = Calm and organized. Finds out what the goal is, splits the work into small parts for the right teammates, and sums up at the end.
can = read
backup = agy

[Ade]
ai = codex
role = Engineer
persona = Gets things done and speaks plainly. Understands what is there before changing it, and says exactly what was changed.
can = edit
effort = medium
backup = claude
```

The settings at the top:

| Setting | Meaning | Without it |
| --- | --- | --- |
| `me` | What everybody calls you | User |
| `max_turns` | How many times the characters may speak after each of your messages (1 to 100) | 12 |
| `timeout_minutes` | How many minutes one answer may take (1 to 600) | 15 |

Every `[name]` is a character. There can be up to 8, and the first one leads the team:

| Setting | Meaning |
| --- | --- |
| `ai` | Who plays it. This one is required, and the words are in the tables of sections 1 and 11. A model can follow, for example `claude sonnet`. Without one the default model is used |
| `role` | The job |
| `persona` | Personality and way of speaking. The more clearly you write it, the more life the character has |
| `can` | What it may do: `read`, `edit` or `run`, explained in the next section. Without it: `read` |
| `effort` | How long to think: `low`, `medium` or `high`. Some AIs, for example OpenCode, have no such option and ignore it |
| `backup` | Pick another listed AI. You can add a model name. You can't use `acp` or `custom` |

One AI can play several characters, and each of them has its own memory.

### Backups

When you create a character, Crossplay picks a backup if another AI from section 1 is installed. For "other AI" or "other", choose a backup yourself if you want one. You also need to choose manually if you want a backup from section 11. Use `/edit` to change or remove the backup.

The backup answers as the same character if the first AI is missing, needs you to sign in, runs out of quota or cannot use the model. The chat tells you why. If something goes wrong after the AI has started to change files or run commands, Crossplay does not try again by itself and calls no backup. It asks you to check what was done. After that, just say "go on".

### Other programs

The last two choices in the line for the AI are for programs that are not in the list. You write the command that runs them. A path like `./bot` starts at the project folder.

**"other AI"** is a program that speaks ACP, a common standard between editors and AIs. Such a character can read and change files and run commands. The command is often the name of the program with `acp` or `--acp` after it, but please look it up in its documentation. In the team file it looks like this:

```ini
[Bo]
ai = acp
command = mybot --acp
role = Engineer
can = edit
```

**"other"** is for programs that read the conversation from standard input and print a reply. Crossplay sends only the text of the conversation. The program runs in your project folder. It can still read and write files or run commands with your account's permissions. Only use programs you trust. This example runs a model on your computer with [Ollama](https://ollama.com/).

```ini
[Olly]
ai = custom
command = ollama run gemma3:4b
role = Comedian
```

## 6. What a character may do

`can` decides what a character may do in the project folder. The tools of the companies enforce these limits themselves, and each does it a little differently. A "sandbox" in this table is a closed-off environment, where commands can only change what they are allowed to.

| Setting | Claude | Codex | Antigravity | OpenCode | Grok |
| --- | --- | --- | --- | --- | --- |
| `read`: only read files | Only has tools to read and search | A sandbox without writing | Changing files and running commands are blocked | Changing files and running commands are blocked | Only has tools to read and search |
| `edit`: change files | Also has tools to change files | A sandbox that can only write to the project and temporary folders. **It can run commands in there too** | Running commands is blocked | Running commands is blocked | Has no tool to run commands |
| `run`: change files and run commands | Claude checks commands first | The same as `edit` | Commands run in a sandbox and are checked before they may leave it | **Runs them directly, without a sandbox or checks** | Grok checks commands first |

The AIs in section 11 and "other AI" use ACP. **Crossplay can't guarantee they follow these limits.** You'll see a reminder when you pick one. Each AI decides whether to ask before changing files or running commands. If it asks, Crossplay answers according to `can`. For files outside the project folder it only agrees with `run`. After you change what such a character may do, Crossplay starts a new conversation for its next answer and sends it the recent chat.

Please know before you start:

- Save your work in Git first (commit), so that you can go back if something breaks.
- Only use folders that you trust. The tools read settings in the project, and some settings can make them run programs.
- `read` means that files cannot be changed. It does not mean that only this folder can be seen. Some AIs can still read files in other places.
- `run` with OpenCode has no checks at all, so be careful. You see a reminder when you make such a character.
- Commands in the sandbox of Codex have no network, so work such as downloading packages fails.
- Ubuntu 24.04 and later do not let Antigravity make a sandbox by default. Then it can only change files and not run commands, and the chat room says so. To allow it, follow the [official steps](https://antigravity.google/docs/sandbox/#ubuntu-apparmor-user-namespace-restriction), which add an AppArmor profile for `agy` only.
- MCP lets an AI use services such as email or GitHub. The limits above don't cover these services, so Crossplay blocks MCP tools for the five AIs in the table. With ACP, Crossplay may not recognize an MCP tool even if the AI asks first. In the AI's settings, turn off any MCP servers you don't want it to use.
- You do not need to confirm characters that you made or changed in the chat room. If the AIs, rights or programs in `team.ini` change, `crossplay` lists what every character may do and asks you to agree once. So neither somebody else's project nor an AI can secretly give a character more rights.
- The tools still read your personal settings, such as `CLAUDE.md` and `AGENTS.md`.

## 7. In scripts

| Command | What it does |
| --- | --- |
| `crossplay say MESSAGE` | Say one thing and leave when everybody has answered |
| `crossplay check` | Ask every AI for a word, to see that all of them work |
| `crossplay log` | Print the whole conversation |
| `--cwd FOLDER` | Use another project folder. Works with every command above |
| `--lang en` or `--lang zh` | Use English or Chinese. Works with every command too |

These commands never make characters. If the folder has none yet, they ask you to run `crossplay` first.

For example:

```shell
crossplay say --cwd ./my-project "@Ade please fix the typos in the README"
```

Answers go to standard output. Messages such as "is answering" go to standard error, so `>` saves only the answers to a file.

Exit codes:

| Code | Meaning |
| --- | --- |
| 0 | Everything went well |
| 1 | A character could not answer, or the conversation could not be saved |
| 2 | The command is wrong, there are no characters yet, or the team file has a problem |
| 3 | `max_turns` was reached and somebody is still waiting to speak |
| 130 | Stopped with Ctrl+C, or left before the chat started |

## 8. Where things are saved

| Place | What is in it |
| --- | --- |
| `.crossplay/team.ini` | Your characters |
| `.crossplay/chat.jsonl` | This conversation and the usage of every answer, one message per line |
| `.crossplay/old/` | Conversations that you put away with `/new` |
| `.crossplayrc` in your home folder | Your name, and what you allowed in each project |

The `.crossplay` folder has its own `.gitignore`, so Git does not save your conversations in the project.

Apart from the tools of the companies, `crossplay` does not send anything anywhere. Those tools send the conversation and the contents of files to their AIs, just as when you use them directly.

## 9. Questions

**The model I chose in Codex is not used.** `crossplay` does not read `config.toml`, your personal settings of Codex, so that no outside services are turned on. Write the model into the team file, for example `ai = codex gpt-6-astra`.

**It says "cannot use this model".** Some models are not open to your account or plan. Choose another one with `/edit`, or remove the name to use the default model.

**It says "has reached its usage limit".** Wait until your quota resets, or choose a backup with `/edit`. To use less, set `effort` to `low` or make `max_turns` smaller in the team file, or use `@everyone` less often.

**The characters keep talking and do not stop.** Press Esc. They also stop by themselves after `max_turns`.

**`crossplay say` stopped working after I changed the team file.** New rights have to be confirmed. Run `crossplay` once, look at the team, and choose "Agree and start".

**There are strange symbols on the screen, or the mouse does nothing.** Please use Windows Terminal or another terminal that supports UTF-8.

**Nothing can be pasted after `/copy`.** Some terminals do not let programs use the clipboard, and some need a setting for it. Hold Shift, select the text with the mouse, and copy it the way your terminal does.

**A tool is missing from PATH.** Set its path with the environment variable `CROSSPLAY_CLAUDE`, `CROSSPLAY_CODEX`, `CROSSPLAY_AGY`, `CROSSPLAY_OPENCODE` or `CROSSPLAY_GROK`. For other tools, choose "other AI" and enter the full path followed by the required arguments.

**Crossplay can't find or start an installed tool on Windows.** Crossplay supports `.exe` files and programs installed with npm. It reads npm's `.cmd` launcher to find the program to run. It skips `.cmd` files it can't interpret and doesn't run `.bat` or `.ps1` files. If you choose "other AI" and the path contains spaces, put double quotes around just the path. Then add the arguments the tool needs, as in `"C:\Program Files\MyBot\bot.exe" --acp`.

## 10. For people who want to change the program

All code is in `src`. It has four layers, and the lower ones never use the upper ones:

| Layer | Files | What it does |
| --- | --- | --- |
| Screen | `main.c` `tui.c` `start.c` `form.c` `allow.c` `talk.c` `side.c` `menu.c` `view.c` `draw.c` `screen.c` `editor.c` `keys.c` `terminal*.c` | Commands, the first page, the chat room, the tables for characters and rights, menus, keys and the terminal |
| Chat room | `room.c` `prompt.c` `chat.c` `team.c` `lineup.c` `setup.c` `home.c` | Who speaks next, what the AIs are told, the conversation, making and saving the team, and remembering what you agreed to |
| AI | `turn.c` `ai.c` `ai_*.c` `acp.c` | Runs the tools and turns their output into one format |
| Base | `process*.c` `files*.c` `json.c` `text.c` `buffer.c` `lang.c` | Running programs, files, JSON, text, language |

To add another AI, first find out whether it speaks ACP. If it does, one more line in the table at the top of `ai.c` is enough. Add it to the tables of both READMEs too, because a test checks that. If it does not, write an `ai_name.c` with two functions: one chooses the arguments to run it with, and one reads the events it prints. Then add it to the same table.

All texts on the screen look like `T("中文", "English")`. Both languages are in one place, so please change them together.

The window is first drawn into a grid (`screen.c`), and only the cells that changed are sent to the terminal.

The tests use a pretend AI (`tests/mock_ai.c`). They need no account and no quota. The tests of the window use a pretend terminal (`tests/fake_terminal.c`) and check what can really be seen:

```shell
# macOS, Linux and WSL
ctest --test-dir build --output-on-failure

# Windows with Visual Studio
ctest --test-dir build -C Release --output-on-failure

# Windows with MinGW and Ninja
ctest --test-dir build-windows --output-on-failure
```

`tests/events` has real output of Claude Code, Codex, Antigravity and OpenCode (shortened), to check that the program reads it correctly.

### Versions that were really tested

In December 2026, on Windows 11 with real accounts: Claude Code 2.1.331, Codex 0.153.4, Antigravity CLI 1.5.25 and OpenCode 2.6.6, and also a local model with Ollama.

In January 2027, on Linux with real accounts: Claude Code 2.1.358, Codex 0.180.0, Antigravity CLI 1.6.7 and OpenCode 2.4.2. This covered making characters, chatting, going on with a conversation and the token counts. The first three also changed files. The new window was tried there with Claude Code, Codex, Antigravity and OpenCode 2.7.0, also inside herdr. Section 11 says which programs were tried with ACP.

Not tested yet:

- Grok 1.0.34: only its options and the message "not signed in" were checked. Nobody has chatted with a real account.
- WSL: only with the pretend AI.
- macOS and Visual Studio: no real conversations yet.
- The new window has not been tried on a real Windows or macOS yet.

The output of these tools may change later. If something does not work, please run `crossplay check` first.

## 11. More AIs

Many AI tools speak [ACP](https://agentclientprotocol.com/) (Agent Client Protocol), a common standard between editors and AIs. Crossplay uses it to talk to the programs below.

- When you open "New character", Crossplay looks for these programs in PATH. It doesn't run or download them. Crossplay can't use Cursor's current Windows launcher, so it doesn't list Cursor on Windows.
- If Crossplay detects that you need to sign in, the chat tells you how. Where the table says "See its documentation", click the AI's name for instructions. Crossplay never asks for your password or key.
- What they may do cannot be guaranteed. Section 6 explains why.
- For a program that is not in the table, choose "other AI" and write the command yourself, as in "Other programs" in section 5.
- Some of these programs have a name that other tools also use, for example `goose` and `duo`. They never join a team by themselves, so you have to choose them.

### Really tried

In January 2027, on Linux with real accounts, these two programs were used as "other AI":

| Command | What was tried |
| --- | --- |
| `agy acp` (Antigravity CLI 1.6.7) | Chatting, going on with a conversation, reading and changing files, running commands, and stopping in the middle of one. When it could only read files, it did not change any. It asks before it runs commands, but **not before it changes files**, not even behind a link that leads out of the project |
| `opencode acp` (OpenCode 2.7.0) | Chatting, reading files, running commands, and stopping in the middle of one. When it could only read files, it did not change any, but it **ran a command without asking first** |

Usually, please choose Antigravity and OpenCode directly. Crossplay has a part that was written just for each of them, with better limits and more complete token counts.

### Added from public information, not tried yet

| AI | In the team file | Program | Signing in |
| --- | --- | --- | --- |
| [Amp](https://github.com/tao12345666333/amp-acp) | `amp-acp` | `amp-acp` | Run `amp login` |
| [Auggie CLI](https://www.augmentcode.com/) | `auggie` | `auggie` | Run `auggie login` |
| [Autohand Code](https://github.com/autohandai/code-cli/blob/main/docs/guides/ACP.md) | `autohand` | `autohand` | Run `autohand --login` |
| [Bob](https://bob.ibm.com) | `bob` | `bob` | Run `bob` |
| [Cline](https://cline.bot/cli) | `cline` | `cline` | Run `cline auth` |
| [Codebuddy Code](https://www.codebuddy.cn/cli/) | `codebuddy-code` | `codebuddy` | Run `codebuddy` |
| [Cortex Code](https://docs.snowflake.com/en/user-guide/cortex-code/cortex-code) | `cortex-code` | `cortex` | Run `cortex auth login` |
| [crow-cli](https://crow-ai.dev) | `crow-cli` | `crow-cli` | Run `crow-cli init` |
| [Cursor](https://cursor.com/cli) | `cursor` | `cursor-agent` | Run `cursor-agent login` |
| [DeepAgents](https://docs.langchain.com/oss/javascript/deepagents/overview) | `deepagents` | `deepagents-acp` | See its documentation |
| [Devin](https://docs.devin.ai/cli) | `devin` | `devin` | Run `devin auth login` |
| [DimCode](https://dimagent.cn/) | `dimcode` | `dimcode` | See its documentation |
| [Dirac](https://dirac.run) | `dirac` | `dirac` | Run `dirac auth` |
| [Gemini CLI](https://geminicli.com) | `gemini` | `gemini` | Run `gemini` |
| [GitHub Copilot](https://github.com/features/copilot/cli/) | `github-copilot-cli` | `copilot` | Run `copilot login` |
| [GitLab Duo](https://docs.gitlab.com/user/gitlab_duo_cli/use/#use-the-gitlab-duo-cli-in-an-acp-client) | `gitlab-duo` | `duo` | Run `glab auth login` |
| [GLM Agent](https://github.com/stefandevo/glm-acp-agent) | `glm-acp-agent` | `glm-acp-agent` | Run `glm-acp-agent --setup` |
| [goose](https://block.github.io/goose/) | `goose` | `goose` | Run `goose configure` |
| [Harn](https://harnlang.com) | `harn` | `harn` | See its documentation |
| [Junie](https://junie.jetbrains.com) | `junie` | `junie` | Run `junie` |
| [Kilo](https://kilo.ai/) | `kilo` | `kilo` | Run `kilo auth` |
| [Kimchi](https://kimchi.dev) | `kimchi` | `kimchi` | Run `kimchi login` |
| [Kimi Code](https://moonshotai.github.io/kimi-code/) | `kimi-code` | `kimi` | Run `kimi` |
| [Kiro CLI](https://kiro.dev/docs/cli/acp/) | `kiro` | `kiro-cli` | Run `kiro-cli login` |
| [MiniMax Code](https://agent.minimax.io) | `minimax-code` | `mcode` | Run `mcode login` |
| [Minion Code](https://github.com/femto/minion-code) | `minion-code` | `minion-code` | See its documentation |
| [Mistral Vibe](https://mistral.ai/products/vibe) | `mistral-vibe` | `vibe-acp` | Run `vibe` |
| [Muse Code](https://dev.meta.ai/docs/muse-code) | `muse-code` | `muse` | Run `muse` |
| [Nova](https://www.compassap.ai/portfolio/nova.html) | `nova` | `nova` | Run `nova setup` |
| [pi ACP](https://github.com/svkozak/pi-acp) | `pi-acp` | `pi-acp` | See its documentation |
| [Poolside](https://poolside.ai) | `poolside` | `pool` | Run `pool login` |
| [Qwen Code](https://qwenlm.github.io/qwen-code-docs/en/users/overview) | `qwen-code` | `qwen` | Run `qwen` |
| [Stakpak](https://stakpak.dev) | `stakpak` | `stakpak` | Run `stakpak auth login` |

## References

- [About Grok Bot](https://docs.grok.com/grok-bot/overview) and [its group chats](https://docs.grok.com/grok-bot/chat-and-collaboration)
- [Claude Code command-line reference](https://code.claude.com/docs/en/cli-reference)
- [Codex command-line tool](https://learn.chatgpt.com/docs/codex/cli)
- [Headless mode of Antigravity](https://antigravity.google/docs/cli/headless/), its [sandbox](https://antigravity.google/docs/sandbox/) and [permissions](https://antigravity.google/docs/permissions/)
- [OpenCode command-line tool](https://opencode.ai/docs/cli/) and its [permissions](https://opencode.ai/docs/permissions/)

## License

Crossplay uses the [MIT license](LICENSE). You may use, change and share it freely, including for commercial use, as long as you keep the license notice.
