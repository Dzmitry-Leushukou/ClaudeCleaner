# claude-cleaner

[Русский](README.ru.md)

Deletes old Claude Code chats. Runs in the terminal on Windows, Linux and macOS.

Chats are stored in `~/.claude/projects` under names like `a9dfbe1c-8c64-425d-….jsonl`, so you can't tell which one is safe to delete without opening it. This program lists them by project with title, date, size and cost. You can read a chat before deleting it.

```
 Claude Cleaner  ›  D:\Projects\shop            chats: 3  ·  21.4 MB  ·  $14.82
       Changed                Size       Cost   Title
 [ ] ● 2026-12-24 14:27     4.7 MB      $3.10   Cart ignores the discount
 [x]   2026-12-23 18:26    13.4 MB     $10.86   Move to the new database
 [ ]   2026-12-21 09:12     3.3 MB      $0.86   Linter setup
```

## Building

You need CMake 3.20 and a C++20 compiler.

```
cmake -S . -B build
cmake --build build
sudo cmake --install build
```

On Windows with g++ from MSYS2:

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=g++
cmake --build build
```

Then copy `build\claude-cleaner.exe` to any folder in your `PATH`.

Tested on Windows 11 (g++) and Debian (gcc, clang). Nobody has built it on macOS or with MSVC yet.

## Keys

`claude-cleaner` with no arguments opens the project list. `Enter` opens a project, then a chat. `Esc` goes back, `Q` quits.

The interface is in English. For Russian, type `/settings`.

`/` opens a command menu, as in Claude Code: `/settings`, `/search`, `/sort`, `/cost`, `/delete` and so on. Type a few letters to narrow it down. The most used commands also have a key:

| In the chat list | |
|---|---|
| `Space` | mark |
| `A` | mark all |
| `D` | delete the marked chats, or the one under the cursor |
| `I` | cost and tokens by model |
| `F` | search by title |
| `S` | sort by date, cost or size |
| `O` | settings |

## Commands

```
claude-cleaner list
claude-cleaner delete <id>
claude-cleaner delete <id> --history
claude-cleaner lang ru
```

`--yes` deletes without asking.

## What gets deleted

There is no trash. A deleted chat is gone.

Along with the chat it removes the chat's folder with subagents and tool output, `file-history/<id>` and `session-env/<id>`. After that you can't rewind files to a state from that chat. The `memory` folder stays. A chat that is open in Claude Code (the dot in the list) can't be deleted.

Claude Code also writes your prompts to a shared file, `~/.claude/history.jsonl`. Only `--history` removes them, and Claude Code has to be closed for that. Use it right away: once the chat is deleted, the program can't find it by id.

## Cost

It comes from the chat file, where Claude Code writes it at API prices. On a subscription this is not what you were charged. `-` means the cost isn't written yet. `≥` means some chats are missing from the total.

## Other notes

The Claude Code file format is undocumented. If titles or costs disappear after an update, that is the likely reason.

If `CLAUDE_CONFIG_DIR` is set, the program uses that folder instead of `~/.claude`. Handy for trying it on a copy first.

JSON is parsed by [nlohmann/json](https://github.com/nlohmann/json), bundled in `third_party`.

Licensed under [MIT](LICENSE).
