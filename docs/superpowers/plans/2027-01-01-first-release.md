# First Release Implementation Plan

> Executed task by task in one session (superpowers:executing-plans).

**Goal:** remon is safe and pleasant enough to hand to other people, as a tarball that runs on their machines.

**Architecture:** the driver keeps its one worker per request. Connecting also does the keyring work on
that worker, so no password waits on the window. Tabs live in their own file beside `state.json`.

**Spec:** `docs/superpowers/specs/2027-01-01-first-release-design.md`

## Global constraints
- A password is never written to a file, including history and URLs.
- Nothing blocks the window. Queries never rerun by themselves.
- Tests never touch the real config or keyring.

## Review focus
- `postgres://…?password=x` is saved without the password.
- A saved read-only connection opened by path or file picker stays read-only.
- `ON CONFLICT DO UPDATE`, `FOR UPDATE`, triggers and CTEs do not confuse the WHERE check.
- Quitting before the schema has loaded does not erase the saved tabs.
- A state file written by the current version still loads.

### Task 1: safe settings
Files: `native/remon_db.c`, `driver.blood`, `store.blood`, `update.blood`; tests `store_tests.blood`.
- [ ] `remon_db_write_private(path, data) -> i32`: temporary file, mode 0600, fsync, rename. `Store.save` uses it.
- [ ] `strip_password` also drops a `password=` query parameter; `App.current` never holds a password; `Store.load` cleans old history.

### Task 2: safe connections
Files: as above, `sqltext.blood`, `app.blood`, `view.blood`, `view_connect.blood`, `theme.blood`.
- [ ] `Saved` gains `color: str`, `read_only: bool`, `remember: bool`; `Saved.same_place(Saved) -> bool` decides duplicates.
- [ ] `App.adopt()`: a form whose options were not touched takes those of the saved connection for the same place.
- [ ] Open flag 16 = read-only, in both drivers. `Tab.read_only` makes `Tab.locked` say why.
- [ ] `unfiltered_writes(sql) -> Vec<WideWrite>`; `Dialog.WideWrite`; `Confirm` runs it.
- [ ] Colour strip, colour swatches, switch, an edit button on recent connections.

### Task 3: passwords
- [ ] `remon_db_open(kind, target, password, account)`; flags 32 look up, 64 save, 128 delete; kind 3 deletes only.
- [ ] libsecret through `dlopen`, so remon starts without it. The connect reply carries the keyring's answer.
- [ ] Cancel button while connecting. Forget deletes the password.

### Task 4: restore tabs
Files: `workspace.blood`, `workspace_tests.blood`, `update.blood`, `main.blood`.
- [ ] `tabs.json`: one `Workspace` per place. Saved at most 800 ms after a change, on disconnect and on quit, but never before restoring finished.
- [ ] Tables load when their tab is shown. Tables that no longer exist are left out.

### Task 5: release
Files: `LICENSE`, `packaging/*`, `README.md`.
- [ ] Icon, desktop entry, `install.sh` (user-local, `--uninstall`, reports missing libraries).
- [ ] `packaging/build.sh` builds in a container with `BLOOD_CPU=generic`, `$ORIGIN/../lib` rpath; verified by starting it in a clean container.
