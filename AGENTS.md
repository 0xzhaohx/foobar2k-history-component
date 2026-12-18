# AGENTS.md — instructions for coding agents

Project: **foo_playhistory / "Song Play History"**, a foobar2000 2.x x64 component written in C++
against the official foobar2000 SDK. It logs each track played longer than `min_play_seconds`
into SQLite and shows that history in a window or a Columns UI panel.

Read this file before changing anything. It records hard constraints, verified runtime facts and
the release workflow. Follow it instead of guessing.

---

## 1. Working rules (do not violate)

1. **Never modify `push.bat`.** It reads `GITHUB_USER` / `GITHUB_TOKEN` from the environment,
   commits, and pushes with `git -c credential.helper=`. Push by running it from the repo root:
   `printf '\n' | cmd //c push.bat` (the trailing newline dismisses its `pause`).
2. **Never print, echo or commit credentials.** Tokens exist only in environment variables.
3. **No local C++ build.** There is no MSVC toolchain on this machine. Compile only through
   GitHub Actions (`.github/workflows/build.yml`). Do not invent local build steps.
4. **`dist/` is the local delivery folder.** After a green CI run, download the artifact
   (`/actions/artifacts/<id>/zip`, requires `Authorization: Bearer $GITHUB_TOKEN`) and replace
   `dist/foo_playhistory.dll` and `dist/foo_playhistory.fb2k-component`. **Do not commit or push
   `dist/`** — it stays local only (saves bandwidth); the committed copy in the repo is frozen.
5. **English-only UI strings.** Menu captions, descriptions and dialogs are English; Chinese users
   get localized text from foobar2000 language packs. Do not add language-switching code.
6. **Version bumps are slow by default.** Bump only the patch part (`0.5.0` → `0.5.1` → `0.5.2`)
   for ordinary fixes and small tweaks; bump the minor part only for a substantial new feature
   set, and at most once per working session. Do not bump for docs, `dist/` refreshes, CI edits
   or refactors that do not change behaviour. Never bump twice for the same change set.
   Current version: `0.6.12` (baseline — do not raise it just to stay "current").
7. **Tags:** the repo tag stays at `0.1.1` unless the user explicitly asks for a new tag. Never
   delete or move a tag without an explicit request.
8. **Verify in the real player** when the change is user-visible. Do not run offline compile
   self-checks; the CI build plus an actual foobar2000 run is the verification.
9. **Release notes / replies:** concise Chinese. Link local files as absolute paths.
10. Preserve existing formatting of untouched code (indentation, CRLF); keep diffs minimal.

---

## 2. Environment

| Item | Value |
| --- | --- |
| Repo root | the folder containing this AGENTS.md |
| foobar2000 | 2.1.2 x64 portable, `D:\opt\foobar2000` |
| Profile | `D:\opt\foobar2000\profile` (portable_mode_enabled) |
| Components | `D:\opt\foobar2000\user-components-x64` |
| UI | Columns UI 3.x (CUI) |
| CI runner | `windows-2022` + VS Installer ATL component (`Microsoft.VisualStudio.Component.VC.ATL`) |

`windows-latest` (VS 18) must not be used: its ATL lands in the wrong toolset and the v143 build
cannot find `atlbase.h`.

---

## 3. Layout

```
src/foo_playhistory/stdafx.h      precompiled-header stand-in: SDK + windows.h + commctrl/uxtheme/shellapi
src/foo_playhistory/history.h     HistoryLog: record(), config, data_dir(), history queries
src/foo_playhistory/history.cpp   SQLite logging (runtime-loaded sqlite3.dll) + config.ini
src/foo_playhistory/historyview.h shared ListView layer API (fill, theme, notify)
src/foo_playhistory/historyview.cpp ListView columns/rows, CUI colours/fonts, reload + theme broadcasts
src/foo_playhistory/panel.cpp     Columns UI panel (uie::window) hosting historyview
src/foo_playhistory/cui_abi.cpp   CUI SDK class GUIDs the SDK normally defines in its .cpp files
src/foo_playhistory/main.cpp      component version, play_callback, initquit, View > Play History menu
build/foo_playhistory.vcxproj     DynamicLibrary x64, v143, stdcpp20, /utf-8, no PCH
.github/workflows/build.yml       fb2k SDK + Columns UI SDK download → build → zip → artifact
dist/                             local build output (dll + .fb2k-component), not pushed
```

Target name is `foo_playhistory.dll`; `VALIDATE_COMPONENT_FILENAME("foo_playhistory.dll")` enforces it.

---

## 4. Verified runtime facts (do not re-derive, do not contradict)

- `core_api::get_profile_path()` returns a **`file://` URL** in fb2k 2.x. Convert it with
  `filesystem::g_get_native_path()` before using it as a filesystem path.
