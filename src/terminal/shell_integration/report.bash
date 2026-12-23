if [ "$TERM_PROGRAM" = Muxora ] && [ -z "${muxora_integration-}" ]; then
    muxora_integration=1
    muxora_prompt() {
        local code=$?
        printf '\e]133;D;%s\e\\\e]7;file://%s%s\e\\\e]133;A\e\\' "$code" "$HOSTNAME" "${PWD//%/%25}"
        return $code
    }
    PROMPT_COMMAND="muxora_prompt${PROMPT_COMMAND:+;$PROMPT_COMMAND}"
    PS1="$PS1"'\[\e]133;B\e\\\]'
    PS0="${PS0-}"'\e]133;C\e\\'
fi
