# bash completion for simcm and simcm32
#
# Installed to:
#   /usr/share/bash-completion/completions/simcm
# with a symlink:
#   /usr/share/bash-completion/completions/simcm32 -> simcm
#
# The same function handles both binaries; the --reader dynamic completion
# is intentionally skipped (it requires a live PC/SC context) and falls
# back to no suggestion, which is safe.

_simcm_complete()
{
    local cur prev words cword
    _init_completion || return

    # Options that take a following argument (not completed as flags)
    local -A _takes_arg=(
        [--input]=1
        [--output]=1
        [--reader]=1
        [--shorten-names]=1
        [--pin]=1
        [--messages-dir]=1
        [--ef]=1
    )

    # Complete the argument of the previous word if it takes one
    case "${prev}" in
        --input)
            # CSV input file
            _filedir 'csv'
            return
            ;;
        --output)
            # CSV output file or '-' for stdout.
            # Populate file completions first, then append the '-' (stdout) option
            # so that _filedir does not overwrite it.
            _filedir 'csv'
            COMPREPLY+=( $(compgen -W '-' -- "${cur}") )
            return
            ;;
        --reader)
            # Numeric reader index - no useful static list; leave empty
            return
            ;;
        --shorten-names)
            # Positive integer - no useful static list; leave empty
            return
            ;;
        --pin)
            # PIN value - never suggest anything for security
            return
            ;;
        --messages-dir)
            _filedir -d
            return
            ;;
        --ef)
            COMPREPLY=( $(compgen -W 'ADN FDN SDN' -- "${cur}") )
            return
            ;;
    esac

    # Suggest flags only when the current word looks like an option
    if [[ "${cur}" == -* ]]; then
        local opts='
            --show-readers
            --input
            --output
            --reader
            --ascii-only
            --wet-run
            --adf-only
            --shorten-names
            --ef
            --pin
            --enable-pin
            --disable-pin
            --messages-dir
            --debug
            --help
            -h
            --version
            -V
        '
        COMPREPLY=( $(compgen -W "${opts}" -- "${cur}") )
        return
    fi

    # No bare positional arguments are accepted by simcm/simcm32
}

complete -F _simcm_complete simcm
complete -F _simcm_complete simcm32
