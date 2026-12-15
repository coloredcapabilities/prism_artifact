#!/bin/bash
# Install Docker on Ubuntu/Debian via the official convenience script.
# Idempotent: skips if `docker` is already on PATH. Set FORCE=1 to reinstall.
#
# After a fresh install, log out and back in so the `docker` group applies,
# then verify with:  docker run --rm hello-world

set -e

FORCE="${FORCE:-0}"

if command -v docker >/dev/null 2>&1 && [ "$FORCE" -eq 0 ]; then
    echo "Docker is already installed, skipping."
    exit 0
fi

echo "Removing conflicting packages (if present)..."
for pkg in docker.io docker-doc docker-compose podman-docker containerd runc; do
    sudo apt-get remove -y "$pkg" >/dev/null 2>&1 || true
done

echo "Installing Docker via get.docker.com ..."
curl -fsSL https://get.docker.com -o /tmp/get-docker.sh
sudo sh /tmp/get-docker.sh
rm -f /tmp/get-docker.sh
sudo usermod -aG docker "$USER"

echo "Done. Log out and back in, then run: docker run --rm hello-world"
