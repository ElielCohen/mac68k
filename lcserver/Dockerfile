# The two helpers the Macintosh LC talks to, in one container:
#   port 6801  relay for the "Claude" chat program (runs the Claude Code command line)
#   port 6802  gateway for the "Web" browser (a headless Chromium that draws the pages)
# Build from the folder above this one:  docker build -f lcserver/Dockerfile -t lcserver .
FROM python:3.12-slim-bookworm

ENV PYTHONUNBUFFERED=1 PLAYWRIGHT_BROWSERS_PATH=/opt/browsers DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
        nodejs npm librsvg2-bin ca-certificates tini libatomic1 \
        fonts-liberation fonts-dejavu-core fonts-noto-core fonts-noto-color-emoji \
    && rm -rf /var/lib/apt/lists/*

RUN pip install --no-cache-dir playwright==1.66.1 pillow numpy lz4 \
    && playwright install --with-deps chromium \
    && rm -rf /var/lib/apt/lists/*

RUN npm install -g @anthropic-ai/claude-code && npm cache clean --force

RUN useradd -m -u 1026 lc && mkdir -p /data && chown lc /data
COPY lcchat/relay.py lcchat/lc_mcp.py lcchat/lc-notes.example.md /app/lcchat/
COPY lcweb/gateway.py /app/lcweb/
COPY lcagent/lc.py /app/lcagent/
COPY lcserver/start.sh /app/start.sh
RUN chmod +x /app/start.sh

# start.sh begins as root only to make /data writable, then runs everything as the user "lc".
ENV LC_DATA=/data LC_CLAUDE=/usr/local/bin/claude LC_HOST=10.0.0.240 LC_ALLOWED=10.0.0.240,127.0.0.1 HOME=/data/home
VOLUME /data
EXPOSE 6801 6802
ENTRYPOINT ["/usr/bin/tini", "--", "/app/start.sh"]