- foobar2000 ships **`sqlite3.dll`** next to `foobar2000.exe` with the standard C API
  (`sqlite3_open_v2`, `sqlite3_exec`, `sqlite3_prepare_v2`, …). Load it with
  `LoadLibraryW(L"sqlite3.dll")` — it is already loaded in-process, so this only adds a reference.
  Do not vendor SQLite sources.
- Component database: `<profile>\song_history\song_history.sqlite`
  table `play_sessions(id INTEGER PRIMARY KEY AUTOINCREMENT, path TEXT, artist TEXT, album TEXT,
  title TEXT, duration REAL, started_at TEXT, ended_at TEXT, played_seconds REAL)`.
  Rows are inserted when a play crosses the threshold (`started_at` = playback start), and
  `ended_at` / `played_seconds` are filled on stop or track change. The old `plays` table, if
  present, is copied over once and left untouched.
- A playlist item is one `metadb_handle`; playlist columns can only read track-level fields, so
  per-play start/end times cannot be shown as playlist columns. They are shown by the component's
  own view reading `play_sessions` (`historyview.cpp`).
- Columns UI 3.x does **not** host native foobar2000 `ui_element` panels (no `ui_element_instance`
  usage in reupen/columns_ui). A docked panel must implement the Columns UI SDK interface
  `uie::window` and register with `uie::window_factory<T>`; the SDK is reupen/columns_ui-sdk pinned
  at commit `e33a58aece664dc2f02342289f25211af5e7576c` and downloaded by CI into
  `sdk/columns_ui-sdk` (it includes `../pfc` and `../foobar2000/SDK` relative to its own folder).
- Do not compile Columns UI SDK sources into the component. The only symbols needed from them are
  the public class GUIDs `uie::window`, `cui::colours::manager`, `cui::fonts::manager`, defined in
  `cui_abi.cpp`. Avoid the CUI free functions/classes whose bodies live in SDK .cpp files
  (`cui::colours::is_dark_mode_active()`, `cui::fonts::helper`); use `cui::colours::helper` and the
  `cui::fonts::manager` inline helpers instead.
- Colour source is a **per-colour merge**, because neither service is right on its own (measured
  2026-12-11). Light Columns UI scheme: every `ui_color_*` query is **unset** and
  `cui::colours::helper` carries the live playlist colours (e.g. `#CEEACA`). Dark scheme: the
  `ui_color_*` values **are** set and match the playlist (`#000000`/`#FFFFFF`/`#FF8000`), while
  `cui::colours::helper` keeps the stale light scheme (`#CEEACA`/`#0078D7`) and `theme.fth` holds a
  stale black/orange theme. So `current_theme()` starts from `cui::colours::helper`
  (`colour_background`, `colour_text`, `colour_selection_background`, `colour_selection_text`),
  then lets each `ui_config_manager::query_color` that **succeeds** override its colour
  (`ui_color_background`, `ui_color_text`, `ui_color_highlight` else `ui_color_selection`); when the
  selection comes from `ui_config_manager` its text colour is set by `contrast_text`, otherwise the
  CUI selection text is kept. `theme.fth` (colours keyed by the `ui_color_*` GUIDs
  (`ui_element.h`) as `GUID(16 bytes, little-endian) + u32 COLORREF(0x00BBGGRR)`, re-read when its
  mtime changes) is read only when neither service is available. `dark` is always derived from
  `contrast_text(background)`. Do **not** make either source unconditionally primary — CUI-first
  gave black text schemes on dark themes and `theme.fth`-first gave a black list against the
  light-green playlist. Resolved colours are dumped to `profile\song_history\theme_debug.txt` on
  attach/theme change for diagnosis. Dark mode additionally sets `SetWindowTheme(...,
  L"DarkMode_Explorer")`.
  `ui_config_callback` (`ui_colors_changed`/`ui_fonts_changed`) and the CUI callback are both
  registered; column widths are stored in the panel configuration (8 x `int`). Attached views are
  tracked in `g_entries` and reloaded with `WM_APP + 0x52`; theme changes post `WM_APP + 0x53`.
- `profile\metadb.sqlite` layout: `config(key,value)`, `metadb(name,info,infoBrowse,size,
  lastModified,infoBrowseTime,lastseen,created,attribs,attribsValid,playCount,dateAdded,
  firstPlayed,lastPlayed,rating)`, `metadb_indexes(name,synced,retention)`, and per-GUID pairs
  `metadb_index_<GUID>(key,filename)` + `metadb_index_<GUID>_data(key,value BLOB)`.
  foo_playcount = `C653739F-14B3-4EF2-819B-A3E2883230AE`.
- Playback Statistics stores **aggregates only** (first/last played, play count) surfaced as
  `%first_played%`, `%last_played%`, `%play_count%`. There are no per-play rows — per-play detail
  exists only in this component's `plays` table.
- `.fb2k-component` **must be a ZIP archive containing the DLL** (`Compress-Archive`), never a
  renamed DLL. The foobar2000 install dialog cannot pick a bare `.dll`.

---

## 5. Behaviour that must stay true

