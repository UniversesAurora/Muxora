export MUXORA_ENVIRONMENT="$(sh -c 'tr "\000" "\n" 2>/dev/null </proc/$PPID/environ')"; exec sh -c 'eval "$(printf %s "$0" | tr "\013\014\007\010" "\047\134\012\041")"' '@script@'
