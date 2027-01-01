# remon: ready for other people

Approved 2027-01-01.

**Why:** remon only runs on the machine it was built on, and lacks what a new user needs on day one.

**Approach:** one process, as now: new driver calls in `native/`, state in `state.json`, work split
into four independently committed steps. Considered and dropped: passwords in an encrypted file
(the key would sit beside it); a Flatpak or AppImage first (the tools are not installed, and both can
be made from the tarball later).

## 1. Safe connections
- Each saved connection has a colour and a read-only switch. The colour shows across the window top.
- Read-only hides editing controls and the database refuses writes: SQLite opens read-only,
  PostgreSQL gets `default_transaction_read_only=on`. In PostgreSQL SQL can turn that off, so it
  prevents accidents and is not a security barrier. The README says so.
- `UPDATE` or `DELETE` without `WHERE` asks first, on any connection, naming the table.

## 2. Passwords
- "Remember password", off by default, uses the system keyring (Secret Service).
- It covers passwords inside `postgres://` URLs.
- No keyring: say so and ask each time. Never write a password to a file.
- Forgetting a connection deletes its password.
- Keyring calls never block the window.

## 3. Picking up where you left off
- Settings are written to a temporary file and renamed, readable only by the user.
- Reopening a connection restores its tabs and SQL, saved shortly after typing stops.
- Queries never rerun by themselves. Staged cell edits are not restored.

## 4. Release
- A `.tar.gz` with app, wgpu library, icon, launcher entry, install script, licences.
- Generic x86-64, built in an older Linux container, started in a clean one.
- MIT, "remon contributors". Nothing is published.

**Not now:** saved queries, foreign keys, Ctrl+P, SSH, CSV import, EXPLAIN, MySQL, macOS, Windows.

**Left to the builder:** palette of connection colours, save delay, container base.
