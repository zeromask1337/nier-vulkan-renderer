#!/usr/bin/env bash
# Swap back to the untouched 2.1.1 player. Keep 2.3 and its saved mode.
set -euo pipefail
dst="$HOME/.local/share/nier-vulkan-2.1"
old="$HOME/.local/state/nier-vulkan/backups/2026-12-16-menu/player"
if pgrep -x 'NieRAutomata.ex' >/dev/null; then
    echo "Close NieR Automata before restoring the previous player." >&2
    exit 1
fi
for dir in "$dst" "$old"; do
    test -d "$dir" && test ! -L "$dir" || exit 1
    if compgen -G "$dir/bridge/.run.*" >/dev/null; then
        echo "A private launch is still present in $dir." >&2
        exit 1
    fi
    (cd "$dir" && sha256sum --quiet -c SHA256SUMS && cd bridge && sha256sum --quiet -c SHA256SUMS)
done
if [[ ! -e "$dst/bridge/bin/screen.bin" || -e "$old/bridge/bin/screen.bin" ]]; then
    echo "Expected the active 2.3 player and an unused 2.1.1 backup." >&2
    exit 1
fi
mv -T --no-copy --exchange "$old" "$dst"
echo "The 2.1.1 player is active. The newer player remains in $old."
echo "This restores the renderer files only. Your in-game settings are unchanged."
echo "For legacy 1440p Balanced select the 1504x848 input and Anti-Aliasing Off."
