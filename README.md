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
playlist_name=History Playlist
```

Both values are re-read per playback, so edits apply without restarting.

## Menu

`View → History` — opens a window listing every recorded play (Started, Ended, Played,
Length, Artist, Album, Title, Path), newest first, straight from the `play_sessions` table.
The same action refreshes a playlist named `History Playlist` (configurable via
`playlist_name` in `config.ini`) with one row per play; while that playlist exists, each
newly logged play is inserted at the top automatically.

## Build

Pushing to `main` (or running the workflow manually) builds `foo_playhistory.fb2k-component`
on GitHub Actions using the official foobar2000 SDK; download it from the run's Artifacts.

Install: drag the `.fb2k-component` onto foobar2000 and restart.
Requires foobar2000 2.x (x64).
