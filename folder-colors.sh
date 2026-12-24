#!/bin/bash
# New shades for the colored Breeze folders. Copies them into ~/.local/share/icons; system files are not touched.
#   bash folder-colors.sh          apply
#   bash folder-colors.sh --undo   go back to the stock Breeze colors
set -e
python3 -I - "$1" <<'PY'
import glob, os, re, sys

COLORS = dict(red='#da4453', orange='#f47a20', yellow='#f5c02c', green='#5aab3c', cyan='#12a594', blue='#3b5bc4',
              violet='#9b4ab8', magenta='#d6408c', brown='#8c6446', grey='#98a2ab', black='#3a4046')
SYSTEM = os.environ.get('ICON_SOURCE', '/usr/share/icons')
USER = os.path.join(os.environ.get('XDG_DATA_HOME') or os.path.expanduser('~/.local/share'), 'icons')
MARK = '<!-- dolphin-patched folder color -->'
undo = sys.argv[1] == '--undo'
done = skipped = 0

for theme in ('breeze', 'breeze-dark'):
    for name, color in COLORS.items():
        for source in glob.glob(f'{SYSTEM}/{theme}/places/*/folder-{name}.svg'):
            target = os.path.join(USER, os.path.relpath(source, SYSTEM))
            ours = os.path.isfile(target) and MARK in open(target).read()
            if os.path.lexists(target) and not ours:
                skipped += 1        # an icon you put there yourself
                continue
            if undo:
                if ours:
                    os.remove(target)
                    done += 1
                continue
            svg = open(source).read()
            # the folder's own color is the one written on the shapes; white highlights stay
            svg, count = re.subn(r'(fill:\s*|fill=")#(?!fff)[0-9a-fA-F]{6}', lambda m: m.group(1) + color, svg)
            if not count:
                skipped += 1
                continue
            svg = svg.replace('class="ColorScheme-Accent"', '')
            svg = svg.replace('</svg>', MARK + '</svg>')
            os.makedirs(os.path.dirname(target), exist_ok=True)
            open(target, 'w').write(svg)
            done += 1

cache = os.path.join(os.environ.get('XDG_CACHE_HOME') or os.path.expanduser('~/.cache'), 'icon-cache.kcache')
if os.path.exists(cache):
    os.remove(cache)
print(f"{'Removed' if undo else 'Wrote'} {done} icons" + (f", skipped {skipped}" if skipped else ''))
if not done and not undo:
    sys.exit('No Breeze folder icons found to recolor.')
PY
