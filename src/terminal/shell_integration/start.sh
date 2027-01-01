# Becomes the user's shell, which reports its directory and commands. No file of
# the user changes: Bash reads our lines from a pipe, Fish takes them via -C,
# and Zsh reads from a temporary directory that removes itself right after.
[ -z "$MUXORA_DIRECTORY" ] || cd "$MUXORA_DIRECTORY" 2>/dev/null
unset MUXORA_DIRECTORY MUXORA_START
case ${1:-$SHELL} in
*/bash|bash)
    # Only so does a login shell read a file of ours, but not the Bash of macOS.
    if [ "$(uname)" != Darwin ] && [ -e /dev/fd/3 ] 3</dev/null && command -v "$SHELL" >/dev/null 2>&1; then
        export ENV=/dev/fd/3
        exec "$SHELL" --posix -l -i 3<<'MUXORA_END'
@bashrc@
MUXORA_END
    fi
    ;;
*/zsh|zsh)
    export MUXORA_ZDOTDIR="$ZDOTDIR"
    if ZDOTDIR=$(mktemp -d 2>/dev/null) && cat >"$ZDOTDIR/.zshenv" 2>/dev/null <<'MUXORA_END'
@zshenv@
MUXORA_END
    then
        export ZDOTDIR
    else
        [ -z "$ZDOTDIR" ] || rm -rf "$ZDOTDIR" 2>/dev/null
        if [ -n "$MUXORA_ZDOTDIR" ]; then ZDOTDIR=$MUXORA_ZDOTDIR; else unset ZDOTDIR; fi
        unset MUXORA_ZDOTDIR
    fi
    ;;
*/fish|fish)
    muxora_fish=$(cat <<'MUXORA_END'
@fish@
MUXORA_END
    )
    # Only probe with -N so user config.fish is never executed twice.
    if "$SHELL" -N -C '' -c '' >/dev/null 2>&1; then
        exec "$SHELL" -l -C "$muxora_fish"
    fi
    unset muxora_fish
    ;;
esac
exec "${SHELL:-sh}" -l
