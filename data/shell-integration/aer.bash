# aer shell integration for bash >= 4.4. Add to ~/.bashrc:
#   [ "$TERM_PROGRAM" = aer ] && . ~/.local/share/aer/shell-integration/aer.bash   (system install: /usr/share/aer)
# Marks prompts, typed commands and their output (OSC 133) and reports the working directory
# (OSC 7). aer uses them for previous/next prompt and copy-last-output. Prints nothing else.
[[ $- == *i* ]] || return 0
[[ -z ${__aer_si:-} ]] || return 0
__aer_si=1
__aer_ran=

__aer_cwd() { # OSC 7 with the path percent-encoded
    local LC_ALL=C p=$PWD out= c i
    for ((i = 0; i < ${#p}; i++)); do
        c=${p:i:1}
        case $c in [A-Za-z0-9/._~-]) out+=$c ;; *) printf -v c '%%%02X' "'$c"; out+=$c ;; esac
    done
    printf '\e]7;file://%s%s\a' "${HOSTNAME:-}" "$out"
}

__aer_precmd() { # first in PROMPT_COMMAND: $? is still the command's status
    local s=$?
    [[ -n $__aer_ran ]] && printf '\e]133;D;%s\a' "$s"
    __aer_ran=
    __aer_cwd
    return $s
}

__aer_postcmd() { # last in PROMPT_COMMAND: after any prompt framework has rebuilt PS1
    local s=$?
    [[ $PS1 == *'133;A'* ]] || PS1='\[\e]133;A\a\]'$PS1
    [[ $PS1 == *'133;B'* ]] || PS1+='\[\e]133;B\a\]'
    return $s
}

# PS0 is expanded after a command line is read, before it runs; the arithmetic subscript sets
# the flag and expands to nothing.
PS0+='${__aer_nil[__aer_ran=1]}\e]133;C\a'
if [[ $(declare -p PROMPT_COMMAND 2>/dev/null) == 'declare -a'* ]]; then
    PROMPT_COMMAND=(__aer_precmd "${PROMPT_COMMAND[@]}" __aer_postcmd)
else
    PROMPT_COMMAND="__aer_precmd${PROMPT_COMMAND:+; $PROMPT_COMMAND}; __aer_postcmd"
fi
