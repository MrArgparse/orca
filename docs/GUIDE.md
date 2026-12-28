# Orca guide

How the things Orca adds to Dolphin work. For installing, see the [README](../README.md).

## Up to four panes

A window can be split side by side, stacked, or into four. Pick the layout with the first button on the main toolbar; F3 still splits and closes.

- Each pane has its own toolbar with the view modes, Back, Forward, Up, the location bar, search and a close button. Right-click it and choose **Configure Pane Toolbar** to add or remove buttons. Cut, copy, paste and New Folder are among the ones you can add. So are the drop-downs (Sort By, Group By, Show Additional Information, New, Bookmarks, Recently Closed Tabs of that pane), the sort order switches, zoom, and common file and selection commands. A single field can have its own button too, such as Sort by Size, Group by Type or the Modified column, for Name through Comment. Each button acts on its own pane. Copy and move to the other pane, and Pop out Pane, only show while the view is split.
- The ⇆ and ⇅ buttons swap a pane with the one beside it, or above or below it. A pane takes its tabs, history and selection with it. With three panes, ⇆ on the tall one moves it to the other side.
- A pane you close and open again comes back with its tabs as you left them.
- **Split View To Tabs** (Ctrl+Shift+F3) puts the tabs of all panes into the one you are in and closes the others.
- Closing one of four leaves one tall pane and two stacked ones.
- The main toolbar keeps what applies to the whole window. If you had folder buttons on it, they move to the pane toolbar the first time.

## Tabs for each pane

