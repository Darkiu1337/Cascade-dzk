# fish completion for cascade
# Install as /usr/share/fish/vendor_completions.d/cascade.fish or
# ~/.local/share/fish/vendor_completions.d/cascade.fish.

complete -c cascade -f

complete -c cascade -n '__fish_use_subcommand' -a add -d 'Add URLs, magnet links or .torrent files to the download queue'
complete -c cascade -n '__fish_use_subcommand' -a batch -d 'Add a batch of URLs or magnet links to the download queue'
complete -c cascade -n '__fish_use_subcommand' -a list -d 'Show downloads in the queue as JSON'
complete -c cascade -n '__fish_use_subcommand' -a status -d 'Show downloads in the queue as JSON'
complete -c cascade -n '__fish_use_subcommand' -a pause -d 'Pause a download by ID'
complete -c cascade -n '__fish_use_subcommand' -a resume -d 'Resume a download by ID'
complete -c cascade -n '__fish_use_subcommand' -a remove -d 'Remove a download by ID from the queue'
complete -c cascade -n '__fish_use_subcommand' -a open -d 'Open a downloaded file by ID'
complete -c cascade -n '__fish_use_subcommand' -a extract -d 'Extract a completed archive by ID'
complete -c cascade -n '__fish_use_subcommand' -a verify -d 'Verify a download checksum by ID'
complete -c cascade -n '__fish_use_subcommand' -a pause-all -d 'Pause all active downloads'
complete -c cascade -n '__fish_use_subcommand' -a resume-all -d 'Resume paused downloads'
complete -c cascade -n '__fish_use_subcommand' -a open-folder -d 'Open the download folder'

complete -c cascade -n '__fish_use_subcommand' -s h -l help -d 'Show help'
complete -c cascade -n '__fish_use_subcommand' -s v -l version -d 'Print the version'
complete -c cascade -n '__fish_use_subcommand' -l background -d 'Start without showing the window'
complete -c cascade -n '__fish_use_subcommand' -l new-download -d 'Open the New Download dialog'
complete -c cascade -n '__fish_use_subcommand' -l pause-all -d 'Pause all active downloads'
complete -c cascade -n '__fish_use_subcommand' -l resume-all -d 'Resume paused downloads'
complete -c cascade -n '__fish_use_subcommand' -l open-folder -d 'Open the download folder'
complete -c cascade -n '__fish_use_subcommand' -l show -d 'Show or raise the Cascade window'

complete -c cascade -n '__fish_seen_subcommand_from add batch' -l paused -d 'Add the new downloads paused'
complete -c cascade -n '__fish_seen_subcommand_from add batch' -l no-start -d 'Add the new downloads paused'
complete -c cascade -n '__fish_seen_subcommand_from add batch' -l dir -r -d 'Destination directory'
complete -c cascade -n '__fish_seen_subcommand_from add batch' -l connections -r -d 'Number of connections'
complete -c cascade -n '__fish_seen_subcommand_from add batch' -l show -d 'Show the window after adding'
complete -c cascade -n '__fish_seen_subcommand_from add batch list status' -l json -d 'Print JSON output'
complete -c cascade -n '__fish_seen_subcommand_from remove' -l delete-file -d 'Also delete the downloaded file'
complete -c cascade -n '__fish_seen_subcommand_from add batch list status pause resume remove open extract verify pause-all resume-all open-folder' -s h -l help -d 'Show help'
