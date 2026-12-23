# Running the helpers on a NAS (or any Docker host)

The chat and the browser on the Mac each need a helper on a modern machine: the relay
(port 6801) and the gateway (port 6802). The `lcserver` container holds both, so that the
Mac depends on an always-on box rather than on a laptop. This guide uses a Synology NAS
(tested on a DS920+, Intel Celeron J4125, 4 GB, DSM 7.3, Container Manager); any
Linux host with Docker follows the same steps.

## What the host needs

| Need | Detail |
|---|---|
| Processor | 64-bit Intel or AMD. ARM 64-bit works for the image built natively, but was only tested on a development machine |
| Memory | About 500 MB while a page is open; the compose file caps the container at 1.5 GB and 1.5 processor cores, at low priority |
| Disk | About 1 GB for the image, plus the browser profile |
| Network | A fixed address on the same network as the Mac (the Mac applications have it built in), ports 6801 and 6802 free |
| Clock | Correct date and time, or secure sites and the sign-in fail |
| Sign-in for the chat | A token from a Claude subscription, or an API key |

## 1. Build the image

On a computer with Docker, from the root of the repository:

```sh
docker buildx build --platform linux/amd64 -f lcserver/Dockerfile -t lcserver:latest --load .
docker save lcserver:latest | gzip > lcserver/lcserver-amd64.tar.gz
```

The archive is about 1 GB. (To run the container on the same computer instead, skip
`docker save`, and build without `--platform`.)

## 2. Copy it to the NAS

Enable SSH on the NAS (Control Panel > Terminal & SNMP). The account must be an
administrator. Then, with `NAS` standing for `user@address`:

```sh
ssh NAS 'mkdir -p /volume1/docker/lcserver/data'
scp lcserver/docker-compose.yml lcserver/lcserver-amd64.tar.gz NAS:/volume1/docker/lcserver/
```

If logging in with an SSH key is refused although the key was installed, the home folder
on the NAS is usually too open for SSH's taste:

```sh
ssh NAS 'chmod 755 ~ && chmod 700 ~/.ssh && chmod 600 ~/.ssh/authorized_keys'
```

## 3. Give it the sign-in

Create the token on a computer where Claude Code is installed (it opens a browser once):

```sh
claude setup-token
```

Then, on the NAS, write it to a private `.env` file without it appearing on screen or in
the shell history. The second line waits: paste the token and press Return.

```sh
ssh NAS
(umask 077; read -s T && echo "CLAUDE_CODE_OAUTH_TOKEN=$T" > /volume1/docker/lcserver/.env; unset T)
```

For an API key, use `ANTHROPIC_API_KEY=` instead (see `lcserver/env.example`).

## 4. Set the addresses

Edit `docker-compose.yml` on the NAS if the Mac is not at `10.0.0.240`:

| Variable | Meaning |
|---|---|
| `LC_HOST` | The Mac's address: where the chat's tools reach LCAgent |
| `LC_ALLOWED` | Addresses allowed to connect to the relay and the gateway: the Mac, and `127.0.0.1` for tests |
| `TZ` | Time zone, for the logs |

## 5. Start it

On the NAS (Docker needs `sudo` on a Synology):

```sh
cd /volume1/docker/lcserver
sudo docker load -i lcserver-amd64.tar.gz
sudo docker-compose up -d
sudo docker logs lcserver
```

The log shows `relay listening on port 6801` and, a few seconds later (the browser has to
start), `web gateway listening on port 6802`. The archive can be deleted afterwards.

The container uses host networking: the helpers then see the Mac's real address, which is
what `LC_ALLOWED` is compared with. It restarts by itself (`restart: unless-stopped`).

## 6. Point the Mac at it

The Claude and Web applications carry the server's address in their `'STR '` resource 128
(`lcagent/src/claude.r`, `web.r`; `10.0.0.110` as shipped). For another address, change
both files and `DEFAULT_HOST` in `claude.c` and `web.c`, rebuild ([building.md](building.md))
and copy the applications to the Mac; or edit the resource on the Mac with ResEdit.

## Test without the Mac

Only the Mac's address and `127.0.0.1` are accepted, so test through an SSH tunnel, which
arrives on the NAS as `127.0.0.1`:

```sh
ssh -f -N -L 16801:127.0.0.1:6801 NAS
(printf 'ASK 5\nhello'; sleep 40) | nc 127.0.0.1 16801 | tr '\r' '\n'
```

A reply in plain text means the relay and the sign-in work. `Not logged in` means the token
is missing or wrong.

## Where things are kept

Everything that should survive an update is in `data/` next to the compose file:

| Path | Contents |
|---|---|
| `data/session.txt` | The current conversation's identifier (`/new` in the chat starts another) |
| `data/pictures/` | Pictures the chat may show on the Mac when asked |
| `data/lc-notes.md` | Optional: what the chat cannot detect about your Mac (repairs, quirks). Everything else is read live. Template: `lcchat/lc-notes.example.md` |
| `data/profile/` | The browser's profile: cookies, cache |
| `data/home/` | Claude Code's own settings |

## Updating

Rebuild the image, copy the new archive, then on the NAS:

```sh
cd /volume1/docker/lcserver
sudo docker load -i lcserver-amd64.tar.gz && sudo docker-compose up -d
```

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| The chat answers `Not logged in` | No token in `.env`, or it has expired or been revoked. Write a new one and run `sudo docker-compose up -d` |
| The log shows `refused <address>` | That address is not in `LC_ALLOWED`. With bridge networking instead of host networking, it is the Docker gateway's address that shows up |
| The gateway line never appears | The browser did not start: read the whole log. `data/` must be writable (the start script takes ownership of it) |
| Pages fail with certificate errors | The host's clock is wrong |
| The Mac says the relay does not answer | The server's address changed: reserve it in the router |
