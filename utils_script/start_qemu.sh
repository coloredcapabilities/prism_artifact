#!/bin/bash
# Boot the PRISM CheriBSD guest in QEMU (console in this terminal).
#
#   ./start_qemu.sh            # foreground: console here, ssh on $SSH_PORT
#   ./start_qemu.sh -d         # background: console log in $RESULTS_DIR/qemu_console.log
#
# The guest firmware is the PRISM HMM (bbl-riscv64cheri-virt-fw_jump.bin),
# the kernel has /dev/tee. Boot takes 3-5 minutes; ssh becomes available at
# "login:". Stop with: pkill -u "$USER" -f "[q]emu-system-riscv64cheri -M"
set -u
. "$(dirname "$0")/env.sh"
cd "$CHERI_ROOT/cheribuild"
# cheribuild forwards guest port 22 to $SSH_PORT (its default is 10003).
if [ "${1:-}" = "-d" ]; then
    nohup python3 ./cheribuild.py run-riscv64-purecap --run-riscv64-purecap/ssh-forwarding-port="$SSH_PORT" \
        < /dev/null > "$RESULTS_DIR/qemu_console.log" 2>&1 &
    echo "QEMU started in background (pid $!), console: $RESULTS_DIR/qemu_console.log"
    echo "Waiting for ssh on $SSH_TARGET:$SSH_PORT ..."
    wait_for_guest 900 && echo "guest up: $(gssh uname -r)"
else
    exec python3 ./cheribuild.py run-riscv64-purecap --run-riscv64-purecap/ssh-forwarding-port="$SSH_PORT"
fi
