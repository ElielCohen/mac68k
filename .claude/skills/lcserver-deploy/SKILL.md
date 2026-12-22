---
name: lcserver-deploy
description: Build the lcserver Docker image (chat relay and web gateway for the Mac) and install or update it on a Synology NAS or another Docker host, including the sign-in token and the tests. Use when the helpers must move to, or be updated on, an always-on machine.
---

# Deploying lcserver

Step-by-step reference with every command: `docs/nas-install.md`. Follow it; this file
adds what an assistant must watch for.

## Before starting, find out

- The host's processor (build for `linux/amd64` unless told otherwise) and its address.
- Whether SSH works with a key (`ssh -o BatchMode=yes user@host true`).
- The Mac's address (`LC_HOST`, `LC_ALLOWED` in `docker-compose.yml`).
- The host's clock: `date -u +%s` there and here must agree.

## What only the person can do

- **Type passwords.** A non-interactive shell cannot show a password prompt: `ssh-copy-id`,
  and `sudo` on the host, have to be run by the person in a real terminal. Give them the
  exact line.
- **Create the sign-in token** with `claude setup-token`, and write it on the host with the
  `read -s` line from the guide. Never ask them to paste it into the conversation, never
  `cat` the `.env` file, never put it in the image or the compose file.

## Order of work

1. Build and save the image (about 1 GB, several minutes under emulation).
2. Create the folder on the host, copy the compose file and the archive, compare checksums.
3. Create an empty `.env` with mode 600; the person fills it in.
4. The person runs `sudo docker load`, `sudo docker-compose up -d`, `sudo docker logs lcserver`.
5. Test through an SSH tunnel (connections from elsewhere than the Mac are refused by
   design): the gateway with `lcweb/testclient.py`, the relay with an `ASK` line.
6. Point the Mac's applications at the host and test from the Mac with a screenshot.

## Known traps

- **Synology home folders are too open for SSH keys**: `chmod 755 ~`, `700 ~/.ssh`,
  `600 ~/.ssh/authorized_keys`.
- **The gateway's log line comes a few seconds after the relay's.** Check that port 6802
  listens before concluding it failed.
- **The Intel image cannot be tested on an Apple Silicon computer**: Chromium crashes under
  emulation. Test the native build locally, and the Intel one on the host.
- **Bridge networking hides the Mac's address**: the helpers then see the Docker gateway and
  refuse it. The compose file uses host networking for this reason.
- **`data/` must be writable by the container's user**; the start script takes ownership.
  A bind mount that forbids `chown` (Docker Desktop on macOS) needs a named volume instead.
- **`Not logged in`** in the chat means the token is absent or no longer valid.
