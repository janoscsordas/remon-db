# Ctrl+P: go to a table

Approved 2027-01-01.

**Why:** opening a table needs the mouse, and the sidebar's search neither forgives gaps nor ranks.

**Approaches:** a search box of its own (chosen: ranked, all keyboard, and saved queries can join
later); Ctrl+P that focuses the sidebar's search (cheaper, but no ranking or arrow keys); a command
menu with actions and settings (more than is needed now).

## What it does
- Ctrl+P opens it near the top of the window from a table, a query or the empty screen. It does not
  open over another dialog.
- Letters need only appear in order, in any case: `ordit` finds `order_items`. Exact names come
  first, then names that start with the text, then names that contain it, then looser matches.
  Shorter titles win ties. `archive.` narrows to that schema.
- Without text: tables that are open, then the rest, in sidebar order.
- Up, Down and Enter, or a click. Esc, Ctrl+P and a click outside close it, and the keyboard goes
  back to the open page, or to the cell being edited.
- A table opens exactly as from the sidebar, with the same rules for tabs.
- The best 50 matches, with a count of the rest. It says so when nothing matches or the tables are
  still being read.
- Listed on the empty screen and in the README.

**Not now:** columns, query history, saved queries, actions.

## How
- `src/finder.blood`: the state and the ranking, without any drawing. `src/view_finder.blood`: the box.
- It is a `Dialog`, so only one thing can be open at a time and disconnecting closes it.
