#pragma once

#include <SDK/foobar2000.h>

#include <commctrl.h>
#include <windows.h>

namespace history_view {

// Sent to the owner window when a new play was recorded or a session was finished.
constexpr UINT kReloadMessage = WM_APP + 0x52;
// Sent to the owner window when Columns UI colours, fonts or dark mode changed.
constexpr UINT kThemeMessage = WM_APP + 0x53;

// Creates the report ListView (column headers included) as a child of parent.
HWND create_list(HWND parent);

// Reloads all rows straight from play_sessions, newest first.
void fill(HWND list);

// Handles a header click: toggles the sort of that column and reloads the rows.
// Clicks within the double-click time are treated as one click.
void column_clicked(HWND list, int column);

// Plays the row's path by switching to it in the active playlist, like a manual track change.
void activate(HWND list, int item);

// Paints the selected row with the UI selection colours so it matches the theme.
LRESULT custom_draw(HWND list, NMLVCUSTOMDRAW* draw);

// Applies Columns UI colours, font and dark mode to the list.
void apply_theme(HWND list);

COLORREF background_color();

// Registers owner/list so that notify_changed() / theme changes reach it.
void attach(HWND owner, HWND list);
void detach(HWND owner);

void notify_changed();
void notify_theme_changed();

void install_theme_callbacks();
void uninstall_theme_callbacks();

}  // namespace history_view
