if [[ $TERM_PROGRAM == Muxora && -z ${muxora_integration-} ]]; then
    muxora_integration=1
    muxora_precmd() {
        local code=$?
        printf '\e]133;D;%s\e\\\e]7;file://%s%s\e\\\e]133;A\e\\' "$code" "$HOST" "${PWD//\%/%25}"
        return $code
    }
    muxora_preexec() { printf '\e]133;C\e\\' }
    precmd_functions=(muxora_precmd $precmd_functions)
    preexec_functions+=(muxora_preexec)
    PS1="$PS1"$'%{\e]133;B\e\\%}'
fi