- A play is recorded once per playback, when position reaches `min_play_seconds`
  (`<profile>\song_history\config.ini`, default 5). Nothing is written before the threshold.
- `config.ini` key: `min_play_seconds` (default 5), re-read at use time, no restart needed.
- `View → Play History` is a popup group: `Open History` opens a themed standalone window with the
  list (Artist, Album, Title, Play Started, Play Ended, Played (s), Length, Path), newest first,
  reading `play_sessions` directly. `Export → TXT` writes the same rows to a UTF-8 (BOM)
  tab-separated file; `Export → CSV` writes UTF-8 (BOM) RFC 4180 CSV, both through a Save dialog
  (`comdlg32.lib`). `Import → CSV` reads such a file back: rows are inserted with path + started_at
  dedupe (`INSERT ... WHERE NOT EXISTS`), so re-importing does not duplicate. A `Song Play
  History` panel (category `Panels`) can be added to the Columns UI layout instead; it reloads on
  every recorded/finished play. The standalone window is **owned by `core_api::get_main_window()`**
  so it has no taskbar button of its own (owned windows group under the main window, like the
  Preferences dialog; `WS_EX_TOOLWINDOW` only if the main window handle is null), and it copies the
  main window's big/small icons (`WM_GETICON`, fallback `GCLP_HICON`/`GCLP_HICONSM`,
  `IDI_APPLICATION` last), because the component DLL has no icon resource of its own.
  **Pending user request (2026-12-11): the standalone window's title bar must show NO icon** —
  like the Preferences dialog. On the next change to this window remove the `WM_SETICON`/icon
  copying code (and do not set a class `hIcon`); keep the owner relationship. The user said to
  remember it, not to ship it immediately.
- The view loads incrementally: 1000 newest rows first, then +500 each time the list is scrolled
  to the bottom (ListView subclass on WM_VSCROLL/WM_MOUSEWHEEL/WM_KEYDOWN), requesting `LIMIT
  loaded + 1` to know whether more exist; scroll position is restored after each growth. Column
  sorting still reorders the loaded rows in memory.
- Header clicks sort the in-memory rows (`column_clicked`); repeat clicks toggle asc/desc, clicks
  inside `GetDoubleClickTime()` count once, and `HDF_SORTUP`/`HDF_SORTDOWN` marks the column.
  Sorting is not persisted.
- Double-clicking a row plays its path like a manual track change: it is played from the active
  playlist if already there, otherwise inserted after the focused item (`undo_backup` first); a
  playlist named `Song Play History` is created only when none is active. The item is started with
  `playlist_execute_default_action(playlist, index)` (the playlist double-click action) — **not**
  `play_start(track_command_play)`, which only restarts the current track and plays the wrong song.
  Before switching, `restart_playback_session()` finalises the current session, so a replayed track
  is logged again once it passes the threshold. There is no file-existence check (deliberate).
- Rows are custom-drawn (`NM_CUSTOMDRAW`). Gotchas, verified with `render_debug.txt`: with
  `LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER` the control sets `CDIS_SELECTED` in `uItemState`
  for **every** item, so selection must be queried with `ListView_GetItemState(i, LVIS_SELECTED)`
  — trusting `uItemState` paints the whole list in the selection colours. The themed ListView then
  draws the actually selected row itself in the inactive grey highlight and ignores `clrTextBk` for
  it, so the selected row is painted by hand in `CDDS_ITEMPREPAINT` (fill the highlight colour,
  contrast text, per-column `DrawTextW`) and the handler returns
  `CDRF_SKIPDEFAULT`; unselected rows only set `clrText`/`clrTextBk` and return `CDRF_NEWFONT`.
  `render_debug.txt` (same folder as the db) records the style, control colours and the first items'
  draw state; it is capped and mainly a diagnostic leftover. The selection tint follows the
  playlist's focus behaviour: focused rows use `ui_color_highlight`; unfocused rows use the
  highlight blended 40% over the background (the inactive playlist selection measured #623306 on a
  black theme, i.e. 40% of #FF8000) with the contrast text colour (white). `WM_SETFOCUS` /
  `WM_KILLFOCUS` are handled in the list subclass to repaint on focus changes.
- Apart from the double-click switch above, the component never creates or updates playlists; the
  history itself is shown only in the window/panel.
- No monthly `.txt` logging — SQLite is the only store.

---

## 6. Release checklist

1. Edit sources; keep the diff minimal.
2. Commit (message in English, one line, imperative).
3. Push with `printf '\n' | cmd //c push.bat`.
4. Poll `https://api.github.com/repos/0xzhaohx/foobar2k-history-component/actions/runs?per_page=1`
   until `status=completed`; require `conclusion=success`.
5. Download the `foo_playhistory` artifact with the token, replace the binaries in local `dist/`
   (remove stale files), and verify the DLL contains the expected version string. Do **not** commit
   or push `dist/`.
6. Tell the user to replace the component in `user-components-x64` (from local `dist/`) and restart
   foobar2000.
