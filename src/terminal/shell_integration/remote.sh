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
# Clears what those files wrote, and tells that this works here.
printf '\033[H\033[2J@mark@'
# A server shows these only when it is asked for a shell and not for a command.
[ -e ~/.hushlogin ] || cat /run/motd.dynamic /etc/motd 2>/dev/null
@environment@
MUXORA_DIRECTORY=@directory@
