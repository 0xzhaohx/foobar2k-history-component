# foo_playhistory (Song Play History)

foobar2000 component that logs each playback once it has been playing longer than a
configurable threshold. Records go to a SQLite database.

## Behaviour

- A track is logged when its playback position reaches `min_play_seconds` (default 5).
- One record per playback; skipping before the threshold logs nothing.

## Data location

`<profile>\song_history\`

- `config.ini`
- `song_history.sqlite` — table
  `play_sessions(id, path, artist, album, title, duration, started_at, ended_at, played_seconds)`;
  written through the `sqlite3.dll` bundled with foobar2000. `started_at` is written when the
  play crosses the threshold, `ended_at`/`played_seconds` when playback stops or the track changes.

## config.ini

```ini
min_play_seconds=5
```

The value is re-read per playback, so edits apply without restarting.

## History panel

The component registers a Columns UI panel named `Song Play History` (category `Panels`), built
against the Columns UI SDK. Add it in the layout editor (Columns UI: `Preferences → Display →
Columns UI → Layout`) to keep the history docked in the main window. It uses the player's theme,
font and colours, keeps column widths, and reloads automatically whenever a play is recorded or
finished.

## Menu

`View → Play History → Open History` — opens the history in a themed window: every recorded play
(Artist, Album, Title, Play Started, Play Ended, Played (s), Length, Path), newest first, straight
from the `play_sessions` table. Click a column header to sort; clicking the same header again
reverses the order and an arrow marks the active column.

`View → Play History → Export → txt` — saves the whole history as a UTF-8 text file (tab-separated
columns) through a standard Save dialog; txt is currently the only export format.

## Build

Pushing to `main` (or running the workflow manually) builds `foo_playhistory.fb2k-component`
on GitHub Actions using the official foobar2000 SDK and a pinned Columns UI SDK checkout;
download it from the run's Artifacts.

Install: drag the `.fb2k-component` onto foobar2000 and restart.
Requires foobar2000 2.x (x64).
