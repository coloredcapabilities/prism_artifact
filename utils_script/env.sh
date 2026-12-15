#!/bin/bash
# Shared settings for the PRISM artifact scripts. Source this file; every
# value can be overridden from the environment.
#
#   CHERI_ROOT   cheribuild source/output root        (default: $HOME/cheri)
#   SGX_COMPAT   SGX-compatible runtime + examples    (default: $CHERI_ROOT/cheritee/sgx-compat)
#   SSH_PORT     host port forwarded to the guest ssh (default: 10003, what
#                `cheribuild.py run-riscv64-purecap` uses)
#   SSH_TARGET   guest login                          (default: root@127.0.0.1)
#   RESULTS_DIR  where host-side copies of logs go    (default: $CHERI_ROOT/results)
#   SSH_MUX_DIR  directory for the ssh control socket  (default: $TMPDIR or /tmp)
#
# Scripts also accept "[user@host] [-p port]" positional overrides, e.g.
#   ./run_juliet.sh root@<board> -p 22            # FPGA board instead of QEMU

CHERI_ROOT=${CHERI_ROOT:-$HOME/cheri}
SGX_COMPAT=${SGX_COMPAT:-$CHERI_ROOT/cheritee/sgx-compat}
SSH_PORT=${SSH_PORT:-10003}
SSH_TARGET=${SSH_TARGET:-root@127.0.0.1}
RESULTS_DIR=${RESULTS_DIR:-$CHERI_ROOT/results}

parse_target_args() {
    # usage: parse_target_args "$@"  -> sets SSH_TARGET / SSH_PORT
    local expect_port=0
    for arg in "$@"; do
        if [ "$expect_port" = 1 ]; then SSH_PORT="$arg"; expect_port=0; continue; fi
        case "$arg" in
            -p)     expect_port=1 ;;
            *@*)    SSH_TARGET="$arg" ;;
        esac
    done
}

# All commands are multiplexed over one ssh connection (ControlMaster). The
# guest's sshd listener makes ~700 heap allocations per accepted connection
# and the libc otype pool overflows into the hue bits after 32,767 (see
# README.md, "Run it on a freshly booted guest"), so the listener dies after
# ~48 plain connections per boot; one multiplexed connection carries >1,000
# commands. SSH_MUX_DIR holds the control socket (must be a local filesystem).
SSH_MUX_DIR=${SSH_MUX_DIR:-${TMPDIR:-/tmp}}
SSH_OPTS="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o BatchMode=yes -o ConnectTimeout=5 -o LogLevel=ERROR \
  -o ControlMaster=auto -o ControlPath=$SSH_MUX_DIR/prism-ssh-%C -o ControlPersist=1800"
gssh() { ssh -p "$SSH_PORT" $SSH_OPTS "$SSH_TARGET" "$@"; }
gscp_to() { # gscp_to <local files...> <remote dir>
    local dst="${@: -1}"; local n=$(($#-1))
    scp -P "$SSH_PORT" $SSH_OPTS "${@:1:$n}" "$SSH_TARGET:$dst"
}
gscp_from() { scp -P "$SSH_PORT" $SSH_OPTS "$SSH_TARGET:$1" "$2"; }

wait_for_guest() { # wait_for_guest [seconds]
    local t=${1:-600} i=0
    until gssh true 2>/dev/null; do
        i=$((i+5)); [ $i -ge "$t" ] && { echo "guest not reachable on $SSH_TARGET:$SSH_PORT after ${t}s"; return 1; }
        sleep 5
    done
}

mkdir -p "$RESULTS_DIR"
