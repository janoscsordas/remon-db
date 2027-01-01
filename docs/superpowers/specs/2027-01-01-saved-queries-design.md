# Saved queries

Approved 2027-01-01.

**Why:** a query can only be found again in the history, which keeps the last 200 runs of every
database together and never sees SQL that was not run.

**Approaches:** a `queries.json` of its own (chosen); inside `state.json` (simpler, but it is written
after every run, so two windows could overwrite each other's queries); one `.sql` file each (good
for sharing, but renaming and matching them to databases gets messy; an export could come later).

## What it does
- Ctrl+S or Save in a query tab. The first time it asks for a name, which the tab takes. In table
  tabs Ctrl+S still writes the changed rows.
- A dot on the tab shows changes since the last save, and closing such a tab asks first. Queries
  that were never saved close without asking, as before.
- A Queries list in the sidebar, sorted by name, and in Ctrl+P marked "query", after the tables.
- Opening one shows it in its own tab, or goes to the tab it is open in. It never runs by itself.
- Rename and delete on each row. Delete asks; a tab that has it open keeps the SQL, unsaved.
- A name is used once per database, whatever its case. A taken name is refused, never replaced.
- Only the queries of the connected database are shown.
- A restored tab still belongs to its saved query, with its unsaved edits.

**Not now:** folders, sharing between databases, values to fill in, export.

## How
- `src/queries.blood`. The file is readable only by its user and written by renaming, like the
  others. It is read again before each change, so another window's queries are kept.
- The SQL is plain text, and so is any password written inside it. The README says where it is.
