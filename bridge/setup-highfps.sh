#!/usr/bin/env bash
# Fetch only the author's pinned release files. No third-party timing DLL is redistributed.
set -euo pipefail
cd "$(dirname "$0")"
baseurl=https://raw.githubusercontent.com/Kajcsi/AutomataHighFPS/00415427bbb2bb8e4267c4c597374ac6e5a3e3e9
mkdir -p deps
check() {
    (cd "$1" && sha256sum --quiet --check <<'HASHES'
e61f3cbaa42a3212944f20929d04d4a45c45fda8f9559dd85700b16635898795  dinput8.dll
44218b40540e038244dd07f74816701283c357053ce2df9121c120b97fe85f93  AutomataHighFPS.ini
HASHES
    )
}
if check deps >/dev/null 2>&1; then exit 0; fi
if [[ -e deps/dinput8.dll || -e deps/AutomataHighFPS.ini ]]; then
    echo "Unexpected files in the HighFPS cache. Restore the original pair or use a fresh extraction." >&2
    exit 1
fi
stage=$(mktemp -d deps/.tmp.XXXXXXXX)
trap 'rm -rf -- "$stage"' EXIT
echo 'Fetching the pinned AutomataHighFPS build from Kajcsi on GitHub.' >&2
curl -fsSL --proto '=https' --proto-redir '=https' --retry 2 --max-time 60 -o "$stage/dinput8.dll" "$baseurl/build/dinput8.dll"
curl -fsSL --proto '=https' --proto-redir '=https' --retry 2 --max-time 60 -o "$stage/AutomataHighFPS.ini" "$baseurl/AutomataHighFPS.ini"
check "$stage"
mv -n "$stage/dinput8.dll" "$stage/AutomataHighFPS.ini" deps/
check deps
