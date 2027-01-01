# Following foreign keys

Approved 2027-01-01.

**Why:** a foreign key shows as a bare value, and seeing its row means opening the other table and
filtering by hand.

**Approaches:** read every foreign key with the schema (chosen: linked cells can be marked at once);
look keys up on each click (simpler, but links cannot be shown); a popup with the row (keeps the
place, but the row cannot be edited or followed further).

## What it does
- Every foreign key value in a table tab has a faint arrow, except NULL. A click on it jumps, a
  click elsewhere in the cell selects it. Ctrl+J jumps from the selected cell.
- The other table opens filtered to the row, with the filter in the filter bar, so Clear shows
  everything again.
- The tab the jump came from is kept. An open tab of the other table is reused and its filter
  replaced. With unsaved changes it is only shown, with a request to save or discard them.
- A key to the same table filters the tab itself.
- Keys of several columns work from each of them and become an SQL filter. A column in more than one
  key follows the one with the fewest columns.
- A missing row gives an empty table with the filter still showing.

**Not now:** the other direction, links in query results, a way back, links in the inspector.

## How
- `Relation.links`, filled by a job of its own after the schema, so that its failure does not hide
  the tables. Links to tables that do not exist are left out.
- SQLite compares a value with a column without a type by storage class, so numbers go into an SQL
  filter there instead of a bound text.
