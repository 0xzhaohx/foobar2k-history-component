# foo_history (Song History)

foobar2000 component that logs each playback once it has been playing longer than a
configurable threshold. Records go to plain text files, one per month, capped per file.

## Behaviour

- A track is logged when its playback position reaches `min_play_seconds` (default 5).
- One record per playback; skipping before the threshold logs nothing.
- Records are grouped by month: `YYYY-MM.txt`, `YYYY-MM-2.txt`, `YYYY-MM-3.txt`, ...
- A new file is created only when a record is actually written (empty months produce no file).
- When the current file reaches `max_records_per_file` (default 1000), the next file is used.

## Data location

`<profile>\song_history\`

- `config.ini`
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

`File → 播放历史 → 打开历史文件夹`

## Build

Pushing to `main` (or running the workflow manually) builds `foo_history.fb2k-component`
on GitHub Actions using the official foobar2000 SDK; download it from the run's Artifacts.

Install: drag the `.fb2k-component` onto foobar2000 and restart.
Requires foobar2000 2.x (x64).
