# the greeting of a new terminal. "funcsave fish_greeting" after writing your own replaces it, "set -U fish_greeting" turns it off
function fish_greeting
    if set -q fish_greeting
        test -n "$fish_greeting"; and echo $fish_greeting
        return
    end
    if type -q fastfetch; and test "$COLUMNS" -ge 50
        set -l logo
        test "$COLUMNS" -lt 74; and set logo --logo none
        fastfetch --config /usr/share/argonix/fastfetch.jsonc $logo
        echo
    end
end
