# bash completion for cascade
# Install as /usr/share/bash-completion/completions/cascade or
# ~/.local/share/bash-completion/completions/cascade.

_cascade() {
    local cur cmd opts commands global_opts
    cur="${COMP_WORDS[COMP_CWORD]}"
    commands="add batch list status pause resume remove open extract verify pause-all resume-all open-folder"
    global_opts="--background --new-download --pause-all --resume-all --open-folder --show --version -v --help -h"

    if (( COMP_CWORD == 1 )); then
        COMPREPLY=( $(compgen -W "$commands $global_opts" -- "$cur") )
        return 0
    fi

    cmd="${COMP_WORDS[1]}"
    case "$cmd" in
        add|batch)
            opts="--paused --no-start --dir --connections --show --json --help -h"
            # add accepts URLs, magnet links and local .torrent paths; batch accepts URLs/magnets
            ;;
        list|status)
            opts="--json --help -h"
            ;;
        pause|resume|open|extract|verify)
            opts="--help -h"
            ;;
        remove)
            opts="--delete-file --help -h"
            ;;
        pause-all|resume-all|open-folder)
            opts="--help -h"
            ;;
        *)
            opts="$global_opts"
            ;;
    esac

    if [[ "$cur" == -* ]]; then
        COMPREPLY=( $(compgen -W "$opts" -- "$cur") )
    else
        COMPREPLY=()
    fi
    return 0
}

complete -F _cascade cascade