Each pane has its own tabs, on top or in a sidebar. Turn on **Vertical Tabs** in the panels menu and choose left or right. The sidebar has a "Tabs" header and a box to search that pane's tabs by name (Enter opens the first match), and a **+** the size of a tab sits under the last one. It opens a copy of the current folder, or a folder you choose. Double-clicking a tab duplicates it, which you can turn off. The box can be turned off, and so can the headers of the Tabs, Information, Folders, Places and Terminal panels, under **Configure Orca → Interface**, Folders & Tabs. While panels are unlocked, drag one by its header to move it: to an edge of the window, above or below another panel, or onto the middle of one to make the two tabs. With the header off, drag it by its empty space instead: to either side, or above or below another panel. The terminal can't be moved without its header, and closing a panel without a header takes the panels menu or its shortcut. Panel headers are tinted with your accent color. **Lock Panels** also fixes the width of the tab sidebar; see [Panels](#panels) for locking one by itself.

- Switching tabs doesn't reload the folder, and your selection and scroll position stay put.
- Right-click a tab to pin, lock, rename, color or duplicate it, move it to another pane, or detach it. The tab colors can be renamed, reordered, added and removed under **Configure Orca → Interface**, Colors & Statuses.
- A locked tab keeps its folder. Opening another folder from it opens a new tab. Searching is not affected: results show in the same tab, and clearing the search returns to the folder.
- Select several tabs with Ctrl or Shift to move, sort or close them together.
- Folders opened from other programs go to a new tab on the active side instead of undoing your split. This needs the setting that opens new folders in tabs.

## Folder colors and statuses

A folder can have a color and one status. Both show up as columns you can sort by (details view, right-click the column header).

The colors to start with are your icon theme's own folder colors, and the statuses are Checked, Important, Flagged and Pinned. Under **Configure Orca → Interface**, Colors & Statuses, you can rename, reorder, add and remove both. A new color can be any color; a new status takes an icon from your system or an image of yours, and can keep its folders at the top no matter how you sort, as Pinned does. Removing one returns its folders to normal. Each list has its own **Restore Defaults**.

![Color and Status columns](../screenshots/columns.png)

![Folder Color and Folder Status menus](../screenshots/menus.png)

Labels are saved in `~/.local/share/orca-files/folder-labels.json`, and your own list of colors and statuses next to it. Colors are also written to the folder's `.directory` file. Other file managers show your theme's version of a built-in color; a color of your own is an icon stored in your home folder, so it only shows on this computer. Labels follow renames and moves on the same drive done from KDE programs. Moving a folder to another drive, or renaming it from a terminal or another computer, loses them.

## Search

Ctrl+F has three buttons under the search box:

- **Here** searches the current folder and everything below it.
- **Indexed Folders** searches all the folders you added under **Configure Orca → Search** at once. It is greyed out until you add one.
- **Everywhere** reads the disk from the root, mounted drives and shares included. It is slow.

Orca keeps its own list of the file names in the added folders, so searching them shows results as you type, without Baloo. Anywhere else the folders are read while you search.

- The **Filter** button has Match case, Match whole words, Match path and Regular expression. The file type and the date are the two drop-downs under the search box. All of these work the same with all three buttons. Words are matched separately, `*` and `?` work as wildcards, and a word with a `/` is matched against the whole path. `a|b` finds either word, `!720p` leaves out what matches, and quotes keep spaces, `|`, `!`, `*` and `?` as they are, as in `"My Videos/kira"`. A regular expression is taken as written.
- The lists are saved between runs. **Scan when Orca starts** can be turned off per folder; changes made while Orca was closed then show up at the next rescan.
- While Orca is running, added folders with **Monitor for changes** on pick up changes made on this computer, by any program.
- On network shares, changes made from other computers are only found by rescanning. An added share can be rescanned every so often.
- Searching in file contents still reads the files, and starts when you press Enter. It is faster with `ripgrep`, and `ripgrep-all` adds PDFs, documents and subtitles. The file type and date filters work here too.

A click into the search box selects everything in it, as in a web browser's address bar; click again to place the cursor.

Two things are off until you turn them on, under **Configure Orca → Search**, Search Bar:

- **Search history**, as in Everything. A search is kept when you press Enter or do something with a result: open, copy, cut, rename, delete, right-click or look at its properties. Ctrl+Space in the search box completes what you typed from past searches, or lists the matches if there is more than one. The ⌄ button in the box and the Down key list the past searches that match what you typed, or all of them if none do. The button is only there while history is on and has something in it. In the list Up and Down choose, Enter searches, Delete or the cross forgets, and Esc closes it. Tick **Always show suggestions while typing** to get the list without asking. **Show Search History** (Ctrl+Shift+H) lists everything with how often and when it was used, to search again, edit or remove. It keeps 500 searches unless you choose another number, and can forget those not used for a number of days. They are stored in `~/.local/share/orca-files/search-history.tsv`. Esc closes the search box, and what you typed is there again when you reopen it in that pane, until you delete it.
- **Remembering the file type filter**, one choice for all panes or one for each. It is applied when you open the search bar, and nothing is searched until you type.

## New folders

**Rename** or F2 on several items opens a window with search and replace (regular expressions too), a new name, prefix, suffix, text formatting and numbering. It shows every new name first, and will not let two items end up with one name. Untick an item to leave it as it is, tick **Include what’s inside folders** to rename their contents too (hidden files only if the view shows them), and **Remember my entries** to start from them next time. One Undo (Ctrl+Z) takes the whole batch back. Where one name depended on another, as with folder contents or numbers moving along, it can’t be redone, and the Operations list undoes folder contents one level at a time, from the top.

**Create New → Folder** and Ctrl+Shift+N open a box for the name. A `/` in a name makes folders inside folders. **Folder icon** gives the new folder one of the colors or a KDE folder icon; with several folders, the one choice applies to all of them. Tick **Create multiple folders** to type one name per line, and Ctrl+Enter creates them. In that list Ctrl+click adds another cursor, Ctrl+drag another selection, Ctrl+Shift+drag selects a column, and Esc goes back to one cursor. Names that are already there are left as they are. Each new folder is its own step for Undo. Icons are only offered for folders on this computer, which includes mounted shares.

## Folder sizes

Folders show their number of items, as in Dolphin. **Calculate Folder Sizes** (Ctrl+K, or the right-click menu) adds up what is inside the selected folders, or inside all of them if no folder is selected, hidden files included. It turns the Size column on. A `~` means the figure is still being counted, or part of the folder could not be read. The sizes are still there after Back and Forward. They are thrown away when you press F5, and for a folder whose modification time has changed; changes deeper inside it don't show until you calculate again. Links inside a folder are not followed. It is not available in the columns view.

To have folders show sizes all the time, choose **Show size of contents** under **Configure Orca → View → Content Display**. This works on network shares too, where it takes much longer than counting items. You can add it to a pane's toolbar, change its shortcut, or take it out of the menu under **Configure Orca → Context Menu**.

## Media columns on shares and other drives

Columns such as Duration, Dimensions, Video Codec or Artist normally come from File Search, so they are greyed out for folders it has not read. Tick **Configure Orca → View → Content Display → Read media details from the files when File Search has none** and Orca reads them out of the files themselves. It is off by default.

The files on screen are read first and the columns fill in as they go. What was read is kept in `~/.cache/orca-files/media-details`, so a file is read again only when its size or modification time changes. Sorting by one of these columns reads every file in the folder, which can take a while on a share. This works for mounted shares, not for `smb://` addresses.

## Information on hover

Tick **Configure Orca → View → General → Show item information on hover**, then choose which of the Icons, Compact, Details and Columns views show it. All four are ticked to begin with.

**Customize Info Tips…** on the same page sets what the tooltip says. There is a layout for all files, and one each for folders, videos, music, images, documents, archives and programs. **New** and **Duplicate** make a type of your own for the extensions you give it (say `cr2 nef`), which wins over the built-in group. A type can also have no tooltip at all.

The thumbnail stands to the left of the details, under the file name. In a layout, `{thumbnail:right}` puts it on the other side, and `{thumbnail}` puts it between the lines before and after it. A number sets the longest side in pixels, up to 512, as in `{thumbnail:left:400}`; without one it is 256.

A layout is plain text. **Insert Field** adds things like `{size}`, `{duration}` or `{dimensions}`, plus checksums, folder size and command output. Two or more spaces start a new column. A line whose fields are all empty is left out. Select some text and use **Bold**, **Italic**, **Underline**, **Bigger**, **Smaller** or **Color…** to style it. **Reset** brings back one built-in layout, **Restore Defaults** all of them; your own types stay.

`{command:...}` puts the output of a bash command in the tooltip, with the file as `"$1"`. It runs again on every hover, for every file of that type, is stopped after 30 seconds, and only its first 10 lines are shown. Checksums and folder size work this way too, so on big files or slow shares they take a while.

The layouts are used the same way for local files and network shares. The one difference is media details (duration, codecs, dimensions and so on): tick **Include media details for files on network shares** to have them read there. It is off by default.

The Information panel (F11) doesn't use these layouts. It is still KDE's, with the media details added for shares when that box is ticked.

## Custom actions

**Configure Custom Actions…** (in the menu, under Configure) adds commands of your own to the right-click menu, the toolbar or a keyboard shortcut. Each one is a bash script. **Move Up** and **Move Down** set their order, which the right-click menu and the toolbars follow. The selected files are passed as `"$@"`, and `$ORCA_FOLDER`, `$ORCA_OTHER_FOLDER` (the other pane) and `$ORCA_EDITOR` are set. One ticked **Toolbar** is an action like any other in the toolbar settings, for the main toolbar and the pane toolbar. One ticked **Context menu** is listed under **Configure Orca → Context Menu**. The boxes follow those settings: taking an action off the toolbars, or unticking it there, unticks it here too.

You choose when an action is offered (files, folders, videos, images, chosen extensions and so on) and whether it runs in the background, in the terminal panel or in a new terminal window. Three examples are there to start with: a video contact sheet, a SHA-256 checksum and Open with Editor. Toolbar buttons made this way sit before the menu button and can't be moved in Configure Toolbars.

## Folder pictures

**Configure Orca → View → General → Folder Pictures…** shows a picture from inside a folder as that folder's thumbnail, such as `folder.jpg`, `cover.*` or `*-poster.jpg`. You set the names and their order. It is off by default, and needs previews turned on.

The same window has two options for folder previews, which count for every folder, matched or not: **Tilt pictures** leans them, and **Border around pictures** gives them a white edge. With both ticked, folders without a matched picture get KDE's own preview. With either unticked Orca draws it: up to four files in name order, so not always the same four KDE would show, and the layout differs slightly. Hovering still moves through the rest.

## Folder icons at small sizes

Many icon themes draw small folders as grey outlines. Orca scales the large folder icon down in the file view and Folders panel, so folders look the same at every zoom level.

## Columns that stay with their folder

A column you turn on in the details view stays on in that folder only. Every other folder keeps the default columns. To change the default, right-click the column header and choose **Use These Columns in All Folders**; **Use the Default Columns Here** takes a folder back. Both are also under View → Show Additional Information, where they say Fields. If you turned off the setting that uses one view style for all folders, each folder keeps its whole view as before and these two entries are not shown.

## Back up and restore

**Configure Orca → Backup** has a backup folder, which you set once. **Back Up** saves a zip there without asking, with the date and time in its name, so older backups stay. It can hold any of: settings, toolbars and shortcuts; view settings, tabs and folder labels; search history and the operations list; Places. The folder has to exist already, so a share that isn't mounted gives an error instead of a backup on the local disk. **Restore…** asks for a zip, puts back the parts you pick and restarts Orca. Close other Orca windows and let transfers finish first. What you had before is saved to `~/.local/share/orca-files/before-restore.zip`. Places are shared with other KDE programs, so restoring them changes them there too.

## Panels

Panels are locked to begin with. Right-click a panel's header, or the panel itself, for **Lock This Panel** and **Reset Size**; clicking the padlock in a header unlocks just that panel. **Lock Panels** in the menu still does all of them. A locked panel's edges can't be dragged, though resizing the window can still change its size. Each pane's tab sidebar is a panel too: it has the same two entries in its header and in the tabs' right-click menu, and locks on its own. This is not the same as **Lock Tab**, which keeps a tab on its folder.

**Reset All Panel Sizes** is in the menu and can be added to the toolbar. It puts side panels, the tab columns and the pane dividers back to their default sizes. Set those under **Configure Orca → Interface → Folders & Tabs → Configure Panel Sizes**: type the values, or arrange the window and click **Use Current Sizes**.

While you drag a side panel, a tab column or a pane divider, guides show the sizes, highlight them when they line up and snap on letting go:

| What you drag | Highlighted when |
|---|---|
| A tab column's edge | it is as wide as another tab column, or a side panel |
| The line between top and bottom panes | it is level with the one in the other column, or halfway if there is none |
| The line between left and right panes | both sides are equally wide |
| A side panel's edge | it is as wide as the panel on the other side, or a tab column |

Pane dividers can always be dragged. Side panels and tab columns have to be unlocked. The guides can be switched off on the same settings page.

## Saved layouts

The **Layout** button can keep the panes, their sizes, folders and tabs under a name. Opening a saved layout starts a new window with it, and `orca-files --layout ID` does the same from a terminal or shortcut. The ids are listed under `[Layouts]` in `orca-filesrc`. **Manage Layouts…** renames, replaces or deletes them.

To start with one, choose **A saved layout** under **Configure Orca → Interface → Folders & Tabs → Show on startup**. Window size is not part of a layout.

## File operations

Dates can be shown as `2026-12-26 14:30` under **Configure Orca → View → Content Display**, Date style. The Information panel and KDE's own windows, such as Properties, keep their own format.

The **Operations** button, also in the menu as **File Operations…**, lists what Orca has done to files: copy, move, rename, trash, link, new files and folders, and permanent deletion. It keeps 50 entries unless you choose another number, up to 100.

An entry can be undone while the files are still as that operation left them. If they have changed since, or the originals of a copy are gone, the button is replaced by **Changed since**. Permanent deletion can't be undone. A copy that replaced an existing file can be removed again, but the replaced file does not come back. Ctrl+Z and Ctrl+Shift+Z mark the matching entry **Undone** and back again. The list is kept in `~/.local/share/orca-files/operations.json`.

## Copying and moving

Copies and moves started in Orca share one window: the list of transfers on one side (the ⇆ button moves it to the other), and on the other the chosen one with its speed, a graph in your accent color, the time left, **Pause** and **Cancel**. When nothing arrives for a few seconds it says **Stalled**.

Running transfers are listed under **Copying** or **Moving**. Transfers that share a drive or a server take turns. A waiting one can be moved up or down, or started at once with **Start now**. Untick **Queue** to start everything right away. Separate Orca windows wait for each other but each lists only its own. Closing the transfer window leaves the transfers running; **Show Transfers** in the tray menu brings it back. Quitting Orca drops what is still waiting.

## Closing to the tray

Orca has a tray icon while it runs, and closing the last window leaves it there, so it keeps noticing changes to your folders. Click the icon, or start Orca again, to get the window back. **Quit** in the icon's menu ends every Orca window; Ctrl+Q closes only the one you are in. **Tray icon** picks a colored one or a one-color one that follows the Plasma panel, with or without the wave. You can also turn the permanent icon or closing to the tray off, on the Folders & Tabs page. Orca doesn't start by itself when you log in.

## Tags on several items

**Assign Tags** also shows up when more than one file or folder is selected. A tag that only some of them have says how many; ticking it gives it to all of them.

## Fixes

- Expanding a folder in details view could select the items inside it.
- Cut files stopped looking cut if you started another move before the first one finished.
- Locked panels keep their title.
- Erasing the search box closed the search bar, so one Backspace too many went back a folder.
- A search starting while you typed dropped the selection in the search box and what Ctrl+Z could undo.
- **Rescan Now** scans the added search folders again. Add it to the main toolbar with **Configure Toolbars**.
- "File Already Exists" opens on top of the transfer window and gets the keyboard.
- Right-clicking empty space in search results no longer offers Empty Trash.
- The search bar no longer sometimes opens with its Here and Everywhere row cut off.
- The toolbar editor tells apart actions that shared a name, such as "Sort by: Size" and "Show: Size".

## Restore Defaults

Besides the button in **Configure Orca**, there is one for the lists of colors and statuses, Folder Pictures, Customize Info Tips, the search settings window and the display style window. It changes only what that window shows.

## Moving to a newer Dolphin release

```bash
git remote add upstream https://github.com/KDE/dolphin.git
git fetch upstream --tags
git rebase --onto vNEW vOLD orca
```

Replace `vOLD` with the version Orca is currently based on and `vNEW` with the new one.
