#compdef cascade
# zsh completion for cascade
# Install as /usr/share/zsh/site-functions/_cascade or
# ~/.local/share/zsh/site-functions/_cascade.

_cascade() {
    local -a commands
    commands=(
        'add:Add URLs, magnet links or .torrent files to the download queue'
        'batch:Add a batch of URLs or magnet links to the download queue'
        'list:Show downloads in the queue as JSON'
        'status:Show downloads in the queue as JSON'
        'pause:Pause a download by ID'
        'resume:Resume a download by ID'
        'remove:Remove a download by ID from the queue'
        'open:Open a downloaded file by ID'
        'extract:Extract a completed archive by ID'
        'verify:Verify a download checksum by ID'
        'pause-all:Pause all active downloads'
        'resume-all:Resume paused downloads'
        'open-folder:Open the download folder'
    )

    _arguments -C \
        '--background[Start without showing the window]' \
        '--new-download[Open the New Download dialog]' \
        '--pause-all[Pause all active downloads]' \
        '--resume-all[Resume paused downloads]' \
        '--open-folder[Open the download folder]' \
        '--show[Show or raise the Cascade window]' \
        '--version[Print the version]' \
        '-v[Print the version]' \
        '--help[Show help]' \
        '-h[Show help]' \
        '1:command:->cmd' \
        '*::arg:->args'

    case "$state" in
        cmd)
            _describe -t commands 'cascade command' commands
            ;;
        args)
            case "$words[1]" in
                add)
                    _arguments \
                        '--paused[Add the new downloads paused]' \
                        '--no-start[Add the new downloads paused]' \
                        '--dir=[Destination directory]:directory:_files -/' \
                        '--connections=[Number of connections]:connections:' \
                        '--show[Show the window after adding]' \
                        '--json[Print JSON output]' \
                        '--help[Show help]' \
                        '-h[Show help]' \
                        '*:url, magnet or .torrent:_files'
                    ;;
                batch)
                    _arguments \
                        '--paused[Add the new downloads paused]' \
                        '--no-start[Add the new downloads paused]' \
                        '--dir=[Destination directory]:directory:_files -/' \
                        '--connections=[Number of connections]:connections:' \
                        '--show[Show the window after adding]' \
                        '--json[Print JSON output]' \
                        '--help[Show help]' \
                        '-h[Show help]' \
                        '*:url or magnet:'
                    ;;
                list|status)
                    _arguments \
                        '--json[Print JSON output]' \
                        '--help[Show help]' \
                        '-h[Show help]'
                    ;;
                remove)
                    _arguments \
                        '--delete-file[Also delete the downloaded file]' \
                        '--help[Show help]' \
                        '-h[Show help]' \
                        '1:download id:'
                    ;;
                pause|resume|open|extract|verify)
                    _arguments \
                        '--help[Show help]' \
                        '-h[Show help]' \
                        '1:download id:'
                    ;;
                pause-all|resume-all|open-folder)
                    _arguments \
                        '--help[Show help]' \
                        '-h[Show help]'
                    ;;
            esac
            ;;
    esac
}

_cascade "$@"
