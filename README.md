<h1 align="center">ClaudeCleaner</h1>

<p align="center">Find, read and delete old Claude Code chats, right in the terminal.<br>Windows, Linux and macOS.</p>

<p align="center"><img src="docs/en/chats.png" width="820" alt="Chats of one project with date, size, cost and title"></p>

Claude Code keeps chats in `~/.claude/projects` under names like `a9dfbe1c-8c64-425d-….jsonl`, so you can't tell which one is safe to delete. ClaudeCleaner lists them by project with title, date, size and cost.

## Screens

**Projects.** How many chats each one has, how much space they take and what they cost.

<img src="docs/en/projects.png" width="820" alt="Project list">

**Chat.** Read it before you delete it.

<img src="docs/en/chat.png" width="820" alt="A chat opened for reading">

**Cost.** Money and tokens by model.

<img src="docs/en/cost.png" width="820" alt="Cost and tokens of one chat">

## Install

You need CMake 3.20 and a C++20 compiler.

**Linux and macOS**

```sh
cmake -S . -B build
cmake --build build
sudo cmake --install build
```

**Windows**, with g++ and Ninja from MSYS2

```sh
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=g++
cmake --build build
```

Then copy `build\claude-cleaner.exe` to any folder in your `PATH`.

Tested on Windows 11 with g++. An earlier version was tested on Debian with gcc and clang. Nobody has built it on macOS or with MSVC yet.

## Keys

Run `claude-cleaner`.

| Key | Action |
|:---:|---|
| <kbd>Enter</kbd> | open a project or a chat |
| <kbd>Esc</kbd> | go back |
| <kbd>Space</kbd> | mark a chat |
| <kbd>A</kbd> | mark all |
| <kbd>D</kbd> | delete the marked chats, or the one under the cursor; in the project list, the whole project |
| <kbd>I</kbd> | cost and tokens |
| <kbd>F</kbd> | search by title |
| <kbd>S</kbd> | sort by date, cost or size |
| <kbd>R</kbd> | reload the project list |
| <kbd>O</kbd> | settings: English or Russian interface |
| <kbd>Q</kbd> | quit |

## What gets deleted

> [!WARNING]
> There is no trash. A deleted chat is gone.

| | Chat | Project |
|---|:---:|:---:|
| Messages, subagents, tool output | deleted | deleted |
| File snapshots used for rewinding | deleted | deleted |
| Claude's `memory` of the project | kept | deleted |
| Your code | kept | kept |
| Prompts in `~/.claude/history.jsonl` | kept | kept |

A chat that is open in Claude Code, marked with a green dot, can't be deleted. Neither can its project.

To remove a chat's prompts from `history.jsonl` too, close Claude Code and delete the chat with `--history`. Do it in one go: once the chat is deleted, the program can't find it by id.

## Commands

```sh
claude-cleaner list
claude-cleaner delete <id>
claude-cleaner delete <id> --history
claude-cleaner lang ru
```

`--yes` deletes without asking.

## Where the cost comes from

Claude Code writes it to the chat file at API prices. On a subscription this is not what you were charged.

`-` means the cost isn't written yet. `≥` means some chats are missing from the total.

## Good to know

- The Claude Code file format is undocumented. If titles or costs disappear after an update, that is the likely reason.
- If `CLAUDE_CONFIG_DIR` is set, the program uses that folder instead of `~/.claude`. Handy for trying it on a copy first.
- JSON is parsed by [nlohmann/json](https://github.com/nlohmann/json), bundled in `third_party`.

## License

[MIT](LICENSE)
