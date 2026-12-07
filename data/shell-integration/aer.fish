# aer shell integration for fish. Add to ~/.config/fish/config.fish:
#   test "$TERM_PROGRAM" = aer; and source ~/.local/share/aer/shell-integration/aer.fish   (system install: /usr/share/aer)
# Marks prompts, typed commands and their output (OSC 133) and reports the working directory
# (OSC 7). aer uses them for previous/next prompt and copy-last-output. Prints nothing else.
status is-interactive; or exit 0
set -q __aer_si; and exit 0
set -g __aer_si 1

function __aer_cwd --on-event fish_prompt
    printf '\e]7;file://%s%s\a' (prompt_hostname) (string escape --style=url -- $PWD)
end

# fish 4 marks prompts and commands itself (OSC 133 A/C/D); older versions need it done here.
string match -qr '^[0-3]\.' -- $version; or exit 0

function __aer_preexec --on-event fish_preexec
    printf '\e]133;C\a'
end

function __aer_postexec --on-event fish_postexec
    printf '\e]133;D;%s\a' $status
end

# Wrap the prompt so A comes before it and B after it, whatever prompt is defined.
functions -q fish_prompt; and functions -c fish_prompt __aer_user_prompt
function fish_prompt
    printf '\e]133;A\a'
    functions -q __aer_user_prompt; and __aer_user_prompt
    printf '\e]133;B\a'
end
