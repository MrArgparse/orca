<p align="center"><img src="src/icons/io.github.mrargparse.orca.svg" width="220" alt=""></p>

<h1 align="center">Orca</h1>

<p align="center"><img src="screenshots/beta.svg" alt="Beta"></p>

<p align="center">Orca is still in beta. Expect rough edges, and keep backups.</p>

My fork of [Dolphin](https://apps.kde.org/dolphin/), KDE's file manager, based on version 26.12.0. It has the things I kept missing.

This is a personal project, not affiliated with or supported by KDE. Please report problems in this repository's Issues, not on KDE's bug tracker.

## Features

Panes and tabs

- Up to four panes in one window, each with its own toolbar, which you can rearrange
- Tabs for every pane, on top or in a sidebar with a search box
- Pin, lock, rename and color tabs, or move several at once
- Saved layouts that bring back panes, folders and tabs
- Lock panels so they don't move or resize by accident

Folders

- Folder colors and statuses, shown as columns you can sort by
- Create many folders at once, nested ones too, with a color or icon for all of them
- Folder sizes on demand (Ctrl+K)
- A picture from inside a folder as its thumbnail
- Folder previews with or without the white border and the tilt
- Folder icons that look the same at every zoom level
- Lock panels one at a time, choose the sizes reset goes back to, and line panels, tab columns and panes up with guides
- Columns that stay with the folder you turned them on in

Search

- Instant results in folders you add, without Baloo
- Wildcards, exclusions, regular expressions, file type and date filters
- Search history, if you turn it on

Files

- Batch rename with search and replace, numbering and a preview
- Copy and move queue in one window, with pause and a speed graph
- A list of past file operations that you can undo from
- Media columns (duration, dimensions, codecs) on network shares
- Info tips you can lay out yourself

And the rest

- Your own commands in the right-click menu, toolbar or on a shortcut
- Back up the whole configuration to a folder of your choice with one button, and restore it
- Tray icon, so closing the window keeps Orca running
- German, French, Spanish, Portuguese (Brazil), Italian, Dutch, Polish, Russian, Simplified Chinese and Japanese, besides English

The [guide](docs/GUIDE.md) explains each of these.

![Split view with vertical tabs on both sides](screenshots/tabs.png)

![Color and Status columns](screenshots/columns.png)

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

- The translations of what Orca added were machine made and no native speaker has checked them. Corrections are welcome.
- The documentation is this page and the [guide](docs/GUIDE.md). There is no in-app handbook.
- Version control in the view (git and friends) comes from the `dolphin-plugins` package, which pulls in Dolphin.

## Updating

To get the latest Orca:

```bash
git pull
cd packaging
makepkg -sif
```

After a big Qt or KDE Frameworks update, run `makepkg -sif` again.

## License

Same as Dolphin. See the `LICENSES` folder and the headers in each file. The folder shape used for your own colors comes from KDE's Breeze icons (LGPL).
