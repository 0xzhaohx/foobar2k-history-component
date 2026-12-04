# foo_playhistory (Song Play History)

foobar2000 component that logs each playback once it has been playing longer than a
configurable threshold. Records go to plain text files (one per month, capped per file)
and to a SQLite database.

## Behaviour

- A track is logged when its playback position reaches `min_play_seconds` (default 5).
- One record per playback; skipping before the threshold logs nothing.
- Records are grouped by month: `YYYY-MM.txt`, `YYYY-MM-2.txt`, `YYYY-MM-3.txt`, ...
- A new file is created only when a record is actually written (empty months produce no file).
- When the current file reaches `max_records_per_file` (default 1000), the next file is used.

## Data location

`<profile>\song_history\`

- `config.ini`
- `song_history.sqlite` — table `plays(id, played_at, artist, title, duration, path)`,
  index `plays_played_at`; written through the `sqlite3.dll` bundled with foobar2000
- `YYYY-MM.txt` — tab-separated, UTF-8, first line starts with `#`:

```
# time	artist	title	length_sec	path
2026-12-04 10:31:05	王菲	暧昧	267.4	D:\Music\王菲\暧昧.flac
```

## config.ini

```ini
min_play_seconds=5
max_records_per_file=1000
```

Both values are re-read per playback, so edits apply without restarting.

## Menu

`View → History` — creates (or refreshes) a playlist named `History` with one row per
track, newest play first. While that playlist exists, every newly logged play is moved
to the top automatically.

## Build

Pushing to `main` (or running the workflow manually) builds `foo_playhistory.fb2k-component`
on GitHub Actions using the official foobar2000 SDK; download it from the run's Artifacts.

Install: drag the `.fb2k-component` onto foobar2000 and restart.
Requires foobar2000 2.x (x64).
