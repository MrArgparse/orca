<img src="src/icons/io.github.mrargparse.orca.svg" width="96" alt="">

# Orca

My fork of [Dolphin](https://apps.kde.org/dolphin/), KDE's file manager, based on version 26.12.0. It has the things I kept missing: tabs for each side of a split view, and a way to color and mark folders.

This is a personal project, not affiliated with or supported by KDE. Please report problems with it here, not on KDE's bug tracker.

![Split view with vertical tabs on both sides](screenshots/tabs.png)

## What's different

### Tabs for each side of the split

Each side of a split view has its own tabs, on top or in a sidebar. Turn on **Vertical Tabs** in the panels menu and choose left or right.

- Switching tabs doesn't reload the folder, and your selection and scroll position stay put.
- Right-click a tab to pin, lock, rename, color or duplicate it, move it to the other side, or detach it.
- A locked tab keeps its folder. Opening another folder from it opens a new tab.
- Select several tabs with Ctrl or Shift to move, sort or close them together.
- Folders opened from other programs go to a new tab on the active side instead of undoing your split. This needs the setting that opens new folders in tabs.

### Folder colors and statuses

A folder can have a color and one status: Checked, Important, Flagged or Pinned. Both show up as columns you can sort by (details view, right-click the column header). Pinned folders stay at the top no matter how you sort.

The colors are Orca's own, picked to be easy to tell apart. Your icon theme is left as it is.

![Color and Status columns](screenshots/columns.png)

![Folder Color and Folder Status menus](screenshots/menus.png)

Labels are saved in `~/.local/share/orca-files/folder-labels.json`. Colors are also written to the folder's `.directory` file, so other file managers show your theme's version of the same color. Labels follow renames and moves on the same drive done from KDE programs. Moving a folder to another drive, or renaming it from a terminal or another computer, loses them.

### Search as you type

Press Ctrl+F in any folder and type. Orca keeps its own list of file names, so results show up as you type, without Baloo.

- Add the folders you search most under **Configure Orca → Search**. Their lists are saved, and changes are picked up while Orca is running. Any other folder is scanned when you search it.
- The **Filter** button has Match case, Match whole words, Match path, Regular expression, a file type and a date.
- Words are matched separately, `*` and `?` work as wildcards, and a word with a `/` is matched against the whole path.
- On network shares, changes made from other computers are only found by rescanning. You can have a folder rescanned every so often.
- Searching in file contents still reads the files, and starts when you press Enter. It is faster with `ripgrep`, and `ripgrep-all` adds PDFs, documents and subtitles.

### Tags on several items

**Assign Tags** also shows up when more than one file or folder is selected. A tag that only some of them have says how many; ticking it gives it to all of them.

### Fixes

- Expanding a folder in details view could select the items inside it.
- Cut files stopped looking cut if you started another move before the first one finished.
- Locked panels keep their title.

## Install

Orca is made for Arch Linux with KDE Plasma. It builds into a package of its own and doesn't need Dolphin. If you have Dolphin, both can be installed and running at the same time.

```bash
sudo pacman -S --needed base-devel git
git clone -b orca https://github.com/MrArgparse/orca.git
cd orca/packaging
makepkg -si
```

Then start **Orca** from the launcher, or run `orca-files`. If you have used Dolphin, Orca asks the first time whether to copy its settings, tabs and folder labels. Say no to start fresh.

## Make it the default

Open System Settings, go to **Default Applications** and pick Orca as the file manager.

Meta+E and "Show in folder" (in browsers, download lists and so on) then go to Orca. Pick another file manager and they go back to Dolphin. If you have given Meta+E to something else, it is left alone.

If the change doesn't happen within a few seconds, open Orca once. An open Dolphin window still answers "Show in folder", so close it after switching.

## Uninstall

Choose another default file manager first, so Meta+E is handed back. Then:

```bash
sudo pacman -R orca-files
```

## Good to know

- Menus and messages that Orca changed or added are in English only.
- There is no handbook. This page is the documentation.
- Version control in the view (git and friends) comes from the `dolphin-plugins` package, which pulls in Dolphin.

## Updating

To get the latest Orca:

```bash
git pull
cd packaging
makepkg -sif
```

After a big Qt or KDE Frameworks update, run `makepkg -sif` again.

To move to a newer Dolphin release:

```bash
git remote add upstream https://github.com/KDE/dolphin.git
git fetch upstream --tags
git rebase --onto vNEW vOLD orca
```

Replace `vOLD` with the version this is currently based on and `vNEW` with the new one.

## License

Same as Dolphin. See the `LICENSES` folder and the headers in each file. The folder icons are recolored from KDE's Breeze icons (LGPL).
