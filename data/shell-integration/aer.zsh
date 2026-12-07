# aer shell integration for zsh. Add to ~/.zshrc:
#   [[ $TERM_PROGRAM == aer ]] && . ~/.local/share/aer/shell-integration/aer.zsh   (system install: /usr/share/aer)
# Marks prompts, typed commands and their output (OSC 133) and reports the working directory
# (OSC 7). aer uses them for previous/next prompt and copy-last-output. Prints nothing else.
[[ -o interactive ]] || return 0
(( ${+__aer_si} )) && return 0
typeset -g __aer_si=1 __aer_ran=

__aer_precmd() {
    local s=$?
    [[ -n $__aer_ran ]] && printf '\e]133;D;%s\a' $s
    __aer_ran=
    local LC_ALL=C p=$PWD out= c i
    for (( i = 1; i <= ${#p}; i++ )); do
        c=$p[i]
        case $c in [A-Za-z0-9/._~-]) out+=$c ;; *) out+=$(printf '%%%02X' "'$c") ;; esac
    done
    printf '\e]7;file://%s%s\a' "${HOST:-}" "$out"
    [[ $PS1 == *'133;A'* ]] || PS1=$'%{\e]133;A\a%}'$PS1
    [[ $PS1 == *'133;B'* ]] || PS1+=$'%{\e]133;B\a%}'
}

__aer_preexec() { __aer_ran=1; printf '\e]133;C\a'; }

autoload -Uz add-zsh-hook
add-zsh-hook precmd __aer_precmd
add-zsh-hook preexec __aer_preexec
