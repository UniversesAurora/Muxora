# On a server, before start.sh. The shell that the server ran this with is not
# interactive, but has read files of the user already, such as .zshenv. What
# they set is taken back, so that the shell to come starts as after any login.
muxora_environment=$MUXORA_ENVIRONMENT
unset MUXORA_ENVIRONMENT
if [ -n "$muxora_environment" ]; then
    for muxora_name in $(env | sed -n 's/^\([A-Za-z_][A-Za-z0-9_]*\)=.*/\1/p'); do
        unset "$muxora_name"
    done
    while IFS= read -r muxora_line; do
        case ${muxora_line%%=*} in
        "$muxora_line" | "" | [0-9]* | *[!A-Za-z0-9_]*) ;; # No variable that sh can set.
        *) export "$muxora_line" ;;
        esac
    done <<MUXORA_END
$muxora_environment
MUXORA_END
fi
# Variables may hold a password, and others on the server can read a command.
# So they are typed once this reads them, which nobody shows.
if [ "@asks@" ]; then
    muxora_terminal=$(stty -g)
    stty -echo
fi
# Clears what those files wrote, and tells that this works here.
printf '\033[H\033[2J@mark@'
# A server shows these only when it is asked for a shell and not for a command.
[ -e ~/.hushlogin ] || cat /run/motd.dynamic /etc/motd 2>/dev/null
if [ "@asks@" ]; then
    while IFS= read -r muxora_line && [ "$muxora_line" ]; do
        export "$muxora_line"
    done
    stty "$muxora_terminal"
fi
case $TERM in
xterm*|*256color) export COLORTERM="${COLORTERM:-truecolor}" ;; # Most servers do not let it through.
esac
muxora_directory=@directory@
[ -z "$muxora_directory" ] || cd "$muxora_directory" 2>/dev/null
if [ @session@ ]; then
    # Where the shell of the user finds it, which on a Mac only a login shell does.
    muxora_tmux=$("$SHELL" -l -c 'command -v tmux' 2>/dev/null </dev/null | tail -n 1)
    if [ -x "$muxora_tmux" ]; then
        case $("$muxora_tmux" -V) in
        "tmux 0."* | "tmux 1."[0-7]*) ;; # They know no -A.
        *) exec "$muxora_tmux" new-session -A -s @session@ ;;
        esac
    fi
    printf '%s\r\n' @missing@
fi
[ "@reports@" ] || exec "${SHELL:-sh}" -l
