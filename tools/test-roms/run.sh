#!/usr/bin/env bash
# Runs every test ROM of roms.txt with plumemu-headless (or an older plumsg-headless) and keeps what each one showed.
#
#   run.sh HEADLESS ROMS_DIR OUT_DIR [ONLY]
#
# ONLY is an extended regex on the ROM's name (they start with the console: nes-, gb-, snes-...): only those are run.
#
# ROMS_DIR is where the downloads are kept (fetched once, reused by later runs);
# OUT_DIR gets one folder per ROM: frame_NNNNNN.png every 300 frames, last.png, the
# hash of every frame (hashes.txt) and the run's summary (run.json).
set -u
headless=$(realpath "$1")
roms=$2
out=$3
here=$(dirname "$(realpath "$0")")
mkdir -p "$roms" "$out"

only=${4:-}

# Every extension plumemu opens, for any console (the downloads that are a zip).
rom_exts='md|gen|bin|smd|32x|sms|gg|sg|nes|fds|unf|gb|gbc|gba|sfc|smc|fig|swc|pce|sgx|ws|wsc|ngp|ngc|a26|a52|a78|lnx|col|cv|rom|mx1|mx2|vb|vboy|vec|neo'

while IFS='|' read -r name issue url frames script; do
    name=$(echo "$name" | xargs)
    [[ -z "$name" || "$name" == \#* ]] && continue
    [[ -n "$only" ]] && ! [[ "$name" =~ $only ]] && continue
    issue=$(echo "$issue" | xargs)
    url=$(echo "$url" | xargs)
    frames=$(echo "$frames" | xargs)
    if [[ "$url" == - ]]; then
        # Built or fetched by the workflow itself into ROMS_DIR/name/ (a ROM that is
        # only source code upstream): run every ROM found there.
        file="$roms/$name/-"
    else
        file="$roms/$name/$(basename "$url")"
    fi
    if [[ "$url" != - && ! -s "$file" ]]; then
        mkdir -p "$roms/$name"
        if ! curl -sSfL --retry 3 -o "$file" "$url"; then
            echo "::warning::$name: could not download $url"
            continue
        fi
        if [[ "$file" == *.zip ]]; then
            (cd "$roms/$name" && unzip -qo "$(basename "$file")")
        fi
    fi
    # The ROMs to run: the download itself, or each ROM in the zip.
    mapfile -t games < <(if [[ "$file" == *.zip || "$url" == - ]]; then
        find "$roms/$name" -type f | grep -iE "\.($rom_exts)$" | sort
    else
        echo "$file"
    fi)
    if [[ ${#games[@]} -eq 0 ]]; then
        echo "::warning::$name: no ROM in $roms/$name"
        continue
    fi
    for game in "${games[@]}"; do
        run="$name"
        [[ ${#games[@]} -gt 1 ]] && run="$name/$(basename "$game")"
        dir="$out/$run"
        mkdir -p "$dir"
        args=(--frames "$frames" --png-every 300 --out-dir "$dir" --png "$dir/last.png"
              --hash-log "$dir/hashes.txt" --json "$dir/run.json" --quiet)
        IFS=';' read -ra lines <<< "$script"
        for line in "${lines[@]}"; do
            line=$(echo "$line" | xargs)
            [[ -n "$line" ]] && args+=(--do "$line")
        done
        echo "== $run ($issue)"
        timeout 600 "$headless" "$game" "${args[@]}" > "$dir/log.txt" 2>&1
        echo "$?" > "$dir/exit-code.txt"
    done
done < "$here/roms.txt"
