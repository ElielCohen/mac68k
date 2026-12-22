#!/bin/sh
# Starts the chat relay and the web gateway; if either stops, the container stops (and the
# restart policy brings both back).
if [ "$(id -u)" = 0 ]; then
    # The data folder comes from the NAS and may belong to anyone: hand it to the user the
    # helpers run as, then start again as that user.
    mkdir -p "$LC_DATA/home" "$LC_DATA/pictures" "$LC_DATA/outbox"
    chown -R lc:lc "$LC_DATA" || echo "warning: could not take ownership of $LC_DATA"
    exec setpriv --reuid lc --regid lc --init-groups "$0"
fi
if ! touch "$LC_DATA/home/.writable" 2>/dev/null; then
    echo "error: $LC_DATA is not writable by the user lc (uid $(id -u)); the browser and the chat need it"
    exit 1
fi
if [ -z "$CLAUDE_CODE_OAUTH_TOKEN" ] && [ -z "$ANTHROPIC_API_KEY" ]; then
    echo "warning: neither CLAUDE_CODE_OAUTH_TOKEN nor ANTHROPIC_API_KEY is set: the chat will answer with a sign-in error"
fi
python /app/lcchat/relay.py &
relay=$!
python /app/lcweb/gateway.py &
gateway=$!
trap 'kill $relay $gateway 2>/dev/null' TERM INT
while kill -0 $relay 2>/dev/null && kill -0 $gateway 2>/dev/null; do sleep 2; done
kill $relay $gateway 2>/dev/null
exit 1
