# remon

A desktop database client for SQLite and PostgreSQL, written in [Blood](https://github.com/anomalyco/blood).

![A table open in remon](docs/table.png)

## What it does

- Browse tables and views, with their columns, indexes, foreign keys and definition.
- Look through tables in one tab: a table you only looked at is replaced by the next one, and its
  name is drawn faint. Sorting, filtering or editing keeps the tab, and so does clicking it again.
- Sort, page and filter rows, with a simple filter or your own `WHERE` clause.
- Follow a foreign key to the row it refers to with the arrow in its cell.
- Edit cells, add rows and delete rows. Changes are staged and the bottom bar turns lemon, then they
  are saved in one transaction. If a row no longer matches, nothing is written.
- Write SQL with highlighting and completion from the schema. Run one statement, a selection or
  the whole script, and look through each result set. Running queries can be cancelled.
- Export a table or a result to CSV or JSON.
- Mark a connection with a colour that runs across the window, and make it read only.
- Ask before an `UPDATE` or `DELETE` without a `WHERE` runs.
- Give queries a name and find them again in the sidebar or with Ctrl+P, per database.
- Come back to the tabs and unsaved SQL you left, also after a crash. Queries are not run again.
- Keep a history of queries and a list of connections. Passwords are kept only if you ask, and only
  in the system keyring (GNOME Keyring, KWallet or another Secret Service; the Keychain on a Mac).

Tables without a primary key are read only on PostgreSQL. SQLite tables use their rowid instead.

Read only is there to prevent accidents. SQLite files are opened so that they cannot be written. On
PostgreSQL it is a setting of the session, which SQL can turn off again, so use a role without write
access where it has to hold.

Settings, history, saved queries and open tabs are plain text in `~/.config/remon-db`, readable only by you.

## Install

Download `remon-VERSION-linux-x86_64.tar.gz` from the
[releases](https://github.com/janoscsordas/remon-db/releases), unpack it and run `./install.sh`. It installs for you alone, in
`~/.local`, and names any library that is missing. `./install.sh --uninstall` removes it again.
It runs on 64-bit Intel and AMD systems with glibc 2.36 or newer, such as Debian 12, and needs a
Vulkan driver. remon is young, and so is Blood: treat it as a beta.

On a Mac with Apple Silicon and macOS 15 or newer, open `remon-VERSION-macos-arm64.dmg` and drag remon to Applications. The
app is not signed with an Apple developer account, so macOS refuses to open it the first time. Try once, then choose Open
Anyway in System Settings, under Privacy & Security. After an update macOS may ask again whether remon may read the passwords
it kept in the Keychain.

## Build and run

You need Blood 0.0.28, Clang, lld, the `sqlite3` and `libpq` libraries with their headers, and
[wgpu-native](https://github.com/gfx-rs/wgpu-native) v29.0.1.1. `.env.sh` puts Blood on the path
and points at a Clang wrapper for wgpu-native in `~/.local/wgpu-native`; change it if yours is
elsewhere.

```sh
. ./.env.sh
blood build remon.main -o build/remon
build/remon                          # the connection screen
build/remon shop.db                  # a SQLite file
build/remon postgres://me@host/shop  # PostgreSQL
```

## Keys

| Key | Does |
| --- | --- |
| Ctrl+Enter | Run the selection, or the statement under the caret |
| Ctrl+Shift+Enter | Run everything |
| Ctrl+P | Go to a table or saved query by typing part of its name |
| Ctrl+T, Ctrl+W, Ctrl+Tab | New query, close tab, next tab |
| Enter or F2 | Edit the selected cell |
| Delete, Ctrl+Delete | Set the cell to NULL, delete the row |
| Ctrl+J, or the arrow in a cell | Go to the row a foreign key refers to |
| Ctrl+S | Save staged changes, or the query in a query tab |
| Ctrl+C, Ctrl+Shift+C | Copy the cell, copy the row as JSON |
| Ctrl+I | Show or hide the row inspector |
| Ctrl+R or F5 | Refresh |

On a Mac these are Cmd instead of Ctrl, except Ctrl+Tab. Backspace also works as Delete in the grid. In the editor, Option moves
by word and Cmd to the ends of the line.

The interface uses Adwaita Sans and Adwaita Mono when they are installed, and the system's fonts
otherwise.

## Tests

```sh
blood test
REMON_TEST_PG="host=localhost user=postgres password=…" blood test src/catalog_tests.blood
```

Without these variables the PostgreSQL and keyring tests pass without checking anything.
`dev/test-postgres.sh` runs everything with a throwaway server in Docker and a throwaway keyring. `dev/shots.sh`
renders screens of the database that `dev/demo.py` makes to PNG files.

## Layout

| Path | Holds |
| --- | --- |
| `native/remon_db.c` | A small driver over libsqlite3 and libpq, one worker thread per request |
| `src/driver.blood`, `src/wire.blood` | Sessions, requests and results |
| `src/catalog.blood`, `src/browse.blood` | Schema queries, paging, filters and staged edits |
| `src/editor.blood`, `src/sqltext.blood` | The SQL editor's text model and tokenizer |
| `src/app.blood`, `src/update.blood` | The state and everything that changes it |
| `src/view*.blood`, `src/theme.blood`, `src/icons.blood`, `src/slice.blood` | Drawing |
| `src/store.blood` | Settings in `~/.config/remon-db/state.json` |
| `src/workspace.blood` | Open tabs in `~/.config/remon-db/tabs.json` |
| `packaging/` | `build.sh` makes the release in a Debian 12 container |

## Licence

MIT, see `LICENSE`. Releases contain wgpu-native and parts of Blood, whose licences come with them.
