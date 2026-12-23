# Becomes the user's shell, which reports its directory and commands. No file of
# the user changes: Bash reads our lines from a pipe, and Zsh from a directory
# that is gone right after.
[ -z "$MUXORA_DIRECTORY" ] || cd "$MUXORA_DIRECTORY" 2>/dev/null
unset MUXORA_DIRECTORY MUXORA_START
case ${1:-$SHELL} in
*/bash)
    exec "$SHELL" --rcfile /dev/fd/3 -i 3<<'MUXORA_END'
@bashrc@
MUXORA_END
    ;;
*/zsh)
    export MUXORA_ZDOTDIR="$ZDOTDIR"
    if ZDOTDIR=$(mktemp -d); then
        export ZDOTDIR
        cat >"$ZDOTDIR/.zshenv" <<'MUXORA_END'
@zshenv@
MUXORA_END
    else
        unset ZDOTDIR
    fi
    ;;
esac
exec "${SHELL:-sh}" -l
